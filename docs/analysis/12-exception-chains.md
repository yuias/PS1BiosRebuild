# Analysis: Exception Chain Registration

Covers `C0(02h)` and `C0(03h)` — the pair that adds and removes nodes from the four
handler chains the exception handler walks. The chains' contents (the event model) are
still a separate pass; this is just the list plumbing.

```sh
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 \
    --range 0x1420 0x1508
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `C0(02h)` | `0x1420` | `0x24` | `SysEnqIntRP(priority, node)` |
| `C0(03h)` | `0x1444` | `0xC4` | `SysDeqIntRP(priority, node)` |

## `SysEnqIntRP` — push front

```
lui   $t6, 0xa000
lw    $t6, 0x100($t6)           # chain table, via the UNCACHED alias
sll   $t7, $a0, 3               # priority * 8
addu  $v1, $t6, $t7             # &table[priority]
lw    $a2, 0($v1)               # old head
sw    $a1, 0($v1)               # table[priority] = node
move  $v0, $zero
jr    $ra
sw    $a2, 0($a1)               # node->next = old head
```

Nine instructions. Pushes onto the front of chain `priority` and returns 0
unconditionally.

It only writes `node->next`; `node->handler` and `node->verifier` are the caller's to
fill in beforehand.

### No bounds check on `priority`

`priority` is shifted and added with no validation, so `SysEnqIntRP(4, node)` writes
eight bytes past the four-entry table and corrupts whatever follows it.

### The table pointer is read uncached

`SysEnqIntRP` and `SysDeqIntRP` both read the table pointer from `0xA0000100`, the
kseg1 alias, while the exception handler reads it from plain `0x100` in kuseg.

On this machine that is not a behavioural difference: the R3000A's data cache is the
scratchpad only, so ordinary RAM loads are uncached either way. The pointer is also
written once during init and never again. Recorded because the instruction streams
differ, not because the choice matters.

## `SysDeqIntRP` — unlink

Reconstructed from the control flow:

```
slot = &table[priority]
cur  = *slot
prev = slot
if (cur == 0) return nullptr
if (cur == node) { *prev = cur->next; return cur; }

next = cur->next
if (next == 0) return nullptr           # single node, not the one
loop:
    prev = cur
    cur  = next
    if (cur == node) break
    next = cur->next
    if (next != 0) goto loop
if (cur != node) return nullptr
*prev = cur->next
return cur
```

Walks the chain tracking `prev`, unlinks the node if it is found, and returns the node
or null.

### Two dead paths that look like a wild write

The function's prologue is `addiu $sp, $sp, -0x8` and it never stores anything to the
stack, yet there are two `lw $v1, 0($sp)` instructions — at `0x14A4` and `0x14B8` —
loading `prev` from an uninitialised word. If either were reachable, the unlink
`sw $t9, 0($v1)` at `0x14F8` would write through a garbage pointer.

Both are unreachable:

- `0x14A4` is the fall-through of `bne $a2, $a1, 0x14B0` at `0x149C`. That code is only
  entered from `bne $a2, $a1, 0x1484` at `0x146C`, which already established
  `cur != node`, and neither register is written in between. So the branch is always
  taken.
- `0x14B8` is the fall-through of `bnez $v0, 0x14C8` at `0x14B0`. `$v0` was proven
  non-zero at `0x148C` and is not written in between, so that branch is always taken
  too.

They are spill-reload leftovers on paths the optimiser proved impossible. The function
is correct as written.

This matters for the reimplementation: transcribing the disassembly literally would
copy dead code carrying a fake defect. The clean algorithm above is what the reachable
paths actually do.

## What a node looks like

Confirmed against the handler's walk in
`docs/analysis/11-exception-entry.md`:

| Offset | Field |
| --- | --- |
| `0x0` | `next` |
| `0x4` | `handler` |
| `0x8` | `verifier` |

The registration pair only ever touches `next`. Nodes are caller-allocated — neither
function allocates or frees — so their storage has to outlive their registration.

## Ordering consequence

Because `SysEnqIntRP` pushes onto the front, **the most recently registered node in a
chain runs first**. Combined with the handler visiting every node of every chain with
no early exit, the full order is: chain 0's nodes newest-first, then chain 1's, and so
on. Anything that cares about being consulted before another handler on the same
priority has to register later.
