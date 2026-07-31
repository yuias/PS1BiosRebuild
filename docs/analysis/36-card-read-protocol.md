# Analysis: The Card Read Protocol, and the Fast Path

Group 2c of `docs/analysis/32-memory-card-survey.md`, first half: the read state machine
`XFER-2` dispatches, and the routine `CARD-6b` recorded the reference patching into its
own exception entry.

They have to be read together, because **the read machine does not move the sector**. It
moves one byte of it. The other 127 are the patched-in routine's, and that is why the
patch exists.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5688 0x5b64   # the read machine
tools/romdis.py assets/SCPH-7000.bin $K --range 0x641c 0x65a0   # the fast path
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6380 0x6390   # what arms it
tools/romdis.py assets/SCPH-7000.bin $K --range 0x63bc 0x63f8   # what installs it
```

## The machine's shape

```
chan   = the channel being serviced
step   = the driver's step counter
sector = sector_of[chan]        # read back as a HALFWORD
buffer = buffer_of[chan]
if (step - 1 >= 13) return -1
jump to table[step - 1]         # 0x6C98
```

Thirteen steps, one per interrupt, and every one of them ends the same way: acknowledge
the port with `SIO_CTRL |= 0x10`, acknowledge `I_STAT` bit 7, and answer `0`, `1` or `-1`.

An out-of-range step answers `-1`, which is `XFER-5`.

## The thirteen steps

| Step | Sends | Expects | On a mismatch |
| --- | --- | --- | --- |
| 1 | `0x81 + (port & 0xF)` | — | — |
| 2 | `'R'` (`0x52`) | — | — |
| 3 | `0` | bit `0x08` means a card not seen before | reports and stops |
| 4 | `0` | `0x5A` | `-1` |
| 5 | sector high byte | `0x5D` | `-1` |
| 6 | sector low byte | — | — |
| 7 | `0` | — | — |
| 8 | `0` | `0x5C` | `-1` |
| 9 | `0` | `0x5D` | `-1` |
| 10 | `0` | the sector's high byte, echoed | `-1` |
| 11 | the data index | the sector's low byte, echoed | `-1` |
| 12 | `0` | the 128th data byte | — |
| 13 | `0` | the checksum, then `'G'` | `-1` |

Step 1 also writes `SIO_CTRL = 0x1003`, or `0x3003` on channel 1, and discards a byte
before selecting. `0x81` is the memory card's device select where a controller is `0x01`.

### Step 3 is the card-change check

```
if (the new-card flag is set) return 0
if ((byte & 0x08) == 0) return 0
the new-card flag = 0
state[chan] = 0x01
the channel B0(58h) reports = chan
A0(AAh)()                                # unread
DeliverEvent(0xF0000011, 0x2000)
the report-suppression flag = 1
return -1
```

So spec `0x2000` is **"a card you have not talked to before is in this slot"**, and it is
delivered by stopping the transfer rather than by completing it. `XFER-6`'s suppression
flag exists for exactly this: the driver must not overwrite this report with a failure.

`B0(50h)` `_new_card` sets the flag that suppresses the check (`CARD-8`), which is what
that function is for — it says "I know, stop telling me".

### Step 10 starts the checksum

```
checksum[chan] = (sector & 0xFF) ^ ((sector >> 8) & 0xFF)
the data index = 0
```

The running checksum is seeded with the address, per the card's protocol.

### Step 11 arms the fast path

Its last act is `0x6380()`, which is two instructions: `0x75C0 = 1`.

That is the flag `XFER-1b` recorded — the one that makes the chain node's verifier decline
its own interrupt. From here until it is cleared, the transfer is somebody else's.

## The fast path

`InitCard` copies four instructions — `lui $2, 0; addiu $2, $2, 0x641C; jalr $2; nop` —
over the exception entry at `0x0CF0` and calls `flushCache`. The routine they call:

```
if (0x75C0 == 0) return to the normal exception path
if ((I_STAT & 0x80) == 0) return to the normal path
if ((I_MASK & 0x80) == 0) return to the normal path

st = the channel's state byte
if (st == 0x04):                       # a write
    (void)SIO_DATA
    b = *cursor++
    SIO_DATA = b
    SIO_CTRL |= 0x10
    I_STAT = ~0x80
    *checksum ^= b
    if (++count >= 0x80) 0x75C0 = 0
    resume the interrupted thread       # without the chain walk

if (st == 0x02):                       # a read
    b = SIO_DATA
    *cursor++ = b
    SIO_DATA = 0
    SIO_CTRL |= 0x10
    I_STAT = ~0x80
    *checksum ^= b
    if (++count >= 0x7F) 0x75C0 = 0
    resume the interrupted thread

return to the normal path
```

Its three pointers are the context `0x6390` prepared when the transfer was scheduled: the
cursor is the caller's buffer, the checksum is `0x7560[chan]`, and the state byte is
`state[chan]`. The counter is its own.

Four things.

- **It is the payload.** One byte per interrupt, with no chain walk, no verifier and no
  handler — it runs inside the exception entry and returns straight to the interrupted
  thread. That is the entire reason for the self-modifying code.
- **Read moves `0x7F` bytes and write moves `0x80`.** The asymmetry is not a defect: the
  read machine's step 12 takes the 128th byte itself, because it has to be the step that
  notices the payload is over. A write has no such step.
- **It dispatches on the channel's state byte**, not on which machine is installed. `0x02`
  and `0x04` are `CARD-3a`'s read and write bits, read through a pointer prepared for it.
  An info request (`0x08`) falls through to the normal path, which is why info has no
  payload phase.
- **It checks `I_MASK` as well as `I_STAT`**, so it will not run for a masked source even
  though it is ahead of everything that would normally check.

## Step 12 and 13 close it

```
step 12:  b = SIO_DATA; buffer[0x7F] = b; checksum[chan] ^= b
step 13:  b = SIO_DATA
          if (b != checksum[chan]) return -1
          wait until SIO_STAT bit 1                # transmit ready
          if (SIO_DATA != 'G') return -1
          return 1
```

`'G'` is `0x47`, the card's "good" status. Step 13 contains the only spin in the whole
driver, and it is inside an interrupt handler.

## What this means for us

`CARD-6b` said the exception-entry patch was "not reproduced" and left group 2 to decide
what to do instead. It is now clear that the decision is not cosmetic: **127 of a read's
128 bytes are moved by the patched-in routine**, so something has to move them.

Three options, none of them free:

1. **Make them steps.** The chain node's machine grows from 13 steps to 140 and moves
   every byte itself. No exception-entry change; the cost is a full chain walk per byte
   instead of a handful of instructions.
2. **A structural hook.** Give our exception entry a function pointer it calls before the
   chain walk, and put the payload loop behind it. Closest to the reference, and
   `XFER-1b` already left the flag in place for it — but it means changing
   `src/kernel/exception_entry.S`, which every other group depends on.
3. **One step, spinning.** Move all 127 bytes inside step 11 by polling `SIO_STAT`. Far
   simpler than either, and it holds the CPU inside an interrupt handler for the length of
   a sector.

**Decided: option 1.** The payload becomes steps, and the exception entry is not touched.
It keeps the reference's one-interrupt-per-byte structure, it is self-contained, and the
only difference is that each byte costs a chain walk rather than a handful of
instructions — which a one-frame watchdog (`SCHED-4a`) has room for.

Option 2 is **kept open on purpose**, and this is what it would need:

- `XFER-1b`'s flag already exists, is cleared where the reference clears it, and is never
  set. Setting it is what hands a transfer to a fast path.
- `src/kernel/exception_entry.S` would gain one indirect call before the chain walk,
  through a kernel variable that is null by default — a structural hook rather than the
  reference's rewritten instructions. `CARD-6b` is the requirement that says why the
  rewrite itself is not reproducible here.
- The payload steps would move behind it unchanged; they are the same loop either way.

The reason to reach for it is latency, and the way to know is to measure a real card. Until
then option 1 is the smaller change and the one that can be undone.

## What this leaves

Settled: the read protocol end to end, the fast path for both directions, the card-change
report, the checksum, and what `_new_card` is for.

Not settled:

- The write machine (`0x51F4`) and the info machine (`0x5B64`).
- Event spec `0x0200`, which neither the driver nor this machine delivers.
- `A0(AAh)`, step 3's callback — the fourth of the four `bu_callback_*` slots, after
  `A0(A7h)`, `A0(A8h)` and `A0(A9h)`.
- `0x7558`, the data index step 10 clears and step 11 sends. The fast path keeps its own
  counter and does not read it.
