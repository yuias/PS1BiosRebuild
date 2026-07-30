# Analysis: Thread Control Blocks

Covers the TCB table and the functions that allocate and release entries. `ChangeTh` is
described but not implementable yet; see the end.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1f88 0x2110
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `C0(05h)` | `0x1F88` | `0x90` | find a free TCB |
| `B0(0Eh)` | `0x2018` | `0x90` | `OpenTh(pc, sp, gp)` |
| `B0(0Fh)` | `0x20A8` | `0x2C` | `CloseTh(handle)` |
| `B0(10h)` | `0x20D4` | `0x3C` | `ChangeTh(handle)` |

## Low-memory pointers

| Address | Contents |
| --- | --- |
| `0x00000108` | pointer to the process control block; its first word is the running TCB |
| `0x00000110` | TCB table base |
| `0x00000114` | TCB table size, **in bytes** |

Same shape as the event table's `0x120`/`0x124`, and read through the kseg1 alias in the
same way.

## TCB layout — and it closes the loop with the exception handler

`OpenTh` computes the TCB address as `(index << 2) - index` then `<< 6`, i.e.
`index * 3 * 64` = **`index * 0xC0`**. So a TCB is 192 bytes.

The fields it writes are the proof that the exception handler's save area lives inside
the TCB exactly as `docs/analysis/11-exception-entry.md` deduced:

| `OpenTh` writes | Value | Register-area interpretation |
| --- | --- | --- |
| `+0x00` | `0x4000` | status |
| `+0x04` | `0x1000` | not read by anything analysed so far |
| `+0x78` | `gp` | `TCB + 8 + 28*4` — register 28, `$gp` |
| `+0x7C` | `sp` | `TCB + 8 + 29*4` — register 29, `$sp` |
| `+0x80` | `sp` | `TCB + 8 + 30*4` — register 30, `$fp` |
| `+0x88` | `pc` | `TCB + 8 + 0x80` — the EPC slot |

Every offset lands exactly where `$k0 = TCB + 8` and "register `N` at `N * 4`" predicts.
So the layout is:

| Offset | Contents |
| --- | --- |
| `0x00` | status |
| `0x04` | unestablished; `OpenTh` sets `0x1000` |
| `0x08`-`0x98` | the exception save area — registers, EPC, `$hi`, `$lo`, `Status`, `Cause` |
| `0x9C`-`0xBF` | unused by anything analysed |

`OpenTh` sets `$fp` to the same value as `$sp`, which is the right starting state for a
frame-pointer-using function entered at `pc`.

Note it writes **only** those four register slots. Everything else in the save area keeps
whatever the previous owner of the TCB left, so a new thread starts with inherited
garbage in `$a0`-`$a3`, `$s0`-`$s7`, `$hi`/`$lo` and `Status`. That is not an oversight to
fix — a thread's entry point receives no arguments through this interface.

## `C0(05h)` — find a free TCB

```
size  = *(0x114)
count = size / 0xC0
base  = *(0x110)
end   = base + count * 0xC0
if (!(base < end)) return -1
for (cur = base; cur < end; cur += 0xC0)
    if (*(cur + 0) == 0x1000)          # status == free
        return (cur - base) / 0xC0
return -1
```

Structurally identical to the event finder, with one crucial difference.

### Free is `0x1000` for threads, `0x0000` for events

The event finder looks for `status == 0`. This one looks for `status == 0x1000`, tested
with `bne`:

```
addiu $a0, $zero, 0x1000
lw    $t0, 0x0($v1)
bne   $a0, $t0, next
```

So a zero-filled TCB table has **no** free entries and `OpenTh` returns `-1` forever.
Initialising the table means writing `0x1000` into every status word, not just clearing
the memory.

The two tables using opposite conventions for "free" is the sort of thing that produces
a BIOS where threads silently never open.

## `B0(0Eh)` `OpenTh(pc, sp, gp)`

```
index = findFreeTcb()
if (index == -1) return -1
t = &tcb[index]
t->status = 0x4000
t->field04 = 0x1000
t->reg[gp] = gp
t->reg[sp] = sp
t->reg[fp] = sp
t->epc     = pc
return index | 0xFF000000
```

Handle tag is `0xFF000000`, distinct from the event tag `0xF1000000`. Neither is
validated — the index is recovered with `& 0xFFFF` as everywhere else.

## `B0(0Fh)` `CloseTh(handle)`

```
tcb[handle & 0xFFFF].status = 0x1000
return 1
```

Sets the status back to the free value and returns 1. No validation, nothing else
cleared.

## `B0(10h)` `ChangeTh(handle)` — a `syscall`, not a call

```
$a0 = 3
$a1 = &tcb[handle & 0xFFFF]
jal  0x650                      # `syscall` ; `jr $ra`
```

`0x650` is a two-instruction stub: `syscall` followed by `jr $ra`.

So switching threads is done by **raising an exception**, not by calling a function. This
is what makes the exception design coherent:

- the handler saves the interrupted thread's entire state into whichever TCB the process
  control block currently points at;
- a chain handler recognises `Cause.ExcCode == 8` (syscall) with `$a0 == 3` and repoints
  the process control block at the TCB in `$a1`;
- `ReturnFromException` then restores from the *new* TCB and `rfe`s into it.

The switch needs no register shuffling of its own. It is one pointer store between an
existing save and an existing restore.

### Why it is not implemented yet

`ChangeTh` is unimplementable until a chain handler recognises syscalls. `Cause.ExcCode`
for a syscall is 8, so the interrupt-only EPC fixup does not apply and EPC points **at**
the `syscall` instruction. With no handler to advance it, `ReturnFromException` returns
to the same instruction and the exception repeats forever.

That is a property of the current state, not of `ChangeTh`: **any** exception is
currently unhandled, and any non-interrupt one loops. Wiring `ChangeTh` up before the
syscall handler exists would turn a missing feature into a hang.
