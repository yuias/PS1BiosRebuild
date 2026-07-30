# Analysis: The Serial Console

`A0(98h)` and the driver behind it — the first device in this project that does anything,
and the first hardware analysis since the root counters. `docs/analysis/26` left it as the
one thing `C0(1Bh)`'s selector `1` could install and nothing implemented;
`docs/analysis/29` did its kernel half.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d4cc 0xbfc0d4f0   # A0(98h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0c890 0xbfc0c9cc   # init
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0c9cc 0xbfc0cab4   # open
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0cab4 0xbfc0cc68   # transfer
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0cc68 0xbfc0cd80   # ioctl
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0cd80 0xbfc0cf84   # setBaud
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0cf84 0xbfc0d0cc   # baudCode
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d0d0 0xbfc0d11c   # nextBaud
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d11c 0xbfc0d34c   # receive
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d34c 0xbfc0d4cc   # transmit
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03990 0xbfc039ac   # the delay
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc01a60 0xbfc01a84   # postCode
```

## Identification

| Address | Function |
| --- | --- |
| `0xBFC0D4CC` | `A0(98h)` `AddConsoleDevice()` |
| `0xBFC0E59C` | the descriptor |
| `0xBFC0C890` | `init()` |
| `0xBFC0C9CC` | `open(fcb, name)` |
| `0xBFC0CAB4` | `transfer(fcb, direction)` |
| `0xBFC0CC68` | `ioctl(fcb, cmd, arg)` |
| `0xBFC0CD80` | `setBaud(unit)` |
| `0xBFC0CF84` | `baudCode(baud)` |
| `0xBFC0D0D0` | `nextBaud(baud)` |
| `0xBFC0D11C` | `receive(unit)` |
| `0xBFC0D34C` | `transmit(c, unit)` |
| `0xBFC03990` | the inter-access delay |
| `0xBFC01A60` | `postCode(n)`, the ROM's copy |

## It is not the SIO port

The device is an **SCN2681 DUART at `0x1F802020`**, in the Expansion 2 window — not the
`0x1F801050` serial port. The image says so itself: `0xBFC0E534` is
`"tty(s2681) bad function"`, and `0xBFC0E584`/`0xBFC0E590` are `"s2681(1)"` and
`"s2681(0)"`.

`0xBFC0E530` holds the base, and the two channels are `0x08` apart. Every access is a
**byte** access.

| Offset | Read | Write |
| --- | --- | --- |
| `+0x00` | mode | MR1, then MR2 |
| `+0x01` | status | clock select |
| `+0x02` | — | command |
| `+0x03` | receive holding | transmit holding |
| `+0x04` | input port change | auxiliary control |
| `+0x05` | interrupt status | interrupt mask |
| `+0x08`-`+0x0B` | the same four, channel B |
| `+0x0E` | — | set output port bits |

Two independent confirmations that the part is what the string says. The command values
the driver writes — `0x10` "reset the mode pointer", `0x20` "reset receiver", `0x30`
"reset transmitter", `0x40` "reset error status", `0x50` "reset break change" — are the
2681's, and `baudCode`'s table below is the 2681's baud set 2 exactly, gap included.

### Every write is followed by a delay

`0xBFC03990` is four uncached word stores to a scratch address, and it runs after every
single register write. It takes no arguments and does nothing else: it is bus recovery
time for a slow peripheral, spent in a form the write buffer cannot collapse.

Reads are not delayed this way. Status is read back to back in every spin loop; the
receive holding register is the one read that is followed by a wait, and that wait is one
of the open-coded countdown loops of `0x1E`, `0x12C` or `0x7530`, called out where they
occur.

## `A0(98h)` `AddConsoleDevice`

Four instructions, exactly like `A0(99h)`: `AddDevice(0xBFC0E59C)`, through the same
`0xBFC0D9F0` `B0(47h)` thunk. `SYS-11` for the fourth time.

### The descriptor

| Offset | Value |
| --- | --- |
| `name` | `"tty"` |
| `flags` | **`0x03`** |
| `block_size` | `1` |
| `description` | `"CONSOLE"` |
| `init` | `0xBFC0C890` |
| `open` | `0xBFC0C9CC` |
| `transfer` | `0xBFC0CAB4` |
| `ioctl` | `0xBFC0CC68` |
| `close`, `read`, `write`, the rest | `0xBFC06FDC`, the do-nothing stub |

- **The same name and description as the dummy console**, which is what makes `C0(1Bh)`'s
  `RemoveDevice("tty")` swap one for the other.
- **`0x03`, so `isatty` says yes.** The dummy console's `0x01` says no
  (`docs/analysis/26`). Two devices called `"tty"`, one of which is a tty.
- **No `0x10`**, so `read` and `write` dispatch through `transfer` and not through the
  direct entry points, which are stubs (`FILE-8`).
- **`close` does nothing.** Closing the console neither drains it nor touches the
  hardware; only the descriptor is freed.

## `init()`

Runs once, from `AddDevice` (`DEV-4`). It configures **both** channels whichever one is
about to be opened.

```
ACR = 0x80                          # baud rate set 2
OPCR = 0
IMR = 0                             # every interrupt masked, and never unmasked
for chan in (A, B):
    CR = 0x0A                       # disable receiver and transmitter
    CR = 0x20, 0x30, 0x40, 0x50     # reset rx, tx, error status, break change
    record the channel's base       # duart[0], duart[1]
ring[0].write = ring[0].read = 0    # NOT ring[0].data
bzero(ring[0].data, 0x100)
ring[1].write = ring[1].read = 0
bzero(ring[1].data, 0x100)
opened = 0
```

Three things fall out:

- **The driver is polled, not interrupt-driven.** `IMR = 0` and nothing ever writes it
  again. Every character in and out is a status-register spin, which is why `read`'s
  blocking path has to call `_cdevscan` rather than sleep.
- **`ACR = 0x80` selects baud set 2**, which is what makes `baudCode`'s table mean what it
  means.
- **`init` leaves both rings' ends null**, not pointing at the data. A `_circputc`
  (`RING-4`) on a ring in that state would store through a null pointer. It is `setBaud`,
  reached from `open`, that first makes a ring usable — so the driver depends on nothing
  pushing into a ring before its channel is opened, and nothing does.

## `open(fcb, name)`

```
unit = fcb->unit
postCode(0x0C)
if (unit >= 2) { fcb->error = 6; return -1 }
fcb->flags |= 0x1000
chan = duart[unit]
CR = 0x0A, 0x20, 0x30, 0x40, 0x50   # the same five as init
CR = 0x05                           # enable receiver and transmitter
baud[unit] = 9600
setBaud(unit)
opened = 1
return 0
```

- **Two units, `tty00:` and `tty01:`**, which are the DUART's two channels. `FILE-4a`'s
  hexadecimal unit rule already parses both.
- **The name is ignored.** Only the unit the resolver put in the control block matters.
- **`fcb->flags |= 0x1000`** — the device sets the open bit, not `open` itself
  (`FILE-5`). It is also the only bit anything sets here: the `mode` the caller passed is
  already in the word.
- **9600 baud, always.** There is no way to ask for another rate at `open`; the only ways
  to change it are `nextBaud` on a BREAK, and re-opening.
- **Error `6` for a bad unit.** Conventionally `ENXIO`. The same value `C0(14h)` writes
  for an unsupported operation.

## `setBaud(unit)`

```
code = baudCode(baud[unit])
if (code < 0) return                     # the rate stands, the hardware is untouched
CSR = code | (code << 4)                 # the same divisor for receive and transmit
CR = 0x10                                # point at MR1
MR1 = 0x93                               # 8 bits, no parity, RxRTS
MR2 = (baud[unit] == 110) ? 0x0F : 0x07  # 2 stop bits at 110, else 1
*(base + 0x0E) = 1                       # set output port bit 0
postCode(0x0A + unit)
spin(0x7530)
if (status & 0x01) {                     # flush whatever arrived during the change
    n = 0x3E7
    do { spin(0x12C); read and discard the receive holding register }
    while (--n > 0 && (status & 0x01))
}
CR = 0x50                                # reset break change
CR = 0x40                                # reset error status
ring[unit].write = ring[unit].read = ring[unit].data
postCode(0x0B)
```

- **`MR1 = 0x93`, `MR2 = 0x07`** is 8-N-1. The `110` case is the classic teletype
  exception: two stop bits.
- **The output port write is not per channel.** It goes to the DUART's own register
  `+0x0E`, at the base, whichever unit is being configured.
- **It posts.** `0x0A` for unit 0 and `0x0B` for unit 1, then `0x0B` unconditionally at
  the end — so unit 1 posts `0x0B` twice and the two stages are indistinguishable.
- **This is where a ring becomes usable** (`RING-2a`), and where a rate change discards
  anything already buffered in the receiver.

### `baudCode(baud)` — the 2681's baud set 2

| Baud | Code |
| --- | --- |
| 75 | `0` |
| 110 | `1` |
| 134 | `2` |
| 150 | `3` |
| 300 | `4` |
| 600 | `5` |
| 1200 | `6` |
| 1800 | `A` |
| 2400 | `8` |
| 4800 | `9` |
| 9600 | `B` |
| 19200 | `C` |
| anything else | `-1` |

Code `7` — 1050 baud on the real part — is the one the switch omits, and `1800` sitting
at `A` rather than `7` is what identifies the table as set 2 rather than set 1. An
unlisted rate is not an error anyone reports: `setBaud` simply returns, leaving the
hardware at whatever it was.

## `transfer(fcb, direction)`

The whole of `read` and `write` for this device. `FILE-8` dispatches here because the
descriptor has no `0x10`.

### Reading

```
remaining = fcb->length
while (remaining != 0):
    while ((c = receive(unit)) != 0) _cdevinput(ring, c)     # drain the hardware
    if (!(fcb->flags & 0x04)):
        while (ring is empty) _cdevscan()                    # block
    if (ring is empty): return original length - fcb->length # partial
    *fcb->buffer++ = _circgetc(ring)
    fcb->length--
return original length
```

- **The hardware is drained into the ring first, every time round the loop**, and through
  `_cdevinput` — so XON/XOFF and the Ctrl-C test (`RING-6`) apply to everything typed,
  not just to what a reader eventually asks for.
- **`fcb->flags & 0x04` is the non-blocking bit**, and it is a bit of the `mode` the
  caller passed to `open`. Without it, a `read` of one byte spins in `_cdevscan` — which
  polls every open descriptor, this one included — until a character arrives. There is no
  timeout.
- **A blocking `read` always returns the full count**; only a non-blocking one can report
  fewer. The two paths return through different instructions and the partial one is the
  only subtraction.
- **A zero-length read returns zero having done nothing** — the loop is tested first.

### Writing

```
if (!(fcb->flags & 0x02)) goto bad function
remaining = fcb->length
fcb->length = remaining - 1                    # ALWAYS, even when remaining == 0
while (remaining != 0):
    transmit(*fcb->buffer++, unit)
    remaining = fcb->length
    fcb->length = remaining - 1                # ALWAYS
return original length
```

- **Writing needs `mode` bit `0x02`.** A descriptor opened without it aborts through
  `ioabort` rather than writing. `CON-5`'s `stdout` uses mode `2` and `stdin` mode `1`, so
  writing to `stdin` on this console is a diagnosed failure — and this is the **first
  evidence of what `open`'s `mode` bits mean**. Bit `0x02` is "writable"; bit `0x01` is
  tested by nothing anywhere.
- **`fcb->length` ends at `-1`, not `0`.** The decrement sits in the loop test's branch
  delay slot, so it happens on the way out as well as on every iteration. `FILE-8`'s
  caller then overwrites the field with the byte count in blocks, so the `-1` is only
  visible to something that inspects the block during the call — but a zero-length write
  leaves it there.
- **The return is the original length regardless**, including for the characters
  `transmit` gave up on.

### Neither

```
ioabort("tty(s2681) bad function", direction)
```

`ioabort` (`RING-8`) formats two strings, and the second argument here is the direction —
an integer of `3` or more, formatted as `%s`. The reference reads a string from address
`3`. `HEAP-0`: undefined behaviour, not an observable result.

The return value is whatever `ioabort` returned, which is `printf`'s character count.

## `ioctl(fcb, cmd, arg)`

| Command | Effect | Returns |
| --- | --- | --- |
| `0x6602` | drain the hardware into the ring, as `read` does | `0` |
| `0x7401` | `arg != 0` sets the ring's verbatim bit, `arg == 0` clears it | `0` |
| `0x7402` | reset both ring ends to the start of the data | `0` |
| `0x7403` | call this device's own `open` | `open`'s result |
| anything else | `fcb->error = 0x16` | `-1` |

- **`0x6602` is the one every `read` and `write` sends to every open descriptor**
  (`FILE-9`). Now it has a meaning: it is what lets a blocked reader on one channel keep
  the other channel's hardware drained. That answers half of the open question
  `docs/analysis/25` recorded against it.
- **`0x7401` is the `RING-3` verbatim bit**, and it is the only writer of that bit found
  anywhere. It does *not* touch `fcb->flags`, so `FILE-11`'s `0x6601` and this are
  unrelated despite both being called "the flag".
- **`0x7402` discards buffered input** by moving both ends, rather than by draining.
- **`0x7403` re-opens without closing**, which re-runs the whole channel setup and resets
  the rate to 9600.

## `receive(unit)` — the polled read, and the auto-baud

```
status = chan[1]
if (!(status & 0x01)) return 0                  # nothing waiting
if (status & 0x10):                             # overrun
    n = 0x270F
    while (status & 0x01 and --n > 0):
        spin(0x1E); discard the receive holding register; spin(0x1E)
    CR = 0x40                                   # reset error status
    return 0
if (status & 0xC0):                             # framing error or received break
    CR = 0x50; CR = 0x40
    baud[unit] = nextBaud(baud[unit])
    opened = 1
    setBaud(unit)
    printf(" \n\n%s baud rate set to %d\n\n", "s2681(0)" or "s2681(1)", baud[unit])
    return 0
c = chan[3]
spin(0x1E)
return c | 0x100
```

- **`| 0x100` is how "no character" is distinguished from a character of `0x00`.** The
  caller passes the whole value to `_cdevinput`, which truncates to eight bits
  (`RING-6`), so the marker costs nothing.
- **An overrun throws away everything the receiver holds** and reports nothing.
- **A BREAK changes the baud rate.** This is the terminal-side auto-baud convention: hold
  the line low, the receiver sees a framing error, and the driver steps to the next rate.
  It prints as it goes, through the console it is in the middle of reconfiguring.
- **The step is downwards, and it wraps.**

| From | To |
| --- | --- |
| 19200 | 9600 |
| 9600 | 4800 |
| 4800 | 2400 |
| 2400 | 1200 |
| 1200 | 300 |
| 300 | 110 |
| anything else, 110 included | 19200 |

  600, 1800 and everything below 110 are reachable by `baudCode` and not by `nextBaud` —
  the search table is a six-entry subset, and `110` is stored one word *before* the first
  key so that `300` can step to it.

## `transmit(c, unit)` — the polled write

```
while (ring->flags & 0x02) _cdevscan()          # stopped by XOFF: block, no timeout
n = 0x3E7
while (n > 0 and !(status & 0x04)): _cdevscan(); n--
if (n <= 0) return                              # give up; the character is LOST
spin(0x1E)
chan[3] = c
spin(0x1E)
```

- **An XOFF blocks the transmitter indefinitely**, and the only thing that can clear it is
  an XON arriving through `_cdevinput` — which only runs inside `_cdevscan`, which this
  loop is calling. That is why the wait is a `_cdevscan` spin and not an empty one.
- **The transmitter-ready wait does give up**, after 999 polls, and drops the character
  with no report. So a console with nothing on the other end costs 999 `_cdevscan` rounds
  per character and then continues — it does not hang.
- **`_cdevscan` inside the transmit path means writing polls the receiver.** A `write`
  can therefore change the baud rate, through `receive`'s BREAK branch, in the middle of
  the string it is printing.

## The driver's variables

| Name | Written by | Read by |
| --- | --- | --- |
| `duart[2]` | `init` | `open`, `setBaud`, `receive`, `transmit` |
| `baud[2]` | `open`, `receive` | `setBaud`, `receive` |
| `ring[2]` | `init`, `setBaud`, `ioctl` | `transfer`, `ioctl` |
| `opened` | `init`, `open`, `receive` | **nothing** |

`opened` is set to `1` on `open` and on an auto-baud, cleared by `init`, and read by
nothing in either image. Recorded, not guessed at.

## What this leaves

Settled: the part, the register programming, both data paths, all four `ioctl` commands,
the baud tables, the auto-baud, and what `mode` bit `0x02` and `ioctl 0x6602` are for.

Not settled:

- `opened`, above.
- Why `open` and `setBaud` post at all, and why unit 1 posts `0x0B` twice.
- What is on the other end. The output port bit, the RxRTS in `MR1` and the `110`-baud
  special case all suggest a real terminal on a development unit.
- `A0(B2h)`, still, through `ioabort`.
