# Specification: Exception Entry and Exit

Derived from `docs/analysis/11-exception-entry.md`. Scoped to how control enters and
leaves the handler; the handler chains' *contents* — the event model — are specified
separately once analysed.

Like `setjmp`/`longjmp` this group is assembly and cannot be host-tested. `EXC-9`
records what static verification stands in for.

## EXC-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(06h)` | exception handler | entered by hardware, not called |
| `B0(17h)` | `ReturnFromException` | `void ()` — does not return |
| `B0(18h)` | `SetDefaultExitFromException` | `void ()` |
| `B0(19h)` | `SetCustomExitFromException` | `void (PsxJmpBuf buf)` |

## EXC-2: Low-memory pointers

| Address | Contents |
| --- | --- |
| `0x00000100` | pointer to the exception chain table |
| `0x00000108` | pointer to the process control block, whose first word is the running TCB |

Both are ABI: software installs its own chain nodes, which means it reads `0x100`, and
it inspects saved registers, which means it follows `0x108`.

The handler must reach the TCB as `**(0x108)`. It may only touch `$k0` and `$k1`, so
there is no register available to cache a base address.

## EXC-3: Register save layout

`$k0 = TCB + 8`, and register `N` is saved at `$k0 + N * 4`:

| `$k0` offset | Contents |
| --- | --- |
| `0x00` | `$zero`'s slot — neither saved nor restored |
| `0x04`-`0x7C` | `$1`-`$31`, except `0x68` |
| `0x68` | `$k0`'s slot — neither saved nor restored |
| `0x80` | EPC, after `EXC-4` |
| `0x84` | `$hi` |
| `0x88` | `$lo` |
| `0x8C` | `Status` |
| `0x90` | `Cause` |

This layout is **observable**: a handler installed by software reads the interrupted
thread's registers out of it. Every offset is fixed.

`Cause` is saved for handlers to read and is **not** restored. `TCB + 0x00` and
`TCB + 0x04` are outside this path's concern and must be left alone.

`$k0` must **not** be saved, though `$k1` must. `$k0` is the base register the save
sequence is built on, so it has nowhere to save itself to before the area is
addressable. Slot `0x68` stays untouched, matching the reference.

## EXC-4: The GTE EPC fixup

When `Cause` bits 2-5 are all zero — an interrupt — **and** the instruction at EPC is a
COP2 operation (`(insn >> 24) & 0xFE == 0x4A`), EPC is advanced by 4 before being saved.

Reproduced. The reason is not recorded anywhere in the image; the likely explanation is
that the GTE command has already been issued and resuming at it would issue it twice.
The implementation comment says so as an inference, not a fact — do not restate it as
established.

## EXC-5: Handler environment

Before any chain node runs, the handler switches to its own stack (`$sp` from the
exception stack pointer global) and sets `$gp` to the kernel's value. Chain nodes must
not run on the interrupted thread's stack: that thread may have been about to overflow,
and an exception is exactly when it must not.

## EXC-6: The chain walk

Four chains, eight bytes per table entry. Each chain is a singly-linked list of nodes:

| Offset | Field |
| --- | --- |
| `0x0` | next node, or null |
| `0x4` | handler |
| `0x8` | verifier |

For each node, in order: if the verifier is non-null, call it; if it returns non-zero
and the handler is non-null, call the handler with that value in `$a0`.

**The walk visits every node of all four chains on every exception**, with no early
exit when a handler claims it. The chains are priority levels, not alternatives.
Stopping early would change which handlers see an event, so this must not be
"optimised".

## EXC-7: The exit path

After the walk, the handler performs the equivalent of `longjmp(*(exit_buf_ptr), 1)`:
it restores `$ra`, `$sp`, `$fp`, `$s0`-`$s7` and `$gp` from a twelve-word buffer laid
out exactly as `JMP-2`, sets `$v0` to 1, and jumps to the restored `$ra`.

`SetCustomExitFromException(buf)` points the pointer at `buf`;
`SetDefaultExitFromException()` points it at a built-in buffer.

### EXC-7a: The default buffer must exist before the first exception

The reference ships its exit-buffer pointer as `0`, so an exception taken before
anything calls `B0(18h)`/`B0(19h)` reads its buffer from address `0`.

We must not rely on that. **Kernel init establishes the default exit buffer**, so the
pointer is valid from the moment the vectors are installed. This is a deviation, and it
is in the safe direction: the reference's behaviour there is an unrecoverable jump to
garbage, which nothing can depend on (`HEAP-0`).

The default buffer holds `$ra` = `ReturnFromException` and `$sp` = the exception stack,
with the remaining slots zero. It is a constructed buffer, not the product of a
`setjmp`; there is no `setjmp` call site for it in the reference either.

## EXC-8: `ReturnFromException`

Re-derives the TCB from `0x108` rather than trusting any register, then restores `$lo`,
`$hi`, `Status`, and every GPR except `$zero`, and returns with

```
jr   $k0        # EPC
rfe              # delay slot
```

Two ordering constraints, both required:

- `$a0` is the base register for the restores, so it must be restored last.
- `$k0` holds EPC, so nothing may use it as scratch after it is loaded.

`rfe` belongs in the delay slot: it pops `Status`'s mode and interrupt-enable stack,
and putting it there makes the pop coincide with the return.

`Cause` is not restored.

## EXC-9: Verification without an emulator

Assembly, so `tests/` cannot reach it. `tools/checkimage.py` decodes the built image
and confirms:

- every register in `EXC-3` is saved at `N * 4` from `$k0`, and `EXC-3`'s named slots
  are at their offsets;
- the handler is reachable from `C0(06h)` and the three `B0` slots hold the right
  functions;
- `ReturnFromException` ends with `jr $k0` followed by `rfe` in the delay slot.

The last is worth checking mechanically: `rfe` outside a delay slot, or a missing
`rfe`, produces a machine that returns to user code still in kernel mode with
interrupts masked — which does not fail at the exception, it fails much later.

## Requirements summary

| ID | Requirement |
| --- | --- |
| EXC-1 | Handler at `C0(06h)`, exit trio at `B0(17h)`-`B0(19h)`. |
| EXC-2 | Chain table via `*(0x100)`; current TCB via `**(0x108)`; only `$k0`/`$k1` usable on entry. |
| EXC-3 | Register `N` at `$k0 + N*4` except `$zero` and `$k0`; EPC/`$hi`/`$lo`/`Status`/`Cause` at `0x80`-`0x90`. |
| EXC-4 | EPC advances by 4 for an interrupt on a COP2 operation. |
| EXC-5 | Chain nodes run on the exception stack, not the interrupted thread's. |
| EXC-6 | All four chains fully walked; verifier gates handler; no early exit. |
| EXC-7 | Exit via a `JMP-2`-shaped buffer with value 1. |
| EXC-7a | Kernel init establishes the default exit buffer — deviation, safe direction. |
| EXC-8 | `ReturnFromException` restores from the TCB and ends `jr $k0` / `rfe`. |
| EXC-9 | Layout and the `rfe` placement verified statically. |
