# Analysis: The Card Write and Info Protocols

Group 2c's other two machines, read against `docs/analysis/36-card-read-protocol.md`,
which established the shape they share and the fast path they both lean on.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x51f4 0x5688   # write, 10 steps
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5b64 0x5da8   # info, 4 steps
```

Tables: write at `0x6C70` (10 entries), info at `0x6CCC` (4). Both dispatch on
`step - 1`, both answer `-1` when the step is out of range, and both end every step the
same way as the read machine.

## The write machine

| Step | Sends | Expects | On a mismatch |
| --- | --- | --- | --- |
| 1 | `0x81 + (port & 0xF)` | — | — |
| 2 | `'W'` (`0x57`) | — | — |
| 3 | `0` | the status byte, **saved** | bit `0x08` reports and stops |
| 4 | `0` | `0x5A` | `-1` |
| 5 | sector high byte | `0x5D` | `-1` |
| 6 | sector low byte | — | — |
| 7 | the checksum | — | — |
| 8 | `0` | — | — |
| 9 | `0` | `0x5C` | `-1` |
| 10 | `0` | `0x5D`, then the result byte | `-1` |

- **Step 1 sets the in-flight flag.** So does the read machine's and the info machine's.
  `SCHED-4`'s watchdog can only fire once a machine's first step has run, which is the
  same instruction that starts the transfer.
- **Step 5 seeds the checksum** with the sector's high byte and **step 6 xors in the low
  byte**, where the read machine does both at once in its step 10. Same result.
- **Step 6 arms the fast path**, which then sends all `0x80` data bytes and accumulates
  them into the same checksum. The write has no equivalent of the read's step 12: the
  fast path sends the last byte too.
- **Step 7 sends the checksum** the fast path finished, and reads two bytes off the port
  first rather than one — the fast path left one pending.

### Step 10 is where a write is judged

```
if (byte != 0x5D) return -1
wait until SIO_STAT bit 1
result = SIO_DATA
if (the new-card flag is clear and the SAVED status byte has 0x04):
    the new-card flag = 0
    state[chan] = 0x01
    the channel B0(58h) reports = chan
    A0(AEh)()
    DeliverEvent(0xF0000011, 0x8001)
    the report-suppression flag = 1
switch (result):
    'G'  (0x47) -> return 1
    'N'  (0x4E) -> return -1
    0xFF        -> return -1
    otherwise   -> return -1
```

Three things.

- **`'N'` and `0xFF` are distinguished and then treated identically.** The reference reads
  three specific values and answers `-1` for two of them and for everything else. Only the
  code's shape says they were ever meant to differ.
- **The status byte saved in step 3 is judged in step 10**, seven steps later, and against
  a *different* bit than the one step 3 tested. Step 3 acts on `0x08`; step 10 acts on
  `0x04`.
- **Spec `0x8001`, which nothing undelivers.** `SCHED-2b` clears `0x0004`, `0x0100`,
  `0x0200`, `0x2000` and `0x8000` at the top of every frame. `0x8001` is not among them,
  so unlike every other card event it stays delivered until someone consumes it.

  Recorded, not explained. It is one bit away from `0x8000` and could be a typo in the
  reference as easily as a design; nothing here settles which.

## The info machine

| Step | Sends | Expects |
| --- | --- | --- |
| 1 | `0x81 + (port & 0xF)` | — |
| 2 | `'R'` (`0x52`) | — |
| 3 | `0` | the status byte |
| 4 | `0` | `0x5A`, and that is the whole answer |

```
step 3:
    if (the new-card flag is set) return 0
    if (byte & 0x04):
        ... A0(A8h)(); DeliverEvent(0xF0000011, 0x8000); suppress; return -1
    if (byte & 0x08):
        ... A0(AAh)(); DeliverEvent(0xF0000011, 0x2000); suppress; return -1
    return 0

step 4:
    return (byte == 0x5A) ? 1 : -1
```

- **`_card_info` is a read that stops after the status byte.** It sends `'R'`, not a
  command of its own, and abandons the transfer four steps in. That is why `CARD-4c` found
  it storing a zero sector and a null buffer: it never reaches either.
- **It is the only place both status bits are tested in one step**, which is what makes it
  the function that answers "what is in this slot".
- **The fast path never runs for it.** `docs/analysis/36` found the fast path dispatching
  on the state byte and falling through for `0x08`, the info bit. This is the other end of
  that: info has no payload phase to hand over.

## The status byte

Every machine reads it in its step 3, and between them they settle both bits:

| Bit | Meaning | Reported as |
| --- | --- | --- |
| `0x04` | reported by info and by the write's step 10 | `0x8000` from info, `0x8001` from write |
| `0x08` | a card not talked to before | `0x2000` from all three |

`B0(50h)` `_new_card` sets the flag that suppresses every one of these checks, in all
three machines. `CARD-8` recorded it as setting a variable with no reader; it has six.

## The four callbacks

| Slot | Called from |
| --- | --- |
| `A0(A7h)` | `XFER-4`, on success |
| `A0(A8h)` | `XFER-5`, on failure, and info's `0x04` |
| `A0(A9h)` | `SCHED-4`, on timeout |
| `A0(AAh)` | the `0x08` report, in read and info |
| `A0(AEh)` | the write's `0x8001` report |

Five, not four — `A0(AEh)` is a fifth slot and does not fit the `bu_callback_*` naming the
other four suggest. All are called with no arguments and none is read.

## What this leaves

Settled: all three protocols, both status bits, the checksum in both directions, and what
each machine does with a card it has not seen.

Not settled:

- Spec `0x0200`. Nothing in the whole subsystem has been seen to deliver it, and the
  scheduler undelivers it every frame.
- Whether `0x8001` is deliberate.
- Why `'N'` and `0xFF` are read separately and answered identically.
- All five callback slots.
