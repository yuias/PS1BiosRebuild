# Analysis: The CD-ROM's Interrupt Plumbing

Group 1 of `docs/analysis/43-cdrom-survey.md`. The two chain nodes, the four functions they
name, the acknowledge, and the switch that decides whether any of it happens.

Everything the drive does arrives here first, so this is what the rest of the subsystem is
built on. It is also the only part of the CD-ROM that touches hardware directly.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04850 0xbfc04910   # A0(A2h), A0(A3h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04dec 0xbfc04fbc   # A0(90h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04fbc 0xbfc0506c   # A0(91h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0506c 0xbfc05120   # A0(92h), A0(93h), A0(9Eh)
```

---

## 1. The pointer table, in full

`43` recorded the four CD registers. The table they sit in holds more, and the driver
reaches every one of these the same way — a `lw` of the pointer, then a byte or word access
through it:

| Address | Value | What |
| --- | --- | --- |
| `0xBFC0DF50` | `0x1F801018` | a memory-control register |
| `0xBFC0DF54` | `0x1F801020` | a memory-control register |
| `0xBFC0DF58` | `0x1F801800` | the CD's index register |
| `0xBFC0DF5C` | `0x1F801801` | index-dependent: command, response |
| `0xBFC0DF60` | `0x1F801802` | index-dependent: parameter, interrupt enable |
| `0xBFC0DF64` | `0x1F801803` | index-dependent: interrupt flag |
| `0xBFC0DF68` | `0x1F8010F0` | `DPCR` |
| `0xBFC0DF6C` | `0x1F8010F4` | `DICR` |
| `0xBFC0DF70` | `0x1F8010B0` | DMA channel 3's registers |
| `0xBFC0DF74` | `0x1F801070` | `I_STAT`, with `I_MASK` at `+4` |

So the driver's hardware surface is ten pointers, and the whole subsystem's access to it is
`lw` from a fixed ROM address. Nothing computes an address.

## 2. `A0(A2h)` and `A0(A3h)` — two nodes on chain `0`

```
EnqueueCdIntr():                                   # 0xBFC04850
    node1 = {next: 0, handler: A0(92h), verifier: A0(90h)}    # 0xA00091D0
    SysEnqIntRP(0, node1)
    node2 = {next: 0, handler: A0(93h), verifier: A0(91h)}    # 0xA00091E0
    SysEnqIntRP(0, node2)

DequeueCdIntr():                                   # 0xBFC048D0
    SysDeqIntRP(0, node1); SysDeqIntRP(0, node2)
```

- **Chain `0`**, where the memory card's node goes on chain `2` (`CARD-1`) and the default
  interrupt node on chain `3`. Nothing read so far uses chain `0`, so the CD's nodes are
  walked before every other client of the interrupt path.
- **Neither call is guarded.** `StartCard` deregisters before registering so that a second
  `StartCard` is idempotent (`CARD-5`); this does not, so a second `EnqueueCdIntr` puts both
  nodes on the chain twice.

## 3. `A0(90h)` — the drive's verifier, and the dispatch

```
if ((I_MASK & 0x04) == 0) return 0
status = I_STAT
lastStatus = status                        # 0xA0009150
if ((status & 0x04) == 0) return 0

*index = 1
irq = *(0x1F801803) & 0x07                 # the interrupt cause
if (irq != 0):
    *index = 1
    *(0x1F801803) = 7                      # acknowledge all three cause bits
    delay()
extra = *(0x1F801803) & 0x18               # read before the acknowledge above
if (extra != 0):
    *index = 1
    *(0x1F801803) = extra
    delay()

if (irq - 1 < 5) jump through the table at 0xBFC0DC70:
    1 -> 0xBFC0593C    2 -> 0xBFC05558    3 -> 0xBFC05194
    4 -> 0xBFC05A44    5 -> 0xBFC057B0
return 1
```

- **`I_MASK` is tested before `I_STAT`**, so a masked CD interrupt is not even recorded in
  `lastStatus`. `IRQ-4`'s default node tests neither.
- **`lastStatus` is written before the source test**, so it holds the whole of `I_STAT` at
  the last CD-or-DMA interrupt rather than the CD's bit.
- **Both cause fields come from one read.** `irq` and `extra` are two fields of the same
  byte, taken before either acknowledge, so the second acknowledge writes back a value read
  before the first one landed.
- **The verifier returns `1` on every path that got past the source test** — including an
  `irq` of `0` or `6`/`7`, which dispatch to nothing. The interrupt is claimed whether or
  not anything was done about it.
- Five causes, five state functions. `1`-`5` is the CD-ROM's own numbering, and what each
  one does is group 2's.

### 3a. The delay between an acknowledge and the next access is four stores to address `0`

```
for (i = 0; i < 4; ++i) *(volatile int*)0 = i;
```

Not a nop loop and not a read — four word stores to address `0x00000000`, leaving `3`
there. That address is the R3000's TLB-refill vector, which this machine has no TLB to
use, so the damage is invisible; the loop is plainly there to let the CD's flag register
settle after a write.

It is the only place in the reference so far that writes to a low-memory vector on purpose.
Reproducing the *store* is not something a portable implementation can do meaningfully —
the address is not an object — so the specification has to decide between the store and the
delay. They are not the same thing.

## 4. `A0(91h)` — the DMA's verifier

```
if ((I_MASK & 0x08) == 0) return 0
status = I_STAT
lastStatus = status
if ((status & 0x08) == 0) return 0

*DICR = (*DICR & 0x00FFFFFF) | 0x88000000        # acknowledge channel 3
remaining = --sectorCount                        # 0xA0009180
if (remaining == 0) DeliverEvent(0xF0000003, 0x0010)
someFlag = 0                                     # 0xA0009160
return 1
```

- **`0x88000000` is bit 31 and bit 27** — the master interrupt flag and channel 3's, which
  is how `DICR` is acknowledged. The low 24 bits are preserved, so the enables and the
  master enable survive.
- **The DMA counts sectors down**, and spec `0x0010` — the first of the five the file
  system opens (`43`) — is delivered when it reaches zero. So `0x0010` is "the transfer you
  asked for has finished", not "a sector arrived".
- **The counter is decremented before the test**, so a spurious DMA interrupt with the
  counter already at zero wraps it to `-1` and the event is then delivered `0xFFFFFFFF`
  interrupts later.

## 5. `A0(92h)`, `A0(93h)` — the handler halves, and why they may do nothing

```
handler1():                        # 0xBFC0506C
    if (autoAck[0] == 0) return    # 0xA000B938
    I_STAT = ~0x04
    ReturnFromException()

handler2():                        # 0xBFC050A4
    if (autoAck[1] == 0) return    # 0xA000B93C
    I_STAT = ~0x08
    ReturnFromException()
```

`I_STAT = ~bit` is `project-state` §3's acknowledge — a written `0` clears, a written `1`
preserves, so this clears exactly the one source.

**With the flag clear, the CD's interrupt is neither acknowledged nor consumed.** The
verifier has already claimed it by returning `1`, and the handler then returns normally, so
the exception carries on to whatever the chain does next with the source still asserted.
That is `DEFI`'s opt-in acknowledge (`IRQ-8`) built a second time, per node, for one device.

### 5a. `A0(9Eh)` is the switch

```
setAutoAck(which, value):          # 0xBFC050DC
    old = autoAck[which]
    autoAck[which] = value
    return old
```

Two words at `0xA000B938`. **No bounds check on `which`**, so anything other than `0` or `1`
reads and writes past the pair — the same shape as `psxSetIrqAutoAck`'s, which does check
(`DEFI-4`).

Both flags start at zero, which means a freshly enqueued CD driver **claims the interrupt
and never acknowledges it**. Something has to turn them on before the drive is used, and
what does is group 2's.

## 6. `0xBFC050FC` — enabling the drive's interrupts

Two instructions of substance:

```
*index = 1
*(0x1F801802) = 0x1F
```

Index `1`'s `0x1F801802` is the interrupt enable register, and `0x1F` is all five causes.
Called from group 2's initialisation; recorded here because it is a register access and
they all belong together.

## 7. What this leaves

Settled: the pointer table, both chain nodes and their chain, both verifiers end to end,
both handler halves, the auto-acknowledge pair and its setter, the acknowledge sequences,
the DMA's sector countdown and the meaning of spec `0x0010`, and the five-way dispatch.

Not settled, and all of it group 2's:

- The five state functions at `0xBFC05194`, `0xBFC05558`, `0xBFC057B0`, `0xBFC0593C` and
  `0xBFC05A44`, and the other four event specs.
- What sets the DMA's sector count, and what `0xA0009160` is.
- Who turns the auto-acknowledge flags on.
- `A0(94h)` and `A0(95h)`, which sit inside this region but are reached from the command
  side.
