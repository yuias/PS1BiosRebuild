# Specification: Thread Control Blocks

Derived from `docs/analysis/14-threads.md`. Covers the TCB table and allocation.
`ChangeTh` is specified but deliberately not wired up — see `THR-7`.

## THR-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(05h)` | find a free TCB | `int32_t ()` |
| `B0(0Eh)` | `OpenTh` | `int32_t (PsxTargetAddr pc, PsxTargetAddr sp, PsxTargetAddr gp)` |
| `B0(0Fh)` | `CloseTh` | `int32_t (int32_t handle)` |
| `B0(10h)` | `ChangeTh` | `int32_t (int32_t handle)` — **not implemented, see THR-7** |

## THR-2: Table location

| Address | Contents |
| --- | --- |
| `0x00000110` | TCB table base |
| `0x00000114` | table size **in bytes** |

Same convention as the event table (`EVT-2`), including that a size which is not a whole
multiple of the TCB size truncates.

## THR-3: TCB layout

`0xC0` bytes — 192.

| Offset | Contents |
| --- | --- |
| `0x00` | status |
| `0x04` | unestablished; `OpenTh` writes `0x1000` |
| `0x08`-`0x98` | the exception save area from `EXC-3` |
| `0x9C`-`0xBF` | unused |

The save area is **the same storage** the exception handler writes: `$k0 = TCB + 8` and
register `N` at `N * 4` from there, with EPC at `+0x88` from the TCB. Every offset
`OpenTh` writes was checked against that formula and agrees.

This is not two structures that happen to overlap. A TCB *is* a saved thread, and the
handler saving into it is what makes a switch possible.

## THR-4: Status encoding — free is `0x1000`, not zero

| Status | Meaning |
| --- | --- |
| `0x1000` | free |
| `0x4000` | allocated |

**This is the opposite convention from event descriptors**, where free is `0x0000`
(`EVT-4`). The finder compares for equality with `0x1000`.

The consequence must be handled at init: a zero-filled TCB table contains **no free
entries**, and `OpenTh` returns `-1` for every call. `THR-6` covers it.

## THR-5: Behaviour

```
findFreeTcb():  first index whose status is 0x1000, or -1
OpenTh(pc, sp, gp):
                i = findFreeTcb(); if (i < 0) return -1
                t = &tcb[i]
                t->status = 0x4000
                t->field04 = 0x1000
                t->reg[$gp] = gp; t->reg[$sp] = sp; t->reg[$fp] = sp; t->epc = pc
                return i | 0xFF000000
CloseTh(handle):
                tcb[handle & 0xFFFF].status = 0x1000
                return 1
```

`OpenTh` writes **only** those four register slots. The rest of the save area keeps
whatever the TCB's previous owner left, so a new thread starts with inherited values in
`$a0`-`$a3`, `$s0`-`$s7`, `$hi`, `$lo` and `Status`. Not an oversight: this interface
passes no arguments to the entry point, and clearing them would diverge for no benefit.

`$fp` is set to the same value as `$sp`.

The handle tag is `0xFF000000`, distinct from the event tag. Neither is validated, and the
index is not bounds-checked — as everywhere else in this ABI.

`CloseTh` always returns 1 and clears nothing else.

## THR-6: Initialising the table

Every TCB's status must be set to `0x1000` at init. Zeroing the memory is not enough
(`THR-4`).

The running thread needs a TCB of its own, marked `0x4000`, with the process control
block pointing at it — the exception handler dereferences `**(0x108)` on entry and has no
fallback if it is null.

### Neither existing check covers this

`THR-6` is a **verification gap**, confirmed by trying it: setting every status to `0`
instead of `0x1000` leaves both the host tests and `tools/checkimage.py` passing.

- the host tests exercise the *logic* — `testFreeIsNotZero` asserts that a zeroed table
  reports no free entries — but they do not build `src/kernel/thread_table.cpp`, which is
  where the init lives, because it writes to absolute low-memory addresses;
- `checkimage` reads the image, and the init's effect only exists at run time.

So a wrong initialisation value here produces a BIOS where `OpenTh` silently always fails,
and nothing currently catches it. This belongs on the emulator-validation list rather than
being papered over: the first thing an emulator run should assert is that `OpenTh`
succeeds.

## THR-7: `ChangeTh` stays on the stub

`ChangeTh` raises a `syscall` with `$a0 = 3` and `$a1` pointing at the target TCB. The
switch itself is a chain handler repointing the process control block; there is no
register shuffling.

It cannot be wired up yet. `Cause.ExcCode` for a syscall is 8, so the interrupt-only EPC
fixup (`EXC-4`) does not apply and EPC points **at** the `syscall`. With no chain handler
to advance it, `ReturnFromException` returns to the same instruction and the exception
repeats forever.

Leaving it on `syscallUnimplemented` returns `-1`, which is a diagnosable failure.
Wiring it up would turn a missing feature into a hang.

### Current limitation this exposes

**No exception is handled yet**, because nothing has been registered in the chains. An
interrupt is survivable — the fixup advances EPC past a GTE command and otherwise the
thread resumes — but any *fault* (syscall, break, address error) loops.

That matches the reference before its own handlers are installed, and it is why the
syscall handler is the next thing needed rather than more thread functions.

## THR-8: Host-testable, with the address read factored out

Same split as `CHAIN-7` and `EVT-8`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| THR-1 | Four slots; `ChangeTh` unimplemented. |
| THR-2 | Base at `*(0x110)`, byte size at `*(0x114)`; ragged sizes truncate. |
| THR-3 | `0xC0`-byte TCB whose `+0x08` onward is the `EXC-3` save area. |
| THR-4 | Free is `0x1000`, allocated `0x4000` — opposite of the event convention. |
| THR-5 | `OpenTh` writes four register slots only; handle tag `0xFF000000`. |
| THR-6 | Init writes `0x1000` into every status, and the running thread's TCB is allocated. **Not covered by either existing check** — needs emulator validation. |
| THR-7 | `ChangeTh` stays on the stub until a syscall chain handler exists. |
| THR-8 | Logic in portable C++; low-memory reads in their own unit. |
