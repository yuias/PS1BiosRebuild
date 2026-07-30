# Specification: The Root Counter API

Derived from `docs/analysis/18-root-counters.md`. This completes the interrupt work:
`docs/spec/14-interrupt-nodes.md` registers nodes for three timers and VBLANK but
deliberately leaves every source masked (`IRQ-4`), so before this group there is no way to
start one and nothing for `DeliverEvent` to report.

## RCNT-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(0Ah)` | `ChangeClearRCnt` | `int32_t (int32_t spec, int32_t flag)` |
| `B0(02h)` | `SetRCnt` | `int32_t (int32_t spec, int32_t target, int32_t mode)` |
| `B0(03h)` | `GetRCnt` | `int32_t (int32_t spec)` |
| `B0(04h)` | `StartRCnt` | `int32_t (int32_t spec)` |
| `B0(05h)` | `StopRCnt` | `int32_t (int32_t spec)` |
| `B0(06h)` | `ResetRCnt` | `int32_t (int32_t spec)` |

## RCNT-2: Registers and tables

| Address | Contents |
| --- | --- |
| `0x1F801100 + spec * 0x10` | root counter `spec`; `+0x00` count, `+0x04` mode, `+0x08` target |
| `0x1F801074` | I_MASK |

Counts, modes and targets are **sixteen-bit** accesses — `lhu` to read, `sh` to write.

Two per-source tables back these functions, and both already exist in this codebase:

- The four I_MASK bits `StartRCnt`/`StopRCnt` use are the same four `IRQ-3` lists
  (`0x10`, `0x20`, `0x40`, `0x01`). Reuse them; do not restate them.
- The per-source flags `ChangeClearRCnt` writes are the `IRQ-6c` enable flags. See
  `RCNT-9`.

## RCNT-3: `spec` is masked to 16 bits, which makes the event class work as a spec

All five `B0` functions begin by masking `spec` with `0xFFFF`. `ChangeClearRCnt` does not.

The consequence is worth stating because it looks like a bug and is not: `0xF2000000 | n`
is the event class those counters report under (`IRQ-3`), and masking it yields `n`. So
`GetRCnt(1)` and `GetRCnt(0xF2000001)` are the same call. The reference also contains an
explicit comparison against `0xF2000000` that the mask makes unreachable; that dead branch
is not reproduced, only its effect, which the mask already provides.

Because `ChangeClearRCnt` has no mask, it does **not** accept the class form.

## RCNT-4: `SetRCnt`

```
if (spec >= 3) return 0
c = counter[spec]
c->mode   = 0
c->target = target & 0xFFFF
c->mode   = modeWord(mode)
return 1
```

The two mode writes are both required and must stay in this order — the first stops the
counter before its target changes.

### RCNT-4a: The `mode` argument is not the hardware register

Three bits of the argument are examined, and each contributes a different bit to the word
actually stored:

| Argument bit | Contribution |
| --- | --- |
| — | base `0x48`, always present |
| `0x0010` | base becomes `0x49` |
| `0x0001` | when **clear**, adds `0x100` |
| `0x1000` | adds `0x010` |

Every other bit of the argument is ignored. Note the inversion on `0x0001` — it is the
only one that acts when clear, so passing `0` is not "no options".

What the resulting hardware bits mean is not established by the analysis, so the
implementation reproduces the mapping without naming the bits.

## RCNT-5: `GetRCnt` and `ResetRCnt`

```
GetRCnt:    if (spec >= 3) return 0; return count[spec]     # 16-bit, zero-extended
ResetRCnt:  if (spec >= 3) return 0; count[spec] = 0; return 1
```

`GetRCnt`'s out-of-range answer is `0`, which a caller cannot tell from a counter that
really reads zero. `ResetRCnt` writes the count only, so a running counter keeps its
configuration.

## RCNT-6: `StartRCnt` sets the mask bit before it range-checks

```
I_MASK |= maskBit(spec)          # unconditional
return (spec < 3) ? 1 : 0
```

The reference puts the I_MASK store in the branch delay slot, so it happens whatever
`spec` is, and only the return value depends on the check.

This is not a detail to tidy up. The bit table has four entries, so **`StartRCnt(3)`
unmasks VBLANK and returns 0** — a working way to start VBLANK interrupts through a call
that reports failure. `C0(00h)` has already registered a VBLANK node, so the interrupt is
live from that moment.

The implementation must keep the store and the result as two separate steps, so that no
later edit can quietly make the store conditional.

## RCNT-7: `StopRCnt` has no range check and always succeeds

```
I_MASK &= ~maskBit(spec)
return 1
```

Not the mirror of `StartRCnt`: for `spec == 3` it masks VBLANK off *and reports success*,
where `StartRCnt(3)` performs the symmetric operation and reports failure. Both are
reproduced as observed.

## RCNT-8: Out-of-range indices are bounds-checked, not reproduced

`HEAP-0`: reproduce defects with an observable result, not defects whose effect is
undefined behaviour.

- `StartRCnt`/`StopRCnt` with `spec >= 4` read past the four-entry bit table. Our mask-bit
  lookup returns `0` there, so I_MASK is left alone. For `spec == 4` this matches the
  reference image, whose next word happens to be zero; beyond that it is a deviation from
  reading arbitrary kernel memory.
- `ChangeClearRCnt` has neither a mask nor a check, so any `spec` — including a negative
  one — indexes its flag table raw. Out of range it writes nothing and returns `0`.

Both deviations replace an out-of-bounds access, which is exactly what `HEAP-0` excludes.
Every in-range behaviour, including the asymmetries above, is preserved.

## RCNT-9: `ChangeClearRCnt` owns the `IRQ-6c` flags

```
old = flag[spec]; flag[spec] = flag_in; return old
```

`docs/spec/14-interrupt-nodes.md` recorded the per-source enable flag's purpose as
unestablished — it gates the handler but not the verifier, so a disabled source has its
event delivered and then goes unacknowledged. This group settles it: the flag has a public
syscall slot, and the slot's name says what it controls — whether the handler *clears*
(acknowledges) that counter.

So `IRQ-6c` stays exactly as implemented, but its rationale is now evidence rather than
inference: a caller sets the flag to `0` when it intends to acknowledge `I_STAT` itself,
and still wants the event.

The flag array therefore moves out of `src/kernel/interrupt_shim.cpp` and into this
group's portable unit, which is where its public setter lives. `C0(00h)`'s initialisation
becomes a call to `ChangeClearRCnt` rather than a direct write — the same stores, said
once.

## RCNT-10: Host-testable core, target-only registers

Same split as `IRQ-8`. Portable and tested: the `0xFFFF` mask, the range checks, the
mask-bit lookup including `RCNT-8`'s bound, the `SetRCnt` mode-word mapping, and
`ChangeClearRCnt` in full. Target-only: the counter and I_MASK accesses, which are the
five `B0` entry points.

`StartRCnt`'s ordering (`RCNT-6`) is expressed as two separate portable calls precisely so
the interesting half is reachable from `tests/`, even though the store itself is not.

## Requirements summary

| ID | Requirement |
| --- | --- |
| RCNT-1 | Six functions at the listed slots. |
| RCNT-2 | Counters at `0x1F801100`, stride `0x10`, 16-bit fields; bits and flags reused from the interrupt group. |
| RCNT-3 | The five `B0` functions mask `spec` with `0xFFFF`, so an event class works as a spec; `ChangeClearRCnt` does not. |
| RCNT-4 | `SetRCnt` writes mode `0`, then target, then the computed mode word. |
| RCNT-4a | Only argument bits `0x1`, `0x10` and `0x1000` are read; `0x1` acts when clear. |
| RCNT-5 | `GetRCnt` reads 16-bit zero-extended; `ResetRCnt` writes the count only. |
| RCNT-6 | `StartRCnt` sets the I_MASK bit unconditionally, then range-checks for its result. |
| RCNT-7 | `StopRCnt` has no range check and always returns 1. |
| RCNT-8 | Out-of-range table indices are bounded rather than reproduced (`HEAP-0`). |
| RCNT-9 | `ChangeClearRCnt` is the public setter for the `IRQ-6c` flags and owns them. |
| RCNT-10 | Portable core plus a register shim; `RCNT-6`'s ordering is two calls, not one. |
