# Specification: The Card Transfer Driver

Derived from `docs/analysis/35-card-transfer-driver.md`. Group 2b of the memory card.

`docs/spec/30` decides when a transfer starts. This is the node that steps one along, and
what it does with each of the three answers a step can give. The three state machines
themselves are group 2c.

## XFER-1: The SIO node

A second chain node, on **priority 1** — ahead of `SCHED-1`'s chain 2 — registered by the
scheduler for the duration of one transfer and unregistered when it ends.

`InitCard` fills its handler and verifier, which is the other half of `CARD-6a`.

### XFER-1a: The verifier claims the controller port's interrupt

```
if ((I_MASK & 0x80) == 0) return 0
if ((I_STAT & 0x80) == 0) return 0
if (the fast path has already handled one) return 0
return 1
```

Bit `7`, the controller/memory-card line, as `SCHED-4` established.

### XFER-1b: The third test is the exception patch's other half

`CARD-6b` recorded that the reference patches a routine into its own exception entry. This
is how that routine talks to the chain node: a flag, cleared before every transfer, that
means "already dealt with".

Ours has no fast path — `CARD-6b` says why — so the flag exists, is cleared where the
reference clears it, and is never set. The branch is unreachable and is kept so that group
2c has somewhere to put the fast path if it turns out to be worth having.

## XFER-2: The handler is a step driver

```
sel = (serviced != 0) ? 0x2000 : 0
SIO_CTRL |= sel | 0x12
step = step + 1
the connector bit = sel
result = the machine for this channel's request

if (result == 0)   -> XFER-3
if (result == 1)   -> XFER-4
otherwise          -> XFER-5
```

### XFER-2a: The step is incremented before the machine runs

A machine's first call is step `1`, and it dispatches on `step - 1`. Reproduced, because
a machine written against the other convention runs its steps one out.

### XFER-2b: The control register is read-modify-written

`0x12` is or-ed in, not assigned, and `0x2000` selects the second connector. Whatever else
the register held stays. Only `XFER-4` and `XFER-5` ever assign it, and both assign zero.

### XFER-2c: An unimplemented machine reports failure

Group 2c's machines do not exist, so every request's machine is absent. An absent machine
answers `-1`, which takes `XFER-5`: the transfer stops, the port is released, and the
caller gets the failure event.

That is a deliberate, complete and safe state rather than a hole: a program can queue a
request, watch it be scheduled, started and reported, and the only thing missing is the
sector. It is what makes `SCHED-3b` false and lets `SCHED-5a`'s self-test step be written.

## XFER-3: `0` means more steps

```
I_STAT = ~0x80
I_MASK |= 0x80
```

The whole of "keep going". The port interrupts again when the next byte has moved.

## XFER-4: `1` means done

```
clear the request scalar
SIO_CTRL = 0
in flight = 0
step = 0
SysDeqIntRP(1, node)
I_STAT = ~0x80
I_MASK &= ~0x80
if (the report is not suppressed):
    the new-card flag = 0
    state[serviced] = 0x01
    the channel B0(58h) reports = serviced
    A0(A7h)()
    DeliverEvent(0xF0000011, 0x0004)
```

## XFER-5: anything else means stop

```
SIO_CTRL = 0
in flight = 0
if (the report is not suppressed):
    the new-card flag = 0
    state[serviced] = 0x21
    the channel B0(58h) reports = serviced
    A0(A8h)()
    DeliverEvent(0xF0000011, 0x8000)
step = 0
clear the suppression flag
SysDeqIntRP(1, node)
I_STAT = ~0x80
I_MASK &= ~0x80
```

### XFER-5a: The two paths report at different points

Failure reports **before** it unregisters the node and masks the interrupt; success
reports **after**. Reproduced. A callback that queues another request sees a different
world in each case, and which one it sees is the reference's choice rather than ours.

### XFER-5b: `-1` does not mean "an error happened"

It means "stop". Whether anything went wrong is `XFER-6`'s question.

## XFER-6: The suppression flag

Cleared by the scheduler when it starts a transfer, and set by a machine that has already
delivered an event of its own. When set, `XFER-4` and `XFER-5` do everything except the
state byte, the callback and the event.

The read machine's third step is the case it exists for: on a card it has not seen before
it delivers spec `0x2000` itself and then returns `-1`, and the driver must not overwrite
that with a failure report.

## XFER-7: The outcome map

| Spec | Delivered by | State byte | Callback |
| --- | --- | --- | --- |
| `0x0004` | `XFER-4` | `0x01` | `A0(A7h)` |
| `0x0100` | `SCHED-4` | `0x11` | `A0(A9h)` |
| `0x0200` | group 2c | — | — |
| `0x2000` | group 2c | `0x01` | — |
| `0x8000` | `XFER-5` | `0x21` | `A0(A8h)` |

### XFER-7a: The state byte's upper bits are a cause of death

`0x10` timed out (`SCHED-4b`), `0x20` the transfer failed. Both leave `0x01` set, so the
channel is usable again either way, and nothing clears them — the next request assigns
over them (`CARD-3a`).

### XFER-7b: The three callbacks are deferred

`A0(A7h)`, `A0(A8h)` and `A0(A9h)`, each called with no arguments immediately before its
event. All three are user-installable slots and none is read, so all three stay on the
unimplemented stub. The call sites exist and are where they belong.

## XFER-8: Target-only in the same place

`I_STAT`, `I_MASK` and the port's control register, all of which `CARD-9` and `SCHED-5`
have already split out. Dispatching a machine is an ordinary call.

### XFER-8a: A self-test step is now possible

With `XFER-2c`, a request runs end to end and reports. `SCHED-5a` deferred the step to
"the group that can make it complete"; a step that queues a request, ticks a frame and
observes the failure event proves the whole chain except the protocol.

It is **not** written here. `StartCard` unmasks VBLANK, and a self-test that leaves it
unmasked with the card node registered changes what every step after it runs under. The
step to write is one that starts the card, drives it and stops it again, and it belongs
with the group that has a success to observe.

## Requirements summary

| ID | Requirement |
| --- | --- |
| XFER-1 | A second chain node, on priority 1, registered per transfer. |
| XFER-1a | Its verifier claims I_STAT bit 7. |
| XFER-1b | Its third test is the exception patch's flag, kept and never set. |
| XFER-2 | The handler runs one step per interrupt. |
| XFER-2a | The step is incremented before the machine runs. |
| XFER-2b | The control register is read-modify-written. |
| XFER-2c | An absent machine reports failure, which completes the pipeline. |
| XFER-3 | `0` acknowledges and stays unmasked. |
| XFER-4 | `1` releases the port and reports success. |
| XFER-5 | Anything else releases the port and reports failure. |
| XFER-5a | The two paths report at different points in the sequence. |
| XFER-5b | `-1` means stop, not necessarily an error. |
| XFER-6 | A machine that has reported for itself suppresses the driver's report. |
| XFER-7 | Five specs, three state bytes, three callbacks. |
| XFER-7a | The state byte's upper bits are a cause of death. |
| XFER-7b | The three callback slots stay deferred. |
| XFER-8 | Only the registers are target-only. |
| XFER-8a | A self-test step is possible now and belongs to group 2c. |
