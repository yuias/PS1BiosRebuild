# Specification: The Card Scheduler and Watchdog

Derived from `docs/analysis/34-card-scheduler.md`. Group 2a of the memory card, and the
answer to `CARD-7c`.

`StartCard` unmasks VBLANK and tells the timer node to stop acknowledging it. This is the
node that acknowledges it instead, and the per-frame work it does while it is there.

## SCHED-1: The card's chain node

Registered by `StartCard` on chain 2 (`CARD-7`), with the handler and verifier `CARD-6a`
left unset.

### SCHED-1a: The verifier claims VBLANK

```
if ((I_MASK & 0x01) == 0) return 0
if ((I_STAT & 0x01) == 0) return 0
return 1
```

The same shape as `IRQ-5`'s timer verifiers, for a different source.

### SCHED-1b: The handler returns to the chain walk

It does **not** call `ReturnFromException`. `IRQ-6b`'s timer handlers do, and this one
deliberately does not: the card driver services the frame and lets every node behind it
see the same interrupt.

### SCHED-1c: `ChangeClearPad`'s variable gates the acknowledge

`B0(5Bh)`'s flag — which `docs/spec/29` recorded as a pad variable with no reader in
scope — is what decides whether this handler writes `I_STAT`. `StartCard` sets it to `1`.

Setting it to `0` while the node is registered leaves VBLANK asserted with the timer node
already told not to clear it, and the machine takes the interrupt again immediately. That
is the reference's behaviour and is not guarded against.

## SCHED-2: The frame tick

Runs only when `StartCard` has run.

```
undeliver all five card events
if (a transfer is in flight)  -> SCHED-4
else                          -> SCHED-3
```

### SCHED-2a: The event class and its specs

`0xF0000011`, with specs `0x0004`, `0x0100`, `0x0200`, `0x2000` and `0x8000`. Only
`0x0100` is delivered by this group (`SCHED-4`); the other four are group 2b's.

### SCHED-2b: Every spec is undelivered at the top of each frame

`DLV-2`: a descriptor already marked delivered swallows the next delivery, so the driver
clears all five rather than trusting a reader to have consumed them.

The consequence is the requirement: **a reader has one frame to notice an event.** Miss
it and it is gone, with nothing recording that it happened.

## SCHED-3: The scheduler

```
serviced = 1 - serviced
if (state[serviced] & 0x01) return              # idle
prepare the transfer and start it               # SCHED-3b
```

### SCHED-3a: One channel per frame, alternating unconditionally

The channel flips every frame whether or not either has work. A request queued on the
channel that has just been serviced therefore waits a full frame before it begins, and
`CARD-4a`'s "accepted, not done" is the reason a caller cannot tell.

### SCHED-3b: Starting a transfer is deferred — since answered

This deferred registering the transfer node, preparing the context and kicking the port to
group 2b, leaving a noticed request queued and nothing in flight.

**Answered by `XFER-2`.** The scheduler now registers the node, clears the step and the
suppression flag, marks the transfer in flight and runs the first step immediately.
`XFER-2c` is what makes that complete without the state machines.

## SCHED-4: The watchdog

Reached when the previous frame's transfer has not finished.

```
in flight = 0
step = 0
I_STAT = ~0x80                                  # acknowledge IRQ 7
I_MASK &= ~0x80
SIO control = 0
state[serviced] = 0x11
the new-card flag = 0
the channel B0(58h) reports = serviced
the user callback                               # SCHED-4c
DeliverEvent(0xF0000011, 0x0100)
unregister the SIO node
SIO control = 0x40, baud = 0x88, mode = 0x0D, control = 0
```

### SCHED-4a: One frame is the whole timeout

No counter, no retry, no backoff. A transfer that has not completed by the next VBLANK is
abandoned and reported.

### SCHED-4b: `0x10` is a fifth state-byte value

`CARD-3a` listed four. The timeout produces `0x01 | 0x10`: the channel is usable again
**and** flagged as having failed. Only this path produces it, and nothing here clears the
flag — the next request assigns over it (`CARD-3a`), so the flag survives exactly until
the channel is used again.

### SCHED-4c: The user callback is deferred

`A0(A9h)`, called with no arguments immediately before the event. Conventionally one of
the `bu_callback_*` slots a program installs, and not read. Left on the unimplemented
stub, as `RING-8a` left `A0(B2h)` before `docs/analysis/31` read it.

### SCHED-4d: The port is reinitialised, not stopped

Reset, baud `0x88`, mode `0x0D`, then control cleared. Reproduced as three writes in that
order; what the values mean is group 2b's, which is the first group with a reason to know.

## SCHED-5: Target-only in one place

The decisions — the alternation, the idle test, the state byte, the event calls — are
portable and `tests/` builds them. `I_STAT`, `I_MASK` and the SIO control registers are
not, and go in the shim `CARD-9` already established.

`DeliverEvent` and `UnDeliverEvent` are `B0` functions in the same kernel, so they are
direct calls (`SYS-11` does not apply within a region).

### SCHED-5a: The self-test still does not start the card

`CARD-7c` is answered — the node now acknowledges VBLANK, so `StartCard` no longer wedges
the machine — and `XFER-8a` records that a step is now possible at all.

It is still not written. `StartCard` leaves VBLANK unmasked and the card node registered,
which changes what every self-test step after it runs under, and the step worth writing is
one that observes a transfer *succeed*. That belongs to group 2c.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SCHED-1 | The card's chain node, on chain 2. |
| SCHED-1a | Its verifier claims VBLANK. |
| SCHED-1b | Its handler returns to the chain walk rather than resuming. |
| SCHED-1c | `ChangeClearPad`'s variable gates the VBLANK acknowledge. |
| SCHED-2 | The frame tick runs only while the card is started. |
| SCHED-2a | Event class `0xF0000011`, five specs. |
| SCHED-2b | All five are undelivered every frame; a reader has one frame. |
| SCHED-3 | One channel per frame, alternating unconditionally. |
| SCHED-3a | A just-serviced channel waits a full frame. |
| SCHED-3b | Starting a transfer is deferred to group 2b. |
| SCHED-4 | The watchdog resets the port and reports. |
| SCHED-4a | One frame is the whole timeout. |
| SCHED-4b | `0x10` is a fifth state-byte value, produced only here. |
| SCHED-4c | `A0(A9h)` stays deferred and unpublished. |
| SCHED-4d | The port is reinitialised with three values in order. |
| SCHED-5 | Only the registers are target-only. |
| SCHED-5a | The self-test still does not start the card. |
