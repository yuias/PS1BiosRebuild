# Specification: The Syscall Chain Handler

Derived from `docs/analysis/15-syscall-handler.md`. This is the node that makes exceptions
survivable, so it is the piece the rest of the kernel has been waiting on.

## SYSC-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(01h)` | `EnqueueSyscallHandler` | `void (int32_t priority)` |
| `B0(10h)` | `ChangeTh` | `int32_t (int32_t handle)` — unblocked by this group |

The verifier itself is not in any table; it is reached only through the chain node.

## SYSC-2: The node has no handler

The chain node is `{next = null, handler = null, verifier}`. The chain walk skips the
handler call when it is null, so the verifier does everything and its return value is
discarded except by the walk's own "did this node claim it" test.

Nodes are permitted to work this way. Do not "complete" the node by moving work into a
handler: the split changes nothing here and the verifier's tail does not return.

## SYSC-3: Everything reads and writes saved state

The verifier reaches the running thread through `**(0x108)` and operates entirely on the
save area inside that TCB. It must never touch a live register to change what the thread
resumes with — the thread's registers were spilled before the walk started and
`ReturnFromException` will reload them from the save area.

Offsets used, all from `EXC-3`/`THR-3`:

| TCB offset | Contents |
| --- | --- |
| `+0x10` | the thread's `$v0` — how a syscall returns a value |
| `+0x18` | the thread's `$a0` — the syscall number |
| `+0x1C` | the thread's `$a1` — the new TCB for a thread switch |
| `+0x88` | EPC |
| `+0x94` | `Status` |
| `+0x98` | `Cause` |

## SYSC-4: Exception dispatch

```
code = Cause & 0x3C
if (code == 0)     return 0        # interrupt -- not this node's
if (code == 0x20)  -> syscall      # 0x20 >> 2 == 8, ExcCode Syscall
                   -> systemError
```

Interrupts must return 0 so the walk continues to whatever else is registered. Claiming
them here would starve every interrupt handler.

## SYSC-5: Syscall dispatch

```
epc = tcb->epc
n   = tcb->reg[$a0]
tcb->epc = epc + 4                 # unconditionally, before the range check
if (n >= 4) -> badSyscall
switch (n) { 0: return; 1: enter; 2: exit; 3: change }
```

**EPC advances before the range check.** A bad syscall number must not re-execute the
instruction; that is the difference between a diagnosable error and a hang.

## SYSC-6: `$a0 == 1` and `$a0 == 2` — critical sections

```
enter:  tcb->reg[$v0] = ((tcb->sr & 0x404) == 0x404) ? 1 : 0
        tcb->sr &= ~0x404
exit:   tcb->sr |= 0x404
```

The mask is `Status` bit 2 (`IEp`) and bit 10 (`Im[2]`) — **`IEp`, not `IEc`.**

`ReturnFromException` ends with `rfe`, which pops the mode stack: `IEp` becomes `IEc`.
So `IEp` is the bit that decides whether the resumed thread has interrupts enabled, and
writing `IEc` instead would be discarded by the pop.

`enter` reports the previous state through the thread's saved `$v0`. `exit` reports
nothing.

## SYSC-7: `$a0 == 3` — thread switch

```
*pcb = tcb->reg[$a1]
tcb->reg[$v0] = 1
```

One store to the process control block. `ReturnFromException` re-derives the TCB from
`0x108`, so it restores from the new thread.

`$v0 = 1` goes into the **outgoing** thread's save area, which is what that thread sees
when something switches back to it.

## SYSC-8: `$a0 >= 4`

Deliver an event with class `0xF0000010` and spec `0x4000`, then return from the
exception. The thread resumes at `epc + 4` with its `$v0` untouched.

### Not yet wired: the delivery itself

`DeliverEvent` is `B0(07h)` and is not implemented. The dispatch core still selects the
spec and the tests still assert it, but the shim currently drops it, so a bad syscall or a
fault reports nothing through the event mechanism.

The consequences are bounded: a bad syscall still resumes correctly, and a fault still
stops with a POST code. Only the event notification is missing, and connecting it is one
call once that group lands.

## SYSC-9: Every syscall path ends in `ReturnFromException`

All four cases and the bad-number case finish by calling `ReturnFromException`, which does
not return. So the syscall path **never rejoins the chain walk**: later nodes are not
visited and the exit buffer is not consulted.

This is not an optimisation to undo. Returning to the walk instead would run the remaining
nodes for an event they have nothing to do with, and then leave through the exit buffer,
which software may have redirected.

## SYSC-10: The fault path

Deliver an event with class `0xF0000010` and spec `0x1000`, then stop.

The reference stops by calling `A0(40h)`, whose table entry is a thunk that re-enters
`A0(40h)` — a deliberate infinite loop, the system-error dead end a development unit's
debugger breaks into.

### Deviation: post a code before stopping

`A0(40h)` is one of the unbound self-referential slots (`HEAP-9`) and stays on
`syscallUnimplemented` here, which returns `-1` rather than hanging. So our fault path must
supply its own stop.

It writes `0xFE` to the boot-status register (`BOOT-12`'s unhandled-exception code) and
then spins. Same observable outcome as the reference — the machine stops — but visible from
outside without a debugger, which is the whole point of having that register.

## SYSC-11: What this unblocks, and what it does not

With this node registered, `Cause.ExcCode == 8` advances EPC, so `ChangeTh` becomes
implementable and is wired up (`THR-7` is satisfied).

Still not handled: **interrupts**. This node returns 0 for them and nothing else is
registered, so an interrupt saves state, walks the chains, finds no taker, and resumes.
That is survivable but means no timer, no controller, no CD-ROM. The interrupt verifier
that reads `I_STAT`/`I_MASK` is the next thing needed.

## SYSC-12: Host-testable core, target-only tail

The dispatch logic — decoding `Cause`, selecting the syscall, mutating the save area — is
portable and host-tested. The tail is not: `ReturnFromException` is assembly and the fault
path touches a hardware register.

So the portable core returns an **action** and the target shim performs it:

| Action | Target shim does |
| --- | --- |
| `NotMine` | return 0 to the chain walk |
| `Resume` | call `ReturnFromException`, which does not return |
| `SystemError` | post `0xFE` and spin |

The interesting failure modes — a wrong mask, the wrong TCB offset, a missing EPC advance —
are all in the core, which is exactly the part the tests reach.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SYSC-1 | `C0(01h)` registers the node; `B0(10h)` becomes implementable. |
| SYSC-2 | Node is verifier-only; a null handler is legitimate. |
| SYSC-3 | All state changes go through the TCB save area, never live registers. |
| SYSC-4 | Interrupts return 0; `ExcCode 8` is handled; everything else is a fault. |
| SYSC-5 | EPC advances by 4 before the syscall number is range-checked. |
| SYSC-6 | Critical sections manipulate `IEp` and `Im[2]`, not `IEc`. |
| SYSC-7 | A switch is one store to the process control block. |
| SYSC-8 | Bad syscall numbers deliver class `0xF0000010`, spec `0x4000`. |
| SYSC-9 | Syscall paths end in `ReturnFromException` and never rejoin the walk. |
| SYSC-10 | Faults deliver spec `0x1000` then stop, posting `0xFE` first. |
| SYSC-12 | Portable core returns an action; the target shim performs it. |
