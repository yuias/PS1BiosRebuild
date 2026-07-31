# Specification: The Card Protocol

Derived from `docs/analysis/36-card-read-protocol.md` and
`docs/analysis/37-card-write-and-info.md`. Group 2c, the last of the memory card's
transport, and the answer to `XFER-2c`.

Three state machines, one step per interrupt, dispatched by `XFER-2`.

## PROTO-1: Three machines

| Machine | Reference steps | Ours | Command |
| --- | --- | --- | --- |
| read | 13 | 140 | `'R'` |
| write | 10 | 138 | `'W'` |
| info | 4 | 4 | `'R'` |

Ours are longer because of `PROTO-7`. A step outside a machine's range answers `-1`,
which is `XFER-5`.

## PROTO-2: Every step ends the same way

Acknowledge the port with `SIO_CTRL |= 0x10`, acknowledge `I_STAT` bit 7, and answer `0`,
`1` or `-1`. A step that expects a byte reads it before it writes the next one.

### PROTO-2a: Step 1 sets the in-flight flag

All three machines, in their first step — which is the same step that selects the card. So
`SCHED-4`'s watchdog can only fire once a transfer has actually begun.

## PROTO-3: The read machine

| Step | Sends | Expects | Mismatch |
| --- | --- | --- | --- |
| 1 | `0x81 + (port & 0xF)` | — | — |
| 2 | `'R'` | — | — |
| 3 | `0` | the status byte (`PROTO-6`) | reports and stops |
| 4 | `0` | `0x5A` | `-1` |
| 5 | sector high | `0x5D` | `-1` |
| 6 | sector low | — | — |
| 7 | `0` | — | — |
| 8 | `0` | `0x5C` | `-1` |
| 9 | `0` | `0x5D` | `-1` |
| 10 | `0` | sector high, echoed | `-1` |
| 11 | the data index | sector low, echoed | `-1` |
| 12…138 | `0` | payload bytes 0…126 (`PROTO-7`) | — |
| 139 | `0` | payload byte 127 | — |
| 140 | `0` | the checksum, then `'G'` | `-1` |

Step 1 also writes `SIO_CTRL = 0x1003`, or `0x3003` on channel 1, and discards a byte
before selecting.

### PROTO-3a: Step 10 seeds the checksum

`sector low ^ sector high`, and the data index is set to zero. Every payload byte is
xored in, and step 140 compares.

### PROTO-3b: Step 140 spins

It waits on `SIO_STAT` bit 1 before reading the final byte — the only spin in the whole
driver, and it runs inside an interrupt handler. Reproduced; `WAIT-3` applies, so the read
must stay inside the loop and `checkimage` proves it.

## PROTO-4: The write machine

| Step | Sends | Expects | Mismatch |
| --- | --- | --- | --- |
| 1 | `0x81 + (port & 0xF)` | — | — |
| 2 | `'W'` | — | — |
| 3 | `0` | the status byte, **saved** | bit `0x08` reports and stops |
| 4 | `0` | `0x5A` | `-1` |
| 5 | sector high | `0x5D` | `-1` |
| 6 | sector low | — | — |
| 7…134 | payload bytes 0…127 | — | — |
| 135 | the checksum | — | — |
| 136 | `0` | — | — |
| 137 | `0` | `0x5C` | `-1` |
| 138 | `0` | `0x5D`, then the result byte | `-1` |

### PROTO-4a: The checksum is seeded across two steps

Step 5 sets it to the sector's high byte and step 6 xors in the low byte, where the read
machine does both in one. Same value, different shape, and both are reproduced as they
are.

### PROTO-4b: Step 138 judges the write

```
if (byte != 0x5D) return -1
wait for SIO_STAT bit 1
result = SIO_DATA
if (the new-card flag is clear and the SAVED status byte has 0x04):
    report spec 0x8001                    # PROTO-9
switch (result):  'G' -> 1;  'N' -> -1;  0xFF -> -1;  otherwise -> -1
```

`'N'` and `0xFF` are read separately and answered identically. Reproduced as three cases,
because collapsing them would lose the only evidence that they were meant to differ.

### PROTO-4c: The saved status byte is judged seven steps later, on a different bit

Step 3 acts on `0x08` immediately; step 138 acts on `0x04` of the byte step 3 saved.

## PROTO-5: The info machine

```
step 1:  select
step 2:  'R'
step 3:  the status byte -- 0x04 reports 0x8000, 0x08 reports 0x2000, either stops
step 4:  0x5A -> 1, anything else -> -1
```

`_card_info` is a read that stops after the status byte. It sends `'R'` rather than a
command of its own, which is why `CARD-4c` found it storing a zero sector and a null
buffer — it never reaches either.

## PROTO-6: The status byte

| Bit | Meaning | Reported as |
| --- | --- | --- |
| `0x04` | reported by info and by the write's last step | `0x8000` from info, `0x8001` from write |
| `0x08` | a card not talked to before | `0x2000` from all three |

Every check is skipped when the new-card flag is set, which is what `B0(50h)` `_new_card`
sets. `CARD-8` recorded that flag as having no reader; it has six.

A report always sets the channel's state to `0x01`, names the channel through `B0(58h)`,
calls a callback, delivers its spec, sets `XFER-6`'s suppression flag and answers `-1`. So
a status report **stops the transfer** and is not a failure.

## PROTO-7: The payload is steps, not a patched-in fast path — deviation

The reference moves the sector from a routine it patches into its own exception entry:
127 bytes for a read, 128 for a write, one per interrupt, ahead of the chain walk
(`docs/analysis/36`).

Not reproducible literally — `CARD-6b` — so the payload becomes ordinary steps of the
machine. One byte per interrupt either way; the difference is that each byte costs a chain
walk rather than a handful of instructions, which a one-frame timeout (`SCHED-4a`) has
room for.

### PROTO-7a: The read's payload is 127 + 1 and the write's is 128

Preserved, because it is not arbitrary: the read's last byte is taken by the step that has
to notice the payload is over, and a write has no such step. Ours keeps the split so the
step that follows the payload is the same step it is in the reference.

### PROTO-7b: The escape hatch stays documented

`XFER-1b`'s flag exists, is cleared where the reference clears it, and is never set.
`docs/analysis/36` records in full what moving the payload behind a real hook would take:
one indirect call in `src/kernel/exception_entry.S` through a null-by-default variable.

The reason to reach for it is latency on real hardware, and the way to know is to measure.
Until then this requirement is the record that the option exists.

## PROTO-8: The five callbacks stay deferred

`A0(A7h)`, `A0(A8h)`, `A0(A9h)`, `A0(AAh)` and `A0(AEh)`. Each is called with no arguments
immediately before its event and none is read, so all five keep the unimplemented stub and
the call sites are left where they belong.

`A0(AEh)` is the fifth, and does not fit the naming the other four suggest.

## PROTO-9: Two specs that do not fit

- **`0x8001`** is delivered by `PROTO-4b` and is **not** one of the five `SCHED-2b`
  undelivers, so unlike every other card event it stays delivered until someone consumes
  it. One bit from `0x8000`; whether that is deliberate is unestablished. Reproduced.
- **`0x0200`** is undelivered every frame and delivered by nothing in the entire
  subsystem. Left undelivered here too. Its **consumer** is now known: the card's `write`
  path treats it as "this frame could not be written", retires the frame into the
  broken-sector list and rewrites the data into a spare (`docs/analysis/40` §4). What
  delivers it is still not established.

## PROTO-10: Target-only in one more place

The port's data and status registers, which join the control, baud and mode registers
`SCHED-5` already split out. Everything else — the step tables, the comparisons, the
checksum — is portable and `tests/` builds it against a fake card.

## PROTO-11: The self-test starts the card

`XFER-8a` deferred the step to the group that could make a transfer succeed. This is it.

The step starts the card, queues a read, drives frames until the event arrives, and stops
the card again. On a machine with no card the transfer fails at its first status byte,
which is itself the thing worth proving: the whole chain — queue, schedule, register,
step, report, release — runs on a CPU.

### PROTO-11a: It must stop the card again

`StartCard` leaves VBLANK unmasked and both nodes registered. A step that did not undo
that would change what every later step runs under, and `SCHED-1c` means the VBLANK
acknowledge would move with it.

## Requirements summary

| ID | Requirement |
| --- | --- |
| PROTO-1 | Three machines; an out-of-range step answers `-1`. |
| PROTO-2 | Every step acknowledges the port and `I_STAT`. |
| PROTO-2a | Step 1 sets the in-flight flag. |
| PROTO-3 | The read protocol. |
| PROTO-3a | Step 10 seeds the checksum from the sector. |
| PROTO-3b | The last step spins on the port's status. |
| PROTO-4 | The write protocol. |
| PROTO-4a | The checksum is seeded across two steps. |
| PROTO-4b | The last step judges `'G'`, `'N'` and `0xFF`. |
| PROTO-4c | The saved status byte is judged later, on a different bit. |
| PROTO-5 | Info is a read that stops after the status byte. |
| PROTO-6 | The status byte's two bits, and what suppresses them. |
| PROTO-7 | The payload is steps, not a patched-in fast path. Deviation. |
| PROTO-7a | The read's 127 + 1 split is preserved. |
| PROTO-7b | The escape hatch stays documented. |
| PROTO-8 | Five callback slots stay deferred. |
| PROTO-9 | `0x8001` is never undelivered; `0x0200` is never delivered. |
| PROTO-10 | The port's data and status registers are target-only. |
| PROTO-11 | The self-test starts the card, drives a transfer and stops it. |
| PROTO-11a | And must stop it, or every later step changes. |
