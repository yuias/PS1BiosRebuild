# Specification: The Card Request Queue and Lifecycle

Derived from `docs/analysis/33-card-request-queue.md`, which is group 1 of the four
`docs/analysis/32-memory-card-survey.md` names.

The API a program calls to move a memory card sector, and the lifecycle that arms the
subsystem. Nothing here touches the controller port: a request validates, records and
sets a pending bit, and the transport that acts on it is group 2.

The same position `docs/spec/26-console-ring.md` was in before the serial console existed
— inert on its own, and the thing the layer above cannot be written without.

## CARD-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `B0(4Ah)` | `InitCard` | `void (int32_t pad)` |
| `B0(4Bh)` | `StartCard` | `int32_t ()` |
| `B0(4Ch)` | `StopCard` | `int32_t ()` |
| `B0(4Dh)` | `_card_info` | `int32_t (int32_t port)` |
| `B0(4Eh)` | `_card_write` | `int32_t (int32_t port, int32_t sector, const void* buffer)` |
| `B0(4Fh)` | `_card_read` | `int32_t (int32_t port, int32_t sector, void* buffer)` |
| `B0(50h)` | `_new_card` | `void ()` |
| `B0(58h)` | the current port | `int32_t ()` |
| `B0(5Bh)` | `ChangeClearPad` | `int32_t (int32_t value)` |
| `B0(5Ch)` | a channel's state | `int32_t (int32_t chan)` |
| `B0(5Dh)` | `_card_wait` | `int32_t (int32_t chan)` |

`B0(5Bh)` is a pad function, not a card one. It is here because `StartCard` calls it and
it is three instructions; what reads its variable is the controller driver, which is out
of scope entirely.

## CARD-2: Two channels

`InitCard` marks channels `0` and `1` usable, unconditionally and without asking the
hardware. `0x01` is "this channel exists", not "a card is inserted".

### CARD-2a: `port >> 4` is the channel and `port & 0xF` is the card

The shift is arithmetic, so a **negative port is not rejected**: `-1` gives channel `0`.
Reproduced — the reference has no lower-bound check and inventing one would change which
calls succeed.

### CARD-2b: The channel index is bounded — deviation

`port >> 4` can name a channel that does not exist, and the reference indexes its state
array with it unchecked: `port = 0x20` reads whatever kernel data follows the second
channel's byte and treats it as a state byte.

Bounded here, and the request refused. `HEAP-0`: reading past an array is undefined
behaviour rather than an observable result, and refusing is what the reference does
whenever that byte happens not to have `0x01` set. `FILE-4d` is the same call — the
reference overruns a stack frame there and ours does not.

## CARD-3: The per-channel state

| Field | Contents |
| --- | --- |
| `port` | the `port` the request named |
| `sector` | the sector |
| `buffer` | the caller's buffer |
| `machine` | which transport the request wants |
| `state` | a byte, `CARD-3a` |

Plus three scalars: the running step, the channel being serviced, and the channel
`B0(58h)` answers about.

### CARD-3a: The state byte

| Value | Meaning |
| --- | --- |
| `0x01` | the channel exists |
| `0x02` | a read is pending |
| `0x04` | a write is pending |
| `0x08` | an info request is pending |

**Assigned, not or-ed.** A request stores its bit as the whole byte, which clears `0x01`.

### CARD-3b: One request per channel, and no queue

Because `0x01` is cleared, a second request on a busy channel fails the very first test
and returns `0`. There is no depth and no waiting list: the caller either gets `1` or is
told to try again. What puts `0x01` back is group 2.

### CARD-3c: `machine` holds which transport, not its address — deviation

The reference stores the address of the state machine to run. Ours stores which one, as an
enumerator, because the three machines are group 2 and an address of nothing is worse than
a name.

Unobservable: the field is driver-private, written here and read only by the transport,
and no reference function outside the subsystem reads it. Same reasoning as `SIO-2b`. If
group 2 finds a reader that wants an address, this is the requirement that changes.

### CARD-3d: The state byte is written last

Buffer, machine, sector, then the state byte. Only the last store makes the request
visible to an interrupt, so the order is load-bearing rather than incidental, and is
reproduced.

## CARD-4: The three requests

```
_card_read(port, sector, buffer):          # _card_write, _card_info
    chan = port / 16
    if ((state[chan] & 0x01) == 0) return 0
    if (sector < 0 || sector > 0x400) return 0        # _card_info omits this test
    step = 0
    clear the request scalar
    port_of[chan]    = port
    buffer_of[chan]  = buffer                          # _card_info stores null
    machine_of[chan] = read                            # write / info
    sector_of[chan]  = sector                          # _card_info stores 0
    state[chan]      = 0x02                            # 0x04 / 0x08
    return 1
```

### CARD-4a: `1` means accepted, not done

Every one of these returns before anything has been transferred. A caller that treats the
result as "the sector is in my buffer" is wrong, and nothing here tells it so.

### CARD-4b: The sector bound is `0x400`, inclusive

A card is `0x400` sectors of `0x80` bytes, so the last valid sector is `0x3FF` and this
accepts one past it. Reproduced. Whether the transport rejects it later is group 2's
question, and until that is read this is recorded as the reference's check rather than as
a defect.

### CARD-4c: `_card_info` has no sector and no range check

It stores zero for both the sector and the buffer, so a caller cannot ask it about a
particular sector even by accident.

## CARD-5: `B0(58h)`, `B0(5Ch)` and `B0(5Dh)`

```
B0(58h)():      return port_of[the channel 0x751c names]
B0(5Ch)(chan):  return state[chan]
B0(5Dh)(chan):  while ((state[chan] & 0x01) == 0) {}
                return state[chan]
```

### CARD-5a: `B0(58h)` reports on a channel this group never selects

Nothing in this group writes the index it reads. Until group 2 does, it always answers
about channel `0`. Reproduced rather than parameterised: the reference takes no argument.

### CARD-5b: `_card_wait` is a bare spin

No event, no yield, no timeout. It terminates only because an interrupt handler writes the
byte, which means calling it with interrupts disabled hangs the machine — and nothing
checks.

`WAIT-3a`'s convention applies: the load must stay inside the loop, and `checkimage`
decodes the built image to prove it, exactly as it does for `WaitEvent`.

## CARD-6: `InitCard(pad)`

```
fill the exception chain node
clear the serviced-channel byte
state[0] = 1
state[1] = 1
install the two transport callbacks        # CARD-6a
clear the transport's scalars
patch the exception entry                  # CARD-6b
0x756C = 1
store pad
```

### CARD-6a: The callbacks and the node's handlers are deferred

The chain node's handler and verifier, and the two callbacks, are all group 2's code. This
group allocates the node and leaves them unset.

**Half superseded by `SCHED-1`**, which supplies the handler and the verifier — and with
them the VBLANK acknowledge that `CARD-7c` was waiting for. The two callbacks
`InitCard` installs are still group 2b's.

### CARD-6b: The exception-entry patch is not reproduced

The reference copies four instructions over its own exception entry and calls
`flushCache` so the instruction cache picks them up — self-modifying code, and the only
instance found anywhere in this project.

Not reproduced, and not deferred either: our exception entry is our own code at our own
offsets, so there is nothing to patch that would mean the same thing. Group 2 gets the
requirement, and it will be a structural hook rather than a rewrite.

Recorded here because `flushCache`'s presence is what proves the reference is rewriting
instructions rather than storing data, and because a reader of `InitCard` who does not
know that will not understand why the call is there.

## CARD-7: `StartCard` and `StopCard`

```
StartCard():
    start the controller port                 # group 2
    EnterCriticalSection()
    SysDeqIntRP(2, node)                      # first, so a second call is idempotent
    SysEnqIntRP(2, node)
    I_MASK |= 0x01                            # VBLANK
    ChangeClearPad(1)
    ChangeClearRCnt(3, 0)                     # VBLANK: the timer node must not acknowledge
    running = 1
    ExitCriticalSection()
    return 1

StopCard():
    EnterCriticalSection()
    ChangeClearRCnt(3, 1)
    SysDeqIntRP(2, node)
    running = 0
    ExitCriticalSection()
    return 1
```

### CARD-7a: The card driver is a VBLANK client

`I_MASK` bit `0` is VBLANK, and `ChangeClearRCnt(3, 0)` is `RCNT-1`'s "do not acknowledge
this source". Together they move the VBLANK acknowledge from the timer node to the card's
own chain node.

Stated twice because it is genuinely surprising for a driver of a serial peripheral, and
because it is the first use anywhere in this project of `ChangeClearRCnt`'s zero case. Why
is not established; a retry timer is the obvious guess and stays one.

### CARD-7b: `StopCard` is not `StartCard`'s mirror

It does not re-mask VBLANK, does not undo `ChangeClearPad`, and does not stop the
controller port. Preserved. `StartRCnt`/`StopRCnt` are asymmetric in the same way
(`RCNT-7`), so this is the reference's habit rather than an accident here.

### CARD-7c: Nothing may call `StartCard` yet — hazard, since answered

`StartCard` unmasks VBLANK **and** takes the acknowledge away from the timer node. Until
group 2's node acknowledged it, the first frame interrupt was never cleared and the
machine took it again immediately, forever.

**Answered by `SCHED-1`**: the node's handler acknowledges VBLANK, gated on the flag
`StartCard` itself sets (`SCHED-1c`). `StartCard` is safe to call.

Still nothing calls it, for a different and smaller reason: a started card has no
transport, so it would alternate channels every frame and do nothing (`SCHED-3b`). The
self-test step to write is the one that watches a request complete, and that belongs to
the group that can make it complete (`SCHED-5a`).

### CARD-7d: Starting the controller port

The first line of `StartCard`'s pseudocode above, and the one this project left as
"group 2" and then never came back to. It is `0xBFC13F00` in the reference, called before
the critical section:

```
SIO_CTRL = 0x40                 # reset
SIO_BAUD = 0x88
SIO_MODE = 0x0D
SIO_CTRL = 0
settle()
SIO_CTRL = 0x0002               # a select pulse on connector 0
settle()
SIO_CTRL = 0x2002               # and on connector 1
settle()
SIO_CTRL = 0
```

**Nothing else configures the port.** `SCHED-4d`'s watchdog writes the same first four
registers, but only after a transfer has already failed, so without this the very first
transfer runs with a baud rate of zero and never clocks a byte out. That was `DIR-14`: the
step passed because the watchdog ended the wait, and the driver was doing exactly nothing.

`settle()` is the reference's countdown of ten -- a few dozen cycles -- between control
writes. Portable here, unlike `CDI-4a`'s, because it is a loop and not a store.

The reference also clears a word at kernel `0x74C0` on the way out. It belongs to the pad
driver, which this project does not have, so it is recorded and not reproduced.

## CARD-8: `_new_card` and `ChangeClearPad`

```
_new_card():           the new-card flag = 1
ChangeClearPad(value): swap value into the pad's clear flag and return the old one
```

Both set a variable this group has no reader for. `_new_card`'s is group 2's;
`ChangeClearPad`'s belongs to the controller driver and is out of scope, so ours is a
variable with an accessor and nothing else.

## CARD-9: Target-only in two places

The logic — validation, the state block, the state byte — is portable and `tests/` builds
it. Two things are not:

- **`I_MASK`**, which `RCNT-10` already splits out for the same reason.
- **The chain registration and the critical sections**, which are `C0(02h)`, `C0(03h)` and
  a `syscall`. All three exist already; the shim is where the calls to them live so that
  `tests/` can count them instead.

`checkimage` pins the eleven slots and decodes `CARD-5b`'s spin, per `WAIT-3a`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CARD-1 | Eleven `B0` slots, one of them a pad function `StartCard` needs. |
| CARD-2 | Two channels, marked usable without asking the hardware. |
| CARD-2a | `port >> 4` is arithmetic; a negative port is not rejected. |
| CARD-2b | The channel index is bounded, where the reference's is not. Deviation. |
| CARD-3 | The per-channel state block. |
| CARD-3a | The state byte's four values. |
| CARD-3b | One request per channel; a busy channel refuses. |
| CARD-3c | `machine` holds which transport, not its address. Deviation. |
| CARD-3d | The state byte is stored last, deliberately. |
| CARD-4 | The three requests are one function with four constants. |
| CARD-4a | `1` means accepted, not done. |
| CARD-4b | The sector bound is `0x400` inclusive. |
| CARD-4c | `_card_info` has no sector and no range check. |
| CARD-5 | The three state readers. |
| CARD-5a | `B0(58h)` answers about a channel this group never selects. |
| CARD-5b | `_card_wait` is a bare spin, and `checkimage` proves the load stays in it. |
| CARD-6 | `InitCard` sets up the state block. |
| CARD-6a | The callbacks and the node's handlers are group 2's. |
| CARD-6b | The exception-entry patch is not reproduced. |
| CARD-7 | `StartCard` and `StopCard`. |
| CARD-7a | The card driver takes over the VBLANK acknowledge. |
| CARD-7b | `StopCard` is not the mirror. |
| CARD-7c | Nothing calls `StartCard` until group 2 acknowledges VBLANK. |
| CARD-7d | `StartCard` starts the controller port first: reset, baud, mode and a select pulse per connector. Nothing else configures it. |
| CARD-8 | `_new_card` and `ChangeClearPad` set variables with no reader here. |
| CARD-9 | `I_MASK` and the chain registration are the only target-only parts. |
