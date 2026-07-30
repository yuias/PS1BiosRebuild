# Analysis: The Default Interrupt Node

Covers the second interrupt registration the reference offers, and the one that reaches
every source the timer and VBLANK nodes do not — CD-ROM, DMA, SPU, SIO, PIO and the
controller/memory-card line.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2724 0x278c   # C0(0Ch)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x278c 0x27a0   # C0(0Dh)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2458 0x2724   # the verifier
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `C0(0Ch)` | `0x2724` | `0x68` | `InitDefInt(priority)` |
| `C0(0Dh)` | `0x278C` | `0x14` | `SetIrqAutoAck(spec, flag)` |
| — | `0x2458` | `0x2CC` | the verifier, reached only through the node |

## The node is verifier-only

```
node @ 0x6D98: { next = 0, handler = 0, verifier = 0x2458 }
```

Same shape as the syscall node (`docs/analysis/15-syscall-handler.md`), not the timer
nodes: a null handler, so the verifier does everything.

## `C0(0Ch)` `InitDefInt(priority)`

```
for (i = 0; i < 11; ++i) *(0x8610 + i * 4) = 0      # unrolled: 3 stores then 2x4
SysEnqIntRP(priority, &node@0x6D98)
```

`$a0` is never written, so the caller's priority passes straight through to
`SysEnqIntRP` — the same shape as `EnqueueSyscallHandler`.

The eleven words at `0x8610` are the auto-acknowledge flags, one per `I_STAT` bit. They
are **zeroed**, which as the verifier shows means nothing is acknowledged by default.

`0x8610` sits immediately after the four root-counter clear flags at `0x8600`
(`docs/analysis/18-root-counters.md`), so the two tables are adjacent but separately
indexed — `0x8600` by the `IRQ-3` source order, `0x8610` by `I_STAT` bit number.

## `C0(0Dh)` `SetIrqAutoAck(spec, flag)`

```
*(0x8610 + spec * 4) = flag
```

Five instructions. No mask, no range check, no return value — `$v0` is untouched, so what
a caller sees is whatever was already there.

The counterpart of `ChangeClearRCnt` (`C0(0Ah)`) for the other sources, and the same
shape, except that `ChangeClearRCnt` returns the previous value and this does not.

## The verifier

```
regs = *(0x6D40)                              # 0x1F801070
for each (bit, class) in the fixed order below:
    if ((I_MASK & bit) && (I_STAT & bit))
        DeliverEvent(class, 0x1000)
    regs = *(0x6D40)                          # re-read; DeliverEvent clobbers it

mask = 0
for (i = 0; i < 11; ++i)
    if (*(0x8610 + i * 4) != 0) mask |= 1 << i
I_STAT = ~mask

return 0
```

### It never claims the interrupt

`move $2, $zero` in the return's delay slot, on every path. So unlike the timer handlers
(`IRQ-6b`) this node always returns 0, the chain walk continues, and the exception leaves
through the normal exit rather than `ReturnFromException`.

### Every pending source is reported in one pass

There is no early exit. A single exception with three sources pending delivers three
events. That is the opposite of the timer nodes, which service one source per exception
and rely on the interrupt staying asserted.

### The acknowledge is one write, and by default it clears nothing

The mask is built from the flags, not from what was delivered, so the write happens
whatever happened above it — and it clears the opted-in bits whether or not they were
pending.

With `InitDefInt`'s zeroed table, `mask = 0` and the store is `I_STAT = 0xFFFFFFFF`.
`I_STAT` bits are preserved by a written `1` (`IRQ-6a`), so **that clears nothing at
all.** A caller opts a source in with `SetIrqAutoAck(bit, 1)`.

### The source table

Extracted mechanically, and identical in all three reference images:

```sh
python3 - <<'EOF'
import struct
k=open('assets/SCPH-7000.bin','rb').read()[0x10000:]
w=lambda v: struct.unpack_from('<I',k,v-0x500)[0]
mask=None
for a in range(0x2458,0x2724,4):
    i=w(a); op=i>>26
    if op==0x0C and ((i>>21)&0x1F)!=4: mask=i&0xFFFF          # andi, not into $a0
    if op==0x0D and ((i>>16)&0x1F)==4 and mask is not None:    # ori $4, $4, n
        print(f"bit {mask.bit_length()-1:>2} -> {0xF0000000|(i&0xFFFF):#010x}"); mask=None
EOF
```

| Test order | `I_STAT` bit | Source | Class |
| --- | --- | --- | --- |
| 1 | 2 | CD-ROM | `0xF0000003` |
| 2 | 9 | SPU | `0xF0000009` |
| 3 | 1 | GPU | `0xF0000002` |
| 4 | 10 | PIO / lightpen | `0xF000000A` |
| 5 | 8 | SIO | `0xF000000B` |
| 6 | 0 | VBLANK | `0xF0000001` |
| 7 | 4 | Timer 0 | `0xF0000005` |
| 8 | 5 | Timer 1 | `0xF0000006` |
| 9 | 6 | Timer 2 | **`0xF0000006`** |
| 10 | 7 | Controller / memory card | `0xF0000008` |
| 11 | 3 | DMA | `0xF0000004` |

The test order is not the bit order and no reason for it is visible; recorded as observed.

### Timer 2 is reported under Timer 1's class

Rows 8 and 9 deliver the **same class**. Following the pattern — bit 4 is `0x…05`, bit 5
is `0x…06` — bit 6 should be `0xF0000007`, and `0xF0000007` is delivered by nothing.

Checked in all three images: the same `ori $4, $4, 0x6`. So it is shipped behaviour, not a
build accident, and software that opened an event on `0xF0000007` never saw a tick while
software on `0xF0000006` saw two timers.

### Two class families for the same hardware

Timers 0-2 and VBLANK are already reported by `C0(00h)`'s nodes as `0xF2000000`-
`0xF2000003` (`IRQ-3`). This node reports the same four sources again as `0xF0000001`,
`0xF0000005`, `0xF0000006`, `0xF0000006`.

Both nodes can be in the chain at once, so a timer tick can produce two deliveries under
two different classes. Which of them runs — and whether the timer node claims the
exception before this one is reached — depends on the registration order and priority,
which the reference's own init decides. **Not established here**: the reference's
`InitDefInt` priority is the caller's argument and this analysis did not read the call
site.

### `$6` is reloaded after every delivery

`*(0x6D40)` is re-read after each `DeliverEvent` call because `$6` is caller-saved. A
compiler artifact with no behavioural meaning, noted only because it makes the
disassembly look like it is re-resolving the register block eleven times.
