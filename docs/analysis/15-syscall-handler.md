# Analysis: The Syscall Chain Handler

Covers `C0(01h)` and the chain node it registers — the only thing the reference puts in
the exception chains by default, and the piece that makes faults survivable.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1a00 0x1b20   # the verifier
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1b20 0x1b44   # C0(01h)
```

## Identification

| Slot | Kernel address | Function |
| --- | --- | --- |
| `C0(01h)` | `0x1B20` | `EnqueueSyscallHandler(priority)` |
| — | `0x6DA8` | the chain node, static kernel data |
| — | `0x1A00` | the verifier |
| — | `0x6C60` | the four-entry syscall jump table |

`C0(01h)` is four instructions: it calls `SysEnqIntRP(priority, &node)` with the node at
`0x6DA8`. The ROM init sequence calls it with priority `0`.

## The node has no handler

```
0x6DA8: next     = 0
0x6DAC: handler  = 0
0x6DB0: verifier = 0x1A00
```

`handler` is **null**. The chain walk is

```
if (verifier == 0) skip
v = verifier()
if (v == 0) skip
if (handler == 0) skip
handler(v)
```

so a null handler means the verifier's return value is computed and then discarded. The
verifier does all the work.

That is worth knowing before designing anything around the chain format: the
verifier/handler split is a convenience, not a contract. A node may be pure verifier.

## Reaching the interrupted thread

```
$t6 = *(0xA0000108)              # PCB pointer
$v0 = *($t6)                     # the running TCB
$a0 = $t6                        # kept for the thread switch
$v1 = *($v0 + 0x98)              # TCB+0x98 = saved Cause
$v1 &= 0x3C
```

Everything the verifier reads and writes is **saved state inside the TCB**, never a live
register. That is what makes the whole design work: the verifier runs long after the
thread's registers were spilled, and `ReturnFromException` will reload them, so mutating
the save area is how you change what the thread resumes with.

## Exception dispatch

```
if ((Cause & 0x3C) == 0)     return 0          # interrupt -- not this node's business
if ((Cause & 0x3C) == 0x20)  goto syscall      # 0x20 >> 2 == 8 == ExcCode Syscall
                             goto systemError  # anything else
```

Only two cases are recognised. An interrupt returns 0 so the walk moves on to whatever
else is registered; a syscall is handled here; every other exception is a fault.

## Syscall dispatch

```
epc = *(tcb + 0x88)
n   = *(tcb + 0x18)             # TCB+8+4*4 -- the thread's saved $a0
*(tcb + 0x88) = epc + 4         # advance past the `syscall`, unconditionally
if (n >= 4) goto badSyscall
jr  *(0x6C60 + n * 4)
```

The syscall number is the interrupted thread's **`$a0`**, read out of the save area. EPC
is advanced by 4 before the range check, so even a bad number does not re-execute the
instruction — which is what keeps a wrong syscall from looping.

Jump table at `0x6C60`:

| `$a0` | Target | Meaning |
| --- | --- | --- |
| `0` | `0x1AD8` | return from exception |
| `1` | `0x1A60` | enter critical section |
| `2` | `0x1A98` | exit critical section |
| `3` | `0x1AAC` | change thread |

### `$a0 == 1` — enter critical section

```
sr = *(tcb + 0x94)
*(tcb + 0x10) = ((sr & 0x404) == 0x404) ? 1 : 0     # TCB+8+2*4 -- the thread's $v0
*(tcb + 0x94) = sr & ~0x404
```

Returns 1 through the thread's saved `$v0` if interrupts were enabled, then disables
them.

**The mask is `0x404`: `Status` bit 2 (`IEp`) and bit 10 (`Im[2]`).** Not `IEc`.

That is the detail to get right. `ReturnFromException` ends with `rfe`, which pops the
mode stack — `IEp` moves into `IEc`, `IEo` into `IEp`. So the bit that determines whether
the *resumed* thread has interrupts enabled is `IEp`, and writing `IEc` would be
overwritten by the pop.

### `$a0 == 2` — exit critical section

```
*(tcb + 0x94) = *(tcb + 0x94) | 0x404
```

Same reasoning, opposite direction. Note it does not report the previous state.

### `$a0 == 3` — change thread

```
*(pcb) = *(tcb + 0x1C)          # TCB+8+5*4 -- the thread's saved $a1
*(tcb + 0x10) = 1               # the old thread's $v0 = 1
```

One store. The process control block now points at the TCB `$a1` named, and
`ReturnFromException` — which re-derives the TCB from `0x108` rather than caching it —
restores from the new one.

This is why `ReturnFromException` re-reads the pointer instead of trusting `$k0`: a
switch happens between the save and the restore.

`$v0 = 1` is written into the **outgoing** thread's save area, so it is what that thread
sees when it is eventually switched back to.

### `$a0 >= 4`

```
DeliverEvent(0xF0000010, 0x4000)
goto returnFromException
```

### Every path ends in `ReturnFromException`

Cases 1, 2 and 3 all branch to `0x1AD8`, which is

```
jal 0xF40                       # ReturnFromException
```

and `ReturnFromException` does not return — it `rfe`s into the thread. So the syscall path
**never returns to the chain walk**: the remaining nodes are not visited and the exit
buffer is not used.

The instructions after that `jal` are unreachable.

## The fault path

```
DeliverEvent(0xF0000010, 0x1000)
jal 0x6A80
```

`0x6A80` is a cross-vector thunk — `addiu $t2, $zero, 0xa0` / `jr $t2` /
`addiu $t1, $zero, 0x40` — so it calls `A0(40h)`. And `A0(40h)` in the master table points
at `0xBFC0D8E0`, which is itself a thunk re-entering `A0(40h)`.

So an unrecognised exception **hangs deliberately**: deliver an event describing it, then
spin in a self-referential slot. That is the reference's system-error dead end, and it is
where a development unit's debugger would be expected to break in.

Event class `0xF0000010` is used for both the fault path (spec `0x1000`) and the bad
syscall number (spec `0x4000`). The class's documented name is not established from the
image; recorded as the raw values.

## What this unblocks

With this node registered, EPC advances past a `syscall`, so `ChangeTh` — which is nothing
but `syscall` with `$a0 = 3` — becomes implementable. It also means an unhandled fault
becomes a diagnosable hang with an event delivered, rather than a silent loop between the
handler and `ReturnFromException`.
