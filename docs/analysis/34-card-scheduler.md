# Analysis: The Card Scheduler and Watchdog

Group 2a of `docs/analysis/32-memory-card-survey.md`, split out of what that document
called "the transport" once the shape became clear: the VBLANK chain node the card driver
registers, what it does every frame, and what it does when a transfer does not finish.

This is the piece `CARD-7c` names. `StartCard` unmasks VBLANK and takes its acknowledge
away from the timer node, and the node below is what makes that safe.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4a4c 0x4a94   # the verifier
tools/romdis.py assets/SCPH-7000.bin $K --range 0x49bc 0x4a4c   # the handler
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5000 0x51f4   # the frame tick
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6b50 0x6b60   # the A0 thunk it calls
```

## The node claims VBLANK

```
verifier():
    if ((I_MASK & 0x01) == 0) return 0
    if ((I_STAT & 0x01) == 0) return 0
    return 1
```

Bit `0` is VBLANK, and this is `IRQ-5`'s shape exactly — the same test the timer nodes'
verifiers make, for a different source. `CARD-7a` is now established rather than inferred:
the card driver wants a frame tick.

```
handler(_):
    if (the pad flag InitCard stored != 0):
        scanPad(0); scanPad(1)                  # 0x4498, group 3
        if (0x74C4 != 0) 0x61C4()
    if (ChangeClearPad's flag != 0):
        I_STAT = ~0x01                          # acknowledge VBLANK
    if (running != 0):
        tick()                                  # 0x5000
    return
```

Three things.

- **`ChangeClearPad` is not about the pad.** `B0(5Bh)`'s variable is what gates the VBLANK
  acknowledge here, and `StartCard` sets it to `1`. `docs/analysis/33` recorded it as a
  pad function whose reader was out of scope; its reader is this line. Setting it to `0`
  leaves VBLANK asserted and the machine takes the interrupt again immediately.
- **The handler returns normally.** It does not call `ReturnFromException`, so the chain
  walk continues to every node behind it (`IRQ-6b` is the opposite convention, and the
  timer nodes use that one). The card driver services the frame and then gets out of the
  way.
- **The acknowledge is the whole reason for `ChangeClearRCnt(3, 0)`.** With the timer node
  told not to acknowledge and this node doing it instead, the ordering is: card first,
  everyone else after, exactly once.

## The frame tick

```
tick():
    UnDeliverEvent(0xF0000011, 0x0004)
    UnDeliverEvent(0xF0000011, 0x8000)
    UnDeliverEvent(0xF0000011, 0x0100)
    UnDeliverEvent(0xF0000011, 0x0200)
    UnDeliverEvent(0xF0000011, 0x2000)

    if (in_flight != 0):        -> the watchdog, below
    else:                       -> the scheduler, below
```

### The event class

`0xF0000011` with five specs, cleared at the top of every frame before anything else
happens:

| Spec | Delivered by |
| --- | --- |
| `0x0004` | not seen here |
| `0x0100` | the watchdog, below |
| `0x0200` | not seen here |
| `0x2000` | not seen here |
| `0x8000` | not seen here |

The four that are not delivered here are the state machines' — group 2b. What is
established now is the class, the five specs, and that **every one of them is undelivered
at the start of each frame**. `DLV-2`'s "deliveries do not queue" is why: a descriptor
already marked delivered would swallow the next delivery, so the driver clears all five
rather than relying on the reader having consumed them.

A reader therefore has one frame to notice an event before it is wiped.

### The scheduler

```
serviced = 1 - serviced                        # alternate every frame
if (state[serviced] & 0x01) return             # idle: nothing to do
prepare the transfer context                   # 0x6390, group 2b
SysDeqIntRP(1, sio_node)
SysEnqIntRP(1, sio_node)
step = 0
0x7520 = 0
startTransfer()                                # 0x4D6C, group 2b
```

- **One channel per frame, alternating**, whether or not it has anything to do. So a
  request on the channel that was just serviced waits a whole frame before it starts.
- **The idle test is `state & 0x01`** — `CARD-3a`'s present bit. Present means "no request
  pending", which is the same encoding group 1 read from the other side.
- **A second chain node**, at priority 1, registered per transfer and unregistered when it
  ends. That is the SIO interrupt node, and both it and everything it does are group 2b.

### The watchdog

Reached when the previous frame's transfer has not finished.

```
in_flight = 0
step = 0
I_STAT = ~0x80                                 # acknowledge IRQ 7
I_MASK &= ~0x80                                # and mask it
SIO_CTRL = 0
state[serviced] = 0x11                         # present | 0x10
the new-card flag = 0
the channel B0(58h) reports = serviced
A0(A9h)()
DeliverEvent(0xF0000011, 0x0100)
SysDeqIntRP(1, sio_node)
SIO_CTRL = 0x40                                # reset
SIO_BAUD = 0x88
SIO_MODE = 0x0D
SIO_CTRL = 0
```

- **The transport is IRQ 7**, the controller/memory-card line — not IRQ 8, which is the
  serial port. `C0(0Ch)`'s default node already reports this source
  (`docs/spec/19`), and this is the first driver to claim it.
- **`0x10` is a new state-byte value**: an error. The channel goes back to `0x01 | 0x10`,
  so it is usable again *and* flagged. `CARD-3a` listed four values and this is a fifth,
  which only the timeout produces.
- **One frame is the entire timeout.** There is no counter and no retry here: a transfer
  that has not completed by the next VBLANK is abandoned.
- **The port is reinitialised, not just stopped.** `0x40` is a reset, then a baud divisor
  of `0x88` and mode `0x0D`, then the control register is cleared. The same three values
  a fresh `StartCard` would want.
- **`A0(A9h)`** is called with no arguments before the event. Conventionally one of the
  four `bu_callback_*` slots a program can install. Not read.

## What this leaves

Settled: the VBLANK node end to end, what `ChangeClearPad`'s variable actually gates, the
event class and its five specs, the one-channel-per-frame scheduler, the one-frame
timeout, and the error state.

Not settled — all group 2b or later:

- `0x4D6C`, the transfer start, and `0x6390`, the context it prepares.
- The SIO node at `0x7540` and its handler.
- Four of the five event specs.
- `0x7520`, cleared here and read there.
- `A0(A9h)`, `0x4498` and `0x61C4`, all of which are the controller driver's.
