# Specification: `setjmp` / `longjmp`

Derived from `docs/analysis/10-setjmp-longjmp.md`.

This is the first group that **cannot be host-tested**. It is register-level assembly
for the R3000A, so `tests/` cannot build or run it. See `JMP-6` for what replaces the
runtime check, and `docs/spec/` has nothing else pending before emulator validation
becomes the only way forward for a group.

## JMP-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(13h)` | `setjmp` | `int32_t (PsxJmpBuf buf)` |
| `A0(14h)` | `longjmp` | `void (PsxJmpBuf buf, int32_t value)` — does not return |

## JMP-2: `jmp_buf` is twelve words in this order

| Offset | Register |
| --- | --- |
| `0x00` | `$ra` |
| `0x04` | `$sp` |
| `0x08` | `$fp` |
| `0x0C`-`0x28` | `$s0` through `$s7` |
| `0x2C` | `$gp` |

The **size, 48 bytes, is part of the interface**: callers declare the buffer, so a
larger layout overruns their storage and a smaller one leaves stale words that a
caller memcmp-ing two buffers could see.

The offsets are equally fixed, because code compiled against the original SDK may
save or restore individual slots by hand.

## JMP-3: Return values

`setjmp` returns `0`.

`longjmp` returns `value` **verbatim**, including `0`. Standard C maps a zero `value`
to `1`; this does not, so a call site written as `if (setjmp(buf))` fails to notice a
`longjmp(buf, 0)`.

Reproduced: `HEAP-0`, observable result. Code built against the console saw this.

## JMP-4: What is not saved

`Status` (COP0 register 12), `$hi`, `$lo` and the stack contents are **not** saved or
restored. In particular the interrupt mask does not unwind, so a `longjmp` out of a
region that changed it leaves it changed.

This must not be "improved". Saving `Status` would make a `longjmp` restore an
interrupt mask the caller had deliberately changed after the `setjmp`, which is a
behaviour difference in the direction that breaks things rather than fixes them.

## JMP-5: No validation

Neither function checks the buffer pointer. `setjmp(nullptr)` writes over the
exception vector area, as on the console.

## JMP-6: Verification without an emulator

The implementation is assembly, so the host test build cannot reach it. Two static
checks stand in until emulator validation exists:

- The link script asserts the functions are ROM-resident, as A-functions must be.
- `tools/checkimage.py` decodes the `sw`/`lw` offsets out of the built image and
  confirms each register lands at the offset `JMP-2` requires, that `setjmp` returns
  `$zero`, and that `longjmp` returns `$a1`.

The second is worth more than it sounds: a wrong offset in a hand-written jump buffer
produces a corruption that only shows up when something jumps, which is exactly the
failure an emulator run is least likely to catch early.

## Requirements summary

| ID | Requirement |
| --- | --- |
| JMP-1 | Two functions at the listed slots. |
| JMP-2 | Twelve-word buffer, 48 bytes, registers at the listed offsets. |
| JMP-3 | `setjmp` returns 0; `longjmp` returns its argument verbatim, including 0. |
| JMP-4 | `Status`, `$hi`, `$lo` and stack contents are not preserved. |
| JMP-5 | No pointer validation. |
| JMP-6 | Layout and return values verified statically by `tools/checkimage.py`. |
