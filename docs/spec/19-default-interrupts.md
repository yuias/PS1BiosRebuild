# Specification: The Default Interrupt Node

Derived from `docs/analysis/20-default-interrupts.md`. This is the registration that
reaches every interrupt source `docs/spec/14-interrupt-nodes.md` does not: CD-ROM, DMA,
GPU, SPU, SIO, PIO and the controller/memory-card line.

## DEFI-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(0Ch)` | `InitDefInt` | `void (int32_t priority)` |
| `C0(0Dh)` | `SetIrqAutoAck` | `void (int32_t spec, int32_t flag)` |

Both are `void`: `SetIrqAutoAck` never assigns `$v0`, and `InitDefInt` returns whatever
`SysEnqIntRP` left there, which is not a result either.

## DEFI-2: One verifier-only node

`{next = null, handler = null, verifier}`, the same shape as the syscall node (`SYSC-2`)
and not the timer nodes' verifier/handler pair. The verifier does everything.

`InitDefInt` zeroes the eleven auto-acknowledge flags and then registers the node in the
caller's `priority`, which it passes through untouched.

## DEFI-3: The sources

Eleven, tested in this order — which is not the bit order, and for which the analysis
found no reason:

| Order | `I_STAT` bit | Source | Class |
| --- | --- | --- | --- |
| 1 | 2 | CD-ROM | `0xF0000003` |
| 2 | 9 | SPU | `0xF0000009` |
| 3 | 1 | GPU | `0xF0000002` |
| 4 | 10 | PIO | `0xF000000A` |
| 5 | 8 | SIO | `0xF000000B` |
| 6 | 0 | VBLANK | `0xF0000001` |
| 7 | 4 | Timer 0 | `0xF0000005` |
| 8 | 5 | Timer 1 | `0xF0000006` |
| 9 | 6 | Timer 2 | `0xF0000006` |
| 10 | 7 | Controller / memory card | `0xF0000008` |
| 11 | 3 | DMA | `0xF0000004` |

Every source uses spec `0x1000`, and the test is `I_MASK & bit && I_STAT & bit` — both,
as in `IRQ-5`.

The order is observable only through the sequence of deliveries when several sources are
pending at once, which is enough to make it worth preserving.

### DEFI-3a: Timer 2 reports as Timer 1

Rows 8 and 9 carry the **same class**, and `0xF0000007` is delivered by nothing. The
pattern says bit 6 should have been `0xF0000007`.

Identical in all three reference images, so it shipped. `HEAP-0`: the effect is an
observable result — an event on `0xF0000006` sees two timers and one on `0xF0000007` sees
none — so it is reproduced, not corrected.

## DEFI-4: Every pending source is reported, and the node never claims

No early exit: one exception with three sources pending produces three deliveries.

The verifier returns **0 on every path**, so the chain walk continues and the exception
leaves through the normal exit rather than `ReturnFromException`. That is the opposite of
`IRQ-6b`, and it is what lets this node coexist with handlers that do claim.

## DEFI-5: The acknowledge is one write, and by default it clears nothing

```
mask = 0
for (i = 0; i < 11; ++i)
    if (flag[i] != 0) mask |= 1 << i
I_STAT = ~mask
```

Three things fall out of this and all three are reproduced:

- The mask is built from the flags, **not from what was delivered**, so the write happens
  even when nothing was pending, and clears an opted-in bit whether or not it had fired.
- `InitDefInt` zeroes every flag, so the default store is `I_STAT = 0xFFFFFFFF`, which by
  `IRQ-6a` **clears nothing.** Out of the box this node reports and does not acknowledge.
- It is a single write covering every opted-in source at once, not one per source.

## DEFI-6: `SetIrqAutoAck`

```
flag[spec] = flag_in
```

No mask, no range check, no return value — the counterpart of `ChangeClearRCnt`
(`RCNT-9`) for these sources, minus the previous-value report.

**Deviation, `HEAP-0`**: `spec` outside `0`-`10` writes past the table in the reference.
Ours ignores it, as `RCNT-8` does for the same reason — an out-of-bounds write is
undefined behaviour, not an observable result.

## DEFI-7: Two class families for the same hardware

Timers 0-2 and VBLANK are reported by `C0(00h)`'s nodes as `0xF2000000`-`0xF2000003`
(`IRQ-3`) *and* by this node as `0xF0000001`/`0xF0000005`/`0xF0000006`. Both are correct
and both fire; they are different names for the same tick.

### DEFI-7a: Registration order is ours to choose

The reference's own `InitDefInt` priority comes from its caller, which the analysis did
not read, so nothing here is derived.

We register the default node **after** the timer nodes, at the same priority. Chains are
front-inserted (`CHAIN-3`), so it is consulted **first** — before a timer node can claim
the exception and return through `ReturnFromException` without ever reaching it.

The alternative order is not merely different, it is degenerate: a timer tick would be
claimed by the timer node and this node would never run for the sources it is the only
reporter of. Registering it first would silently disable it for any source that shares an
exception with a timer.

## DEFI-8: Host-testable core, target-only registers

Same split as `IRQ-8`. Portable and tested: the source table, the order, the both-masks
test, and the acknowledge word the flags produce. Target-only: reading `I_STAT`/`I_MASK`
and storing the result, which is the node itself.

The acknowledge word is the part worth testing away from hardware — `~mask` with an empty
mask is `0xFFFFFFFF`, and "the default clears nothing" is easy to get backwards.

## DEFI-9: Covered by the boot self-test

`SELF-1` gains a step. The existing timer tick already proves the chain works; with this
node registered, the **same tick** must also deliver class `0xF0000005` spec `0x1000`,
because the default node runs before the timer node claims (`DEFI-7a`).

That is one observation covering the registration, the ordering, the source table's timer
0 row and the fact that a returning-0 verifier does not stop the walk. The sources with no
hardware to poke — CD-ROM, SPU, SIO — stay uncovered by anything but the host tests.

## Requirements summary

| ID | Requirement |
| --- | --- |
| DEFI-1 | `C0(0Ch)` and `C0(0Dh)`, both `void`. |
| DEFI-2 | One verifier-only node; `InitDefInt` zeroes the flags and passes priority through. |
| DEFI-3 | Eleven sources, the listed order, classes and spec `0x1000`; both masks tested. |
| DEFI-3a | Timer 2 reports as `0xF0000006`; `0xF0000007` is delivered by nothing. |
| DEFI-4 | Every pending source is reported; the verifier always returns 0. |
| DEFI-5 | One `I_STAT = ~mask` write built from the flags; the default clears nothing. |
| DEFI-6 | `SetIrqAutoAck` has no range check; ours bounds it per `HEAP-0`. |
| DEFI-7 | Timers and VBLANK are reported under two class families, by two nodes. |
| DEFI-7a | Registered after the timer nodes so it is consulted first — our choice. |
| DEFI-8 | Portable table and acknowledge word; the shim touches the registers. |
| DEFI-9 | The self-test's timer tick must also arrive as `0xF0000005`. |
