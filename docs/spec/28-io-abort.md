# Specification: The I/O Abort Path

Derived from `docs/analysis/31-io-abort.md`. `A0(B2h)`, and the correction it forces on
`FD-5a`, `CON-8`, `RING-5a`, `RING-8`, `RING-8a` and `SIO-7e`.

This is a **correction**, not a new group. Every requirement below either replaces one of
those or exists because replacing them needs somewhere to put the mechanism.

## ABORT-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(B2h)` | the I/O abort exit | `[[noreturn]] void (int32_t code)` |

`RING-8a` withheld this slot on the grounds that claiming it would claim an
implementation. It is read now, so the slot is claimed.

## ABORT-2: `A0(B2h)` is a `longjmp`

```
A0(B2h)(code):
    longjmp(the I/O abort buffer, code)
```

Nothing else. `JMP-2`'s `longjmp` does not return, so neither does this.

### ABORT-2a: The buffer is a global, not an accessor

`A0(B2h)` is ROM-resident (`SYS-10`) and whatever arms the buffer is not, so the two
reach it as **data at a known address** rather than through a function. `SYS-11` forbids
the call and says nothing about the load: a 32-bit address materialised into a register
crosses the boundary that a `j`/`jal` cannot.

The reference does exactly this, at `0xA000B980`. Ours is an ordinary kernel symbol; only
the two sides needing to agree matters, not the address.

### ABORT-2b: An unarmed buffer jumps to zero

A zeroed `jmp_buf` sends `longjmp` to address `0`. Reproduced by not special-casing it:
`JMP-3` already says `longjmp` does not validate its buffer, and inventing a check here
would be inventing behaviour the reference does not have.

`ABORT-4` is what makes this unreachable in practice.

## ABORT-3: `ioabort` does not return

```
ioabort(a, b):
    printf("ioabort exit:%s %s\n", a, b)
    A0(B2h)(1)
```

Replaces `RING-8`'s last paragraph and `RING-8a` entirely. `C0(19h)` becomes
`[[noreturn]]`, and every statement after a call to it is unreachable.

### ABORT-3a: Three call sites lose their results

| Site | Was specified as | Now |
| --- | --- | --- |
| `FD-5a` — the allocator with no free block | returns `0`, and `open` reports `EMFILE` | never returns; `open` does not report anything |
| `RING-5a` — `_circgetc` on an empty ring | pops anyway, leaving the ring 255 full | never pops |
| `SIO-7e` — `transfer` with a bad direction | returns `ioabort`'s value | never returns |

`RING-5a`'s "diagnose, then do it anyway" reading is the one worth naming: it described a
plausible defect that is not there. The reference's `_circgetc` is not a function that
underflows badly — it is a function that **cannot** underflow, because the diagnostic is
fatal.

### ABORT-3b: The dead code is not reproduced

The reference has a `jr $ra` after the abort, and a `return 0` after the allocator's
diagnostic, because its compiler did not know `A0(B2h)` was `[[noreturn]]`. Ours does
know. `SYS-11`'s lesson applies in reverse: reproducing unreachable code would mean
writing something no execution can observe.

## ABORT-4: The boot arms the buffer

`kernelInit` calls `setjmp` on the buffer before the file system starts, and treats a
non-zero return as fatal: POST `PSX_POST_IO_ABORT`, then halt.

The reference arms it in its own boot shell, re-arming at each stage so the panic can name
a source line. Ours arms it once. The line number is the reference's diagnostic
convention, not a behaviour of the abort path, and this project has one boot stage where
the reference has fourteen.

### ABORT-4a: `setjmp` has to be called by the frame that survives

`JMP-4`: the buffer holds `$sp` and `$ra` as they are when `setjmp` runs. Arming it from
a helper function would record the helper's frame, and a later `longjmp` would restore a
stack pointer into a frame that has long since gone.

So the vector call is **inlined into `kernelInit`**, not wrapped in one. The distinction
does not exist for `printf` (`PRN-11`) or `AddDevice` (`CON-3`), which is why every other
vector call in this project is a helper and this one cannot be.

### ABORT-4b: The self-test does not provoke one

Every abort path is a fatal error, and `SELF-1`'s chain would stop at it. `tests/` covers
them instead — with a real `setjmp` on the host, so "does not return" is asserted rather
than assumed.

## ABORT-5: Target-only in one place

`A0(B2h)` is an A-function, so it and its `longjmp` are ROM-resident (`SYS-11a`). `C0(19h)`
is kernel code and reaches it through the A0 vector (`SYS-11b`), as `CON-3` reaches
`AddDevice` through the B0 one.

`tests/` substitutes that vector call with a host `longjmp` to a buffer a test arms, which
is what makes `ABORT-3a`'s three sites checkable.

## Requirements summary

| ID | Requirement |
| --- | --- |
| ABORT-1 | `A0(B2h)` is claimed; `RING-8a`'s deferral is withdrawn. |
| ABORT-2 | `A0(B2h)` is `longjmp(buffer, code)` and nothing else. |
| ABORT-2a | The buffer is a global both regions address as data. |
| ABORT-2b | An unarmed buffer jumps to zero, unchecked. |
| ABORT-3 | `ioabort` does not return. `C0(19h)` is `[[noreturn]]`. |
| ABORT-3a | `FD-5a`, `RING-5a` and `SIO-7e` lose their results. |
| ABORT-3b | The reference's unreachable code is not reproduced. |
| ABORT-4 | `kernelInit` arms the buffer and halts on an abort. |
| ABORT-4a | The `setjmp` is inlined into the frame that survives. |
| ABORT-4b | The self-test provokes no abort; `tests/` covers them. |
| ABORT-5 | ROM-resident, reached from the kernel through the A0 vector. |
