# Analysis: The Card Request Queue and Lifecycle

Group 1 of the four `docs/analysis/32-memory-card-survey.md` names. The public API a
program calls to move a memory card sector, the lifecycle that turns the subsystem on, and
the per-channel state both share.

Everything here is bookkeeping. Nothing in this group touches the controller port: a
request call validates its arguments, records them, and sets a pending bit. The transport
that acts on that bit is group 2.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5da8 0x5e30   # B0(4Ah) InitCard
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4a94 0x4ac8   # the chain node's fields
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4c70 0x4d3c   # B0(4Bh), B0(4Ch)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4d3c 0x4d6c   # B0(50h), and 0x4D4C
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5e30 0x6070   # B0(58h), 4Fh, 4Eh, 4Dh, 5Ch
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6070 0x609c   # B0(5Dh)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x43d0 0x43e8   # B0(5Bh)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x63bc 0x63f8   # the exception patch
```

## Identification

| Slot | Address | Function |
| --- | --- | --- |
| `B0(4Ah)` | `0x5DA8` | `InitCard(pad)` |
| `B0(4Bh)` | `0x4C70` | `StartCard()` |
| `B0(4Ch)` | `0x4CF4` | `StopCard()` |
| `B0(4Dh)` | `0x5FB8` | `_card_info(port)` |
| `B0(4Eh)` | `0x5F04` | `_card_write(port, sector, buffer)` |
| `B0(4Fh)` | `0x5E50` | `_card_read(port, sector, buffer)` |
| `B0(50h)` | `0x4D3C` | `_new_card()` |
| `B0(58h)` | `0x5E30` | the current channel's port |
| `B0(5Bh)` | `0x43D0` | `ChangeClearPad(value)` |
| `B0(5Ch)` | `0x605C` | a channel's state byte |
| `B0(5Dh)` | `0x6070` | `_card_wait(chan)` |

## The per-channel state

Four arrays and a state byte, all indexed by channel, plus four scalars.

| Address | Width | Contents |
| --- | --- | --- |
| `0x7500[chan]` | word | the `port` the request named |
| `0x7508[chan]` | word written, **halfword read** | the sector |
| `0x7550[chan]` | word | the caller's buffer |
| `0x7528[chan]` | word | the state machine this request runs |
| `0x7568[chan]` | **byte** | the channel state |
| `0x7514` | word | the running machine's step |
| `0x7264` | byte | the channel being serviced |
| `0x751c` | word | the channel `B0(58h)` answers about |
| `0x74A4` | word | cleared by every request; read by nothing in this group |

`port >> 4` selects the channel and `port & 0xF` the card within it. The shift is
arithmetic and the compiler emits the round-toward-zero correction, so a **negative port
is not rejected** — `port = -1` gives channel `0`, which is a real channel.

### The state byte

| Value | Meaning |
| --- | --- |
| `0x01` | the channel exists |
| `0x02` | a read is pending |
| `0x04` | a write is pending |
| `0x08` | an info request is pending |

**Assigned, not or-ed.** Each request stores its bit as the whole byte, so queuing a read
clears `0x01`. Two consequences, both observable from this group alone:

- A second request on a channel with one already pending is **rejected**, because the
  `0x01` test fails. There is no queue depth: one request per channel, and the transport
  putting `0x01` back is what re-opens it.
- `B0(5Dh)` spins on exactly that bit, so it is the "wait until this channel is free
  again" call. It reads the byte in a tight loop with nothing else in it — no event, no
  yield — so it only terminates because an interrupt handler writes the byte.

## The three request calls

One function with four constants substituted:

```
_card_read(port, sector, buffer):        # _card_write, _card_info
    chan = port / 16
    if ((state[chan] & 0x01) == 0) return 0
    if (sector < 0 || sector > 0x400) return 0        # _card_info omits this
    step = 0
    0x74A4 = 0
    port_of[chan]    = port
    buffer_of[chan]  = buffer                          # _card_info stores 0
    machine_of[chan] = 0x5688                          # write 0x51F4, info 0x5B64
    sector_of[chan]  = sector                          # _card_info stores 0
    state[chan]      = 0x02                            # write 0x04, info 0x08
    return 1
```

- **`1` means accepted, not done.** Every one of these returns before anything has been
  transferred.
- **The sector bound is `0x400` inclusive.** A card is `0x400` sectors of `0x80` bytes, so
  the last valid sector is `0x3FF` and this accepts one past it. What the transport does
  with it is group 2's question; the check as written is the reference's.
- **The order of the stores is not the argument order.** Buffer, then machine, then
  sector, then the state byte last. Only the last one matters — it is what makes the
  request visible to an interrupt that could arrive between any two of these.

## `B0(58h)` and `B0(5Ch)`

```
B0(58h)():      return port_of[*(0x751c)]
B0(5Ch)(chan):  return state[chan]
```

`B0(58h)` takes no argument and reports on whichever channel `0x751c` names. Nothing in
this group writes `0x751c`, so what it answers about is decided elsewhere — group 2.

`B0(5Ch)` is the non-blocking form of `B0(5Dh)`: same byte, no spin.

## `B0(4Ah)` `InitCard(pad)`

```
fill the exception chain node:  handler = 0x49BC, verifier = 0x4A4C, next = 0, +0x0C = 0
*(byte)0x755A = 0
*(byte)0x7264 = 0                     # no channel is being serviced
state[0] = 1
state[1] = 1                          # both channels exist, unconditionally
0x7544 = 0x4D6C                       # two callbacks, for group 2
0x7548 = 0x4F90
0x7540 = 0
0x754C = 0
patch the exception entry             # below
0x756C = 1                            # by way of the swap at 0x4D4C
0x74B8 = pad
```

- **Both channels are marked present without asking the hardware.** `0x01` is not "a card
  is inserted" — it is "this channel is usable", and it is set before anything has been
  talked to.
- **The argument is stored and not otherwise used here.** `0x74B8` is read by nothing in
  this group. Conventionally this is the "also drive the controllers" flag.

### It patches the exception entry

`0x63BC` copies four instructions — `lui $2, 0; addiu $2, $2, 0x641C; jalr $2; nop` — over
the code at `0x0CF0`, which is inside the exception entry's register-save sequence, and
then calls `A0(44h)` `flushCache` so the instruction cache picks the change up.

So the reference's card driver **rewrites the exception path at run time** rather than
registering a chain node for this part. `flushCache`'s presence is the confirmation: the
only reason to invalidate the instruction cache here is that instructions changed.

This is the first self-modifying code found anywhere in this project, and it cannot be
reproduced literally: our exception entry is our own code at our own offsets, and the
routine being patched in is group 2's. What it is for — an early hook, before the chain
walk, presumably to service the controller port with minimum latency — is an **inference**.

## `B0(4Bh)` `StartCard` and `B0(4Ch)` `StopCard`

```
StartCard():
    0x43E8()                      # the controller port's own start -- read below
    EnterCriticalSection()
    SysDeqIntRP(2, node)          # first, so calling it twice is idempotent
    SysEnqIntRP(2, node)
    I_MASK |= 0x01                # VBLANK
    ChangeClearPad(1)             # B0(5Bh)
    ChangeClearRCnt(3, 0)         # VBLANK: the timer node must NOT acknowledge it
    0x74BC = 1
    ExitCriticalSection()
    return 1

StopCard():
    EnterCriticalSection()
    ChangeClearRCnt(3, 1)         # give the acknowledge back
    SysDeqIntRP(2, node)
    0x74BC = 0
    ExitCriticalSection()
    return 1
```

- **It is a VBLANK client, not an SIO one.** `I_MASK |= 0x01` is bit 0, and
  `ChangeClearRCnt(3, 0)` is `RCNT-1`'s "do not acknowledge this source" for the same
  VBLANK. Together they hand the acknowledge to the card's own chain node. A driver for a
  serial port taking over the frame interrupt is surprising enough to be worth stating
  twice; the reason is not established, and a retry timer is the obvious guess.
- **`StopCard` is not `StartCard`'s mirror.** It does not re-mask VBLANK, does not undo
  `ChangeClearPad`, and does not call the controller port's stop. A stopped card driver
  leaves VBLANK unmasked and unacknowledged by the timer node — which, on a machine with
  nothing else claiming it, is `DEFI-7`'s default node reporting it forever.
- **Both return `1` unconditionally.**

## `B0(50h)` `_new_card` and `B0(5Bh)` `ChangeClearPad`

```
_new_card():           0x74C0 = 1
ChangeClearPad(value): old = 0x8914; 0x8914 = value; return old
```

Two and three instructions. `0x74C0` is read by nothing in this group; `0x8914` is the
pad driver's, which is out of scope entirely — `ChangeClearPad` is here only because
`StartCard` calls it.

> **Corrected by `docs/analysis/54-pad-second-driver.md` §4.** `0x74C0`'s readers are group
> 2's protocol machines, and the port reset below clears it — so the two notes this
> document makes about `0x74C0` are about the same word and the second one is wrong.

## `0x43E8` — the controller port's own start

```sh
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 --range 0x43e8 0x4490
```

```
port = [0x7258]                  # 0x1F801040
SIO_CTRL = 0x40                  # reset
SIO_BAUD = 0x88
SIO_MODE = 0x0D
SIO_CTRL = 0
delay(10)
SIO_CTRL = 0x0002                # select pulse, connector 0
delay(10)
SIO_CTRL = 0x2002                # and connector 1
delay(10)
SIO_CTRL = 0
[0x74C0] = 0
```

- **This is the only place the port's baud rate and mode are set before a transfer.** The
  watchdog at `SCHED-4d` writes the same first four registers, but it only runs after a
  transfer has already failed. So a driver that skips this one clocks nothing out on its
  first request and can never get past step 1 of any machine.
- `delay(10)` is the countdown at `0x445C`, a stack-resident loop of ten. Tens of cycles,
  not microseconds.
- `[0x74C0]` is written by a dozen functions in the pad driver's range and is not this
  group's. Recorded, not read.
  > **Wrong, and `docs/spec/29`'s `CARD-7d` followed it.** `54` §4: those dozen functions
  > are the card's own protocol machines, laid out after the pad's state block, and
  > `0x74C0` is `_new_card`'s flag from four paragraphs above. Adjacency is not ownership.
  > The port reset clears the new-card flag and ours does not.

`32`'s open question -- "what `0x43E8` and `0x74BC` are, both touched by `StartCard`" --
is half closed by this. `0x74BC` is still open.

## What this leaves

Settled: every function in the group, the state block, the state byte's meaning, the
one-request-per-channel rule, and the lifecycle's interaction with the interrupt system.

Not settled:

- The two callbacks, the exception patch, and everything they lead to — group 2.
- `0x74A4`, `0x74B8`, `0x74BC`, `0x74C0`, `0x755A`, `0x7540`, `0x754C`, `0x756C`. All are
  written here and read by nothing in this group. Group 2 is where their readers are.
- Why the card driver wants VBLANK.
- Whether the `0x400` bound is an off-by-one.
