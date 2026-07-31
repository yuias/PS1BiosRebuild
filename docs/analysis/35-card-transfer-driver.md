# Analysis: The Card Transfer Driver

Group 2b of `docs/analysis/32-memory-card-survey.md`, split again once the shape became
clear. `docs/analysis/34` covered the VBLANK node that decides *when* a transfer starts;
this is the second chain node, on the controller port's interrupt, that steps one along.

The three state machines it steps are group 2c. What is here is everything around them:
how a step is dispatched, what its three possible answers mean, and what happens on each.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4f90 0x5000   # the verifier
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4d6c 0x4f90   # the handler
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6390 0x63bc   # the context
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6b20 0x6b60   # the three A0 thunks
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5768 0x5870   # read steps 2-4, for the shape
```

## The node

`InitCard` fills it and the scheduler registers it on **priority 1**, one priority ahead
of the VBLANK node's chain 2, for the duration of a transfer.

| Address | Field | Value |
| --- | --- | --- |
| `0x7540` | `next` | cleared by `InitCard` |
| `0x7544` | `handler` | `0x4D6C` |
| `0x7548` | `verifier` | `0x4F90` |

`docs/analysis/32` called these "the two callbacks `InitCard` installs". They are one
node's two halves.

### The verifier

```
if ((I_MASK & 0x80) == 0) return 0
if ((I_STAT & 0x80) == 0) return 0
if (*(0x75C0) & 1) return 0
return 1
```

Bit `7` is the controller/memory-card line. The third test is the interesting one:
`0x75C0` is cleared before every transfer, and when its low bit is set **this node
declines an interrupt that is genuinely its own**.

That is the other half of the exception-entry patch `CARD-6b` recorded. The patched-in
routine at `0x641C` is a faster path to the same interrupt, and `0x75C0` is how it tells
the chain node it has already dealt with one. Neither the routine nor the rest of the
context is read here.

### The context

`0x6390(buffer, &state[chan], &0x7560[chan])`, called by the scheduler just before it
registers the node:

```
0x72F0 = 0
0x75C0 = 0                # the decline flag above
0x75C4 = buffer
0x75C8 = &state[chan]
0x75CC = &0x7560[chan]
```

All four are the patched-in routine's, not the chain node's — the handler below reads
none of them. So the fast path and the chain path share the request and are told about it
here.

## The handler is a step driver

```
handler():
    sel = (serviced != 0) ? 0x2000 : 0
    SIO_CTRL |= sel | 0x12                     # read-modify-write
    machine = machine_of[serviced]
    step = step + 1
    0x74A0 = sel                               # for the machine to use
    result = machine()

    if (result == 0)  -> more steps
    if (result == 1)  -> done
    otherwise         -> failed
```

- **The step is incremented before the machine runs**, and the machine dispatches on
  `step - 1`. So a machine's first call is step 1 and its jump table is zero-based.
- **`SIO_CTRL` is read-modify-written, not assigned.** `0x12` is the transfer-enable and
  select bits; `0x2000` picks the second connector. Whatever else was in the register
  stays.
- **`0x74A0` holds the connector bit** for the duration of the step, so a machine does not
  have to work out which channel it is on.

### `result == 0`: more steps

```
I_STAT = ~0x80             # acknowledge
I_MASK |= 0x80             # and stay unmasked
return 0
```

Two lines, and the whole of "keep going": the port will interrupt again when the next byte
has moved.

### `result == 1`: done

```
0x74A4 = 0
SIO_CTRL = 0
in flight = 0
step = 0
SysDeqIntRP(1, node)
I_STAT = ~0x80
I_MASK &= ~0x80
if (0x7520 == 0):
    the new-card flag = 0
    state[serviced] = 0x01
    0x751c = serviced
    A0(A7h)()
    DeliverEvent(0xF0000011, 0x0004)
return 0
```

### `result == -1`: failed

```
SIO_CTRL = 0
in flight = 0
if (0x7520 == 0):
    the new-card flag = 0
    state[serviced] = 0x21
    0x751c = serviced
    A0(A8h)()
    DeliverEvent(0xF0000011, 0x8000)
step = 0
0x7520 = 0
SysDeqIntRP(1, node)
I_STAT = ~0x80
I_MASK &= ~0x80
return 0
```

Note the ordering difference: the failure path reports **before** it unregisters the node
and masks the interrupt, and the success path reports **after**. Both end the same way.

### `0x7520` suppresses the report

Cleared by the scheduler when it starts a transfer, and set by a machine that has already
delivered an event of its own — the read machine's step 3 does exactly that when it
notices a card it has not seen before, delivering spec `0x2000` and returning `-1`.

So `-1` does not always mean "failed": it means "stop", and `0x7520` says whether the
machine has already explained why.

## The event and state map, now complete

| Spec | Delivered by | State byte left behind |
| --- | --- | --- |
| `0x0004` | the handler, on success | `0x01` |
| `0x0100` | the watchdog (`SCHED-4`) | `0x11` |
| `0x0200` | not seen yet — group 2c |  |
| `0x2000` | a machine, on a card it has not seen | `0x01` |
| `0x8000` | the handler, on failure | `0x21` |

So the state byte's upper bits are a cause of death: `0x10` timed out, `0x20` the transfer
itself failed. `docs/analysis/33` saw four values and `docs/analysis/34` a fifth; this is
the sixth and the last the driver produces.

And the three `A0` slots are the user callbacks, one per outcome:

| Slot | Called on |
| --- | --- |
| `A0(A7h)` | success |
| `A0(A8h)` | failure |
| `A0(A9h)` | timeout |

All three are called with no arguments, immediately before the matching event, and all
three are unread.

## The machines, and why they are not here

Three of them, dispatched through a jump table each: read at `0x5688` with 13 steps
(`0x6C98`), write at `0x51F4`, info at `0x5B64`. About `0xE00` bytes together.

The shape, from the read machine's first four steps, is one byte per interrupt:

```
step 2:  write 0x52 to DATA; CTRL |= 0x10; acknowledge
step 3:  read DATA; write 0; CTRL |= 0x10; acknowledge
         if the byte has 0x08 set -> a card not seen before: report and stop
step 4:  read DATA; write 0; CTRL |= 0x10; acknowledge
         if the byte is not 0x5A -> stop
```

`0x52` is `'R'`, and `0x5A`/`0x5D` are the card's acknowledgement bytes. It is the
documented memory card protocol, one step per byte, and specifying it properly means
settling all thirteen steps of the read, the write's, the info's, and what each one does
on a byte that is not what it expected.

Left to group 2c on purpose. This document's contents do not depend on any of it: the
driver treats a machine as three possible answers and nothing else.

## What this leaves

Settled: the node, both halves, the step dispatch, all three outcomes, the suppression
flag, the event and state map, and the three callback slots.

Not settled:

- The three machines, and spec `0x0200`.
- `0x641C`, the patched-in fast path, and the context at `0x75C4`-`0x75CC`.
- `0x74A4` and `0x72F0`, both cleared and not read.
- `A0(A7h)`, `A0(A8h)`, `A0(A9h)`.
