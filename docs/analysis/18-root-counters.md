# Analysis: The Root Counter API

Covers the six functions software uses to drive the three root counters. These are the
missing half of `docs/analysis/16-interrupt-nodes.md`: `C0(00h)` masks the timers and
deliberately never re-enables them, so until these exist there is no way to start one.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x15d8 0x1794   # all six
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `C0(0Ah)` | `0x15D8` | `0x20` | `ChangeClearRCnt(spec, flag)` |
| `B0(02h)` | `0x15F8` | `0xB4` | `SetRCnt(spec, target, mode)` |
| `B0(03h)` | `0x16AC` | `0x38` | `GetRCnt(spec)` |
| `B0(04h)` | `0x16E4` | `0x44` | `StartRCnt(spec)` |
| `B0(05h)` | `0x1728` | `0x34` | `StopRCnt(spec)` |
| `B0(06h)` | `0x175C` | `0x38` | `ResetRCnt(spec)` |

Slots read out of the tables in the kernel image, as in
`docs/analysis/17-deliver-event.md`:

```sh
python3 -c "
import struct;k=open('assets/SCPH-7000.bin','rb').read()[0x10000:]
w=lambda v: struct.unpack_from('<I',k,v-0x500)[0]
print('C0(0Ah)=%08x' % w(0x674+0x0A*4), ['B0(%02Xh)=%08x' % (i,w(0x874+i*4)) for i in range(2,7)])"
```

### Across the reference images

`SCPH-1000` puts the block at `0x1598`, shifted `-0x40` as elsewhere. Over the whole
`0x1BC` bytes **exactly one word differs**, and it is not code:

```sh
python3 -c "
import struct
b=lambda n,a: open(f'assets/{n}.bin','rb').read()[0x10000:][a-0x500:a-0x500+0x1bc]
a,c=b('SCPH-1000',0x1598),b('SCPH-7000',0x15d8)
print([(hex(i),hex(struct.unpack_from('<I',a,i)[0]),hex(struct.unpack_from('<I',c,i)[0]))
       for i in range(0,0x1bc,4)
       if struct.unpack_from('<I',a,i)[0]!=struct.unpack_from('<I',c,i)[0]])"
```

The word is `ChangeClearRCnt`'s `addiu` holding the enable-flag table's address —
`0x85F0` in `SCPH-1000`, `0x8600` in the other two. `SCPH-7000` and `SCPH-7502` are
byte-identical. So the logic is not version-specific.

## The two data tables

| Address | Contents |
| --- | --- |
| `0x6D40` | pointer to `0x1F801070`, the interrupt registers |
| `0x6D44` | pointer to `0x1F801100`, the root counters |
| `0x6D48` | four I_MASK bits, one word each: `0x10`, `0x20`, `0x40`, `0x01` |
| `0x8600` | four enable flags, one word each — the `IRQ-6c` flags |

`0x6D48` holds the **same four bits** the interrupt verifiers test with immediate `andi`
masks (`docs/analysis/16-interrupt-nodes.md`). It has four entries, so it covers VBLANK,
which matters below.

`0x8600` is the same table `C0(00h)` initialises to 1 and the four handlers read before
acknowledging.

## `C0(0Ah)` `ChangeClearRCnt` — the `IRQ-6c` flags have a public setter

```
flags = 0x8600                          # lui/addiu, hence the one differing word
old = *(flags + spec * 4)
*(flags + spec * 4) = flag
return old
```

Seven instructions. This settles what `docs/spec/14-interrupt-nodes.md` recorded as
unestablished: the per-source flag is not an internal detail, it is a documented knob with
its own syscall slot, and the name says what it controls — whether the handler *clears*
(acknowledges) that root counter.

So `IRQ-6c`'s reading is now supported by evidence rather than inference: a caller sets
the flag to 0 precisely when it intends to acknowledge `I_STAT` itself. The event is still
delivered by the verifier either way, which is the point.

**No masking and no range check at all.** Unlike all five `B0` functions below, `spec` is
not `andi`-ed with `0xFFFF` and is not compared against 3, so the index is used raw.

## The `0xFFFF` mask, and the dead comparison it replaced

All five `B0` functions begin `andi $4, $4, 0xffff`.

`SetRCnt` additionally computes `spec ^ 0xF2000000` and tests it for zero at `0x1620`-
`0x1630`. That test can never pass: `spec` was masked to 16 bits four instructions
earlier. Everything it guards is unreachable:

```
1630:  sltiu $2, $2, 0x1        # $2 = (spec == 0xF2000000), so always 0
1638:  bnez  $2, 0x164c         # never taken
1640:  ori   $24, $2, 0x1       # $24 = 1
1644:  beqz  $24, 0x1674        # never taken -- 0x1670..0x1688 is dead code
```

The interesting part is that the mask makes the comparison *redundant rather than wrong*.
`0xF2000000 | n` is the event class the interrupt nodes report under (`IRQ-3`), and
masking it with `0xFFFF` yields `n`. So a caller may pass either a bare counter number or
the counter's event class, and the five `B0` functions treat them identically — by
accident of the mask, not by the comparison that was clearly meant to do it.

`ChangeClearRCnt` has no mask, so it does **not** accept the class form.

## `B0(02h)` `SetRCnt(spec, target, mode)`

```
spec &= 0xFFFF; target &= 0xFFFF
if (spec >= 3) return 0

c = *(0x6D44) + spec * 0x10
c->mode   = 0                            # sh, offset 0x04
c->target = target                       # sh, offset 0x08

word = (mode & 0x10) ? 0x49 : 0x48
if (!(mode & 0x0001)) word |= 0x100
if ( mode & 0x1000)   word |= 0x010
c->mode = word                           # sh, offset 0x04
return 1
```

Three sixteen-bit stores, in that order. Writing `mode` twice is not redundant — the
first write is `0`, which is how the counter is stopped before its target is changed.

### The `mode` argument is a BIOS-level encoding, not the hardware register

Only three bits of the argument are examined, and each contributes a different bit to the
hardware word:

| Argument bit | Effect on the counter mode word |
| --- | --- |
| `0x0001` | when **clear**, sets `0x100` |
| `0x0010` | selects `0x49` instead of `0x48` as the base |
| `0x1000` | sets `0x010` |

Everything else in the argument is ignored, and the base `0x48` is always present. What
those hardware bits do is not established by this reading — only which argument bit
produces which. Note the inversion on `0x0001`: it is the only one that acts when clear.

## `B0(03h)` `GetRCnt(spec)`

```
spec &= 0xFFFF
if (spec >= 3) return 0
return *(uint16_t*)(*(0x6D44) + spec * 0x10)     # lhu, offset 0x00
```

`lhu`, so the count is zero-extended and never negative. An out-of-range `spec` returns
`0`, which is indistinguishable from a counter that really reads zero.

## `B0(04h)` `StartRCnt(spec)` — the mask bit is set before the range check

```
16e4:  $2  = *(0x6D40)
16e8:  spec &= 0xFFFF
16fc:  $24 = *(0x6D48 + spec * 4)
1700:  $14 = I_MASK
1704:  $1  = spec < 3
1708:  $25 = $14 | $24
170c:  bnez $1, 0x171c
1710:  I_MASK = $25                      # DELAY SLOT -- always executed
1714:  jr $ra; move $2, $zero            # spec >= 3: return 0
171c:  return 1
```

The store is in the branch's delay slot, so **the mask bit is written whatever `spec`
is**, and only the return value depends on the range check.

Combined with `0x6D48` having a fourth entry, this gives a concrete and surprising
result: **`StartRCnt(3)` enables VBLANK's I_MASK bit and returns 0.** The caller is told
it failed; the interrupt is now unmasked. Since `C0(00h)` already registers a VBLANK node,
that is a working way to start VBLANK interrupts by calling a function that reports
failure.

For `spec >= 4` the table read runs past its four entries into `0x6D58`, the node array,
whose first word is zero — so the `or` is a no-op there in this image. That is reading
past the end of a table, not a defined behaviour.

## `B0(05h)` `StopRCnt(spec)` — no range check at all

```
spec &= 0xFFFF
I_MASK &= ~*(0x6D48 + spec * 4)
return 1
```

No `slti`, no early return, and the result is unconditionally `1`. So `StopRCnt` is not
the mirror of `StartRCnt`: it masks VBLANK off for `spec == 3` *and reports success*,
where `StartRCnt(3)` reports failure for the symmetric operation.

## `B0(06h)` `ResetRCnt(spec)`

```
spec &= 0xFFFF
if (spec >= 3) return 0
*(uint16_t*)(*(0x6D44) + spec * 0x10) = 0        # sh, offset 0x00
return 1
```

Writes the count, not the mode, so the counter keeps running with its configuration
intact.

## The range checks do not agree with each other

Worth tabulating, because no two of these are quite the same:

| Function | `spec & 0xFFFF` | Range check | Effect when `spec == 3` | Returns |
| --- | --- | --- | --- | --- |
| `ChangeClearRCnt` | no | none | writes flag `[3]` | old flag |
| `SetRCnt` | yes | `< 3` | nothing | `0` |
| `GetRCnt` | yes | `< 3` | nothing | `0` |
| `StartRCnt` | yes | `< 3`, **after** the store | VBLANK unmasked | `0` |
| `StopRCnt` | yes | none | VBLANK masked | `1` |
| `ResetRCnt` | yes | `< 3` | nothing | `1` on success, `0` here |

The three functions that touch a *counter* refuse `spec == 3`, correctly — there are only
three counters. The two that touch *I_MASK* accept it, because their table has an entry
for VBLANK. `StartRCnt` is caught between the two and does both.
