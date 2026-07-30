# Specification: The Serial Console

Derived from `docs/analysis/30-serial-console.md`. `A0(98h)` and the driver behind it.

The first device that does anything. `CON-2`'s console exists so that `open("tty00:")`
resolves; this one moves characters. It supersedes `CON-1`'s "out of scope" and
`CON-4a`'s treatment of selector `1` as unrecognised.

`docs/spec/26-console-ring.md` is its kernel half and a prerequisite: `read` pops from a
ring and the input path pushes into one.

## SIO-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(98h)` | `AddConsoleDevice` | `void ()` |

Everything else in this group is reached through the descriptor, not through a table.

## SIO-2: The part

An **SCN2681 DUART in the Expansion 2 window at `0x1F802020`**, not the `0x1F801050`
serial port. Two channels `0x08` apart, byte accesses throughout.

| Offset | Read | Write |
| --- | --- | --- |
| `+0x00` | mode | MR1, then MR2 |
| `+0x01` | status | clock select |
| `+0x02` | — | command |
| `+0x03` | receive holding | transmit holding |
| `+0x04` | — | auxiliary control |
| `+0x05` | — | interrupt mask |
| `+0x0D` | — | output port configuration |
| `+0x0E` | — | set output port bits |

Status bits used: `0x01` receiver ready, `0x04` transmitter ready, `0x10` overrun,
`0x40` framing error, `0x80` received break.

Command values used: `0x05` enable both, `0x0A` disable both, `0x10` reset the mode
pointer, `0x20` reset the receiver, `0x30` reset the transmitter, `0x40` reset error
status, `0x50` reset break change.

### SIO-2a: Every register write is followed by a bus delay

The reference spends four uncached word stores after every register **write**. Reproduced:
it is recovery time for a slow peripheral, and a peripheral that needs it does not stop
needing it because the code looks tidier without.

Reads are not delayed — status is read back to back in every spin loop here. The receive
holding register is the exception, and what follows it is one of the counted waits below
rather than the four stores.

The counted waits — countdowns of `0x1E`, `0x12C`, `0x7530` — are separate and are stated
where they occur.

### SIO-2b: The base pointers are computed, not cached

The reference stores each channel's base address in a variable at `init` and indexes that
variable everywhere. Ours computes `base + unit * 8 + register`. The variable is
driver-private and never published, so the difference is unobservable — and computing it
keeps the register access in one accessor that `tests/` can substitute.

## SIO-3: The descriptor

| Field | Value |
| --- | --- |
| `name` | `"tty"` |
| `flags` | `0x03` |
| `block_size` | `1` |
| `description` | `"CONSOLE"` |
| `init` | `SIO-4` |
| `open` | `SIO-5` |
| `transfer` | `SIO-7` |
| `ioctl` | `SIO-8` |
| every other entry point | `CON-2`'s do-nothing routine |

### SIO-3a: The same name as the dummy console, and a different answer from `isatty`

Both register as `"tty"`, which is what makes `C0(1Bh)`'s `RemoveDevice` swap one for the
other and what makes them mutually exclusive (`CON-4`). But the flag words differ: `0x03`
here sets `kPsxDeviceTty`, so `isatty(stdout)` is **true** on this console and false on
`CON-2a`'s.

### SIO-3b: No `kPsxDeviceDirect`, so everything goes through `transfer`

`read` and `write` hold the stub. `FILE-8`'s indirect path is the only one this device
uses.

### SIO-3c: `close` does nothing

Closing the console neither drains the transmitter nor touches the hardware. Only the
descriptor is freed — and `FILE-10` frees it even on a failure.

## SIO-4: `init()`

Called once, by `AddDevice` (`DEV-4`), and it configures **both** channels.

```
auxiliary control = 0x80                 # baud rate set 2
output port configuration = 0
interrupt mask = 0                       # and never written again
for each channel:
    command = 0x0A, 0x20, 0x30, 0x40, 0x50
reset both rings
opened = 0
```

### SIO-4a: The driver is polled

`interrupt mask = 0` and nothing ever unmasks. Every character in and out is a status
spin. This is why `SIO-7`'s blocking read calls `_cdevscan` rather than waiting on an
event, and it is why this group needs no interrupt node.

### SIO-4b: Baud set 2 is what makes `SIO-6`'s table mean anything

`0x80` in the auxiliary control register selects the second of the part's two rate sets.
The codes in `SIO-6` are only correct under it.

### SIO-4c: Our rings start valid; the reference's start null — deviation

The reference zeroes both ends here, so they point at address `0` until `setBaud` fixes
them at the first `open`. A `_circputc` before that would store through a null pointer —
on this machine, over the reset vector.

Not reproduced. `HEAP-0`: the effect is undefined behaviour, not an observable result, and
nothing in either image pushes into an unopened ring. Both ends are set to the start of
the data instead, which is what `setBaud` would have done.

## SIO-5: `open(fcb, name)`

```
post 0x0C
if (fcb->unit >= 2) { fcb->error = ENXIO; return -1 }
fcb->flags |= 0x1000
command = 0x0A, 0x20, 0x30, 0x40, 0x50, 0x05
baud[unit] = 9600
setBaud(unit)
opened = 1
return 0
```

### SIO-5a: Two units, and the name is ignored

`tty00:` and `tty01:` are the two channels. Only the unit `FILE-4a`'s resolver stored in
the control block is read; the name itself is not looked at.

### SIO-5b: The device sets the open bit

`fcb->flags |= 0x1000` happens here, not in `open` (`FILE-5`). The rest of the word is the
caller's `mode`, untouched.

### SIO-5c: 9600 baud, and no way to ask for anything else

There is no `ioctl` to set a rate. The only routes to another rate are a BREAK
(`SIO-9b`) and re-opening, which returns to 9600.

### SIO-5d: `ENXIO`, a fifth errno

`6` for a unit above `1`, which is the same value `C0(14h)` writes for an unsupported
operation. Added to the four `FD-6` already names.

## SIO-6: `setBaud(unit)` and the rate tables

```
code = baudCode(baud[unit])
if (code < 0) return                          # the hardware is left alone
clock select = code | (code << 4)             # one divisor for both directions
command = 0x10                                # point at MR1
MR1 = 0x93                                    # 8 data bits, no parity, RxRTS
MR2 = (baud[unit] == 110) ? 0x0F : 0x07       # 2 stop bits at 110, otherwise 1
set output port bits = 1
post 0x0A + unit
spin(0x7530)
if (status & 0x01):                           # flush what arrived during the change
    repeat up to 0x3E7 times:
        spin(0x12C); discard the receive holding register
    until (status & 0x01) == 0
command = 0x50, 0x40
reset the ring
post 0x0B
```

| Baud | Code |     | Baud | Code |
| --- | --- | --- | --- | --- |
| 75 | `0` | | 1200 | `6` |
| 110 | `1` | | 1800 | `A` |
| 134 | `2` | | 2400 | `8` |
| 150 | `3` | | 4800 | `9` |
| 300 | `4` | | 9600 | `B` |
| 600 | `5` | | 19200 | `C` |

Anything else gives `-1`.

### SIO-6a: An unknown rate is not an error

`setBaud` returns having touched nothing and reported nothing, leaving the channel at
whatever it was. Only `SIO-9b` can produce a rate that is not in the table, and it
cannot: its own table is a subset of this one.

### SIO-6b: The output port write is not per channel

It goes to the DUART's own `+0x0E`, at the base, whichever unit is being configured.

### SIO-6c: The POST codes are reproduced, collision included

`0x0C` at `open`, `0x0A + unit` in `setBaud`, and `0x0B` at the end of `setBaud`. So unit
1 posts `0x0B` twice and the two stages cannot be told apart. Observable on a development
unit's display, so `HEAP-0` keeps it. `0x0A`-`0x0C` sit between this project's boot block
(`0x01`-`0x06`) and its self-test block (`0xE0`-`0xEF`), so nothing of ours collides.

### SIO-6d: A rate change discards buffered input

Both the receiver's flush loop and the ring reset happen here. Whatever a caller had not
yet read is gone.

## SIO-7: `transfer(fcb, direction)`

`FILE-8` dispatches everything here (`SIO-3b`).

### Reading

```
remaining = fcb->length
while (remaining != 0):
    while ((c = receive(unit)) != 0) _cdevinput(ring, c)
    if (!(fcb->flags & 0x04)):
        while (ring is empty) _cdevscan()
    if (ring is empty): return original length - fcb->length
    *fcb->buffer++ = _circgetc(ring)
    fcb->length--
return original length
```

#### SIO-7a: Input reaches the ring through the line discipline

The drain calls `_cdevinput` (`RING-6`), not `_circputc`, so XON/XOFF and the Ctrl-C test
apply to everything that arrives — not only to what a reader asks for. A character
arriving while a reader is blocked is processed by the same rules.

#### SIO-7b: `mode` bit `0x04` is the non-blocking bit

Without it the read spins in `_cdevscan` with no timeout. With it, an empty ring returns
the count transferred so far, which is the only path that reports a partial result — a
blocking read always returns the full count, and a zero-length read returns zero.

### Writing

```
if (!(fcb->flags & 0x02)) -> SIO-7e
remaining = fcb->length
fcb->length = remaining - 1                   # ALWAYS, including when remaining == 0
while (remaining != 0):
    transmit(*fcb->buffer++, unit)
    remaining = fcb->length
    fcb->length = remaining - 1               # ALWAYS
return original length
```

#### SIO-7c: `mode` bit `0x02` is the writable bit

A descriptor opened without it does not write; it takes `SIO-7e`. `stdout`'s mode is `2`
and `stdin`'s is `1` (`CON-5`), so writing to `stdin` on this console is a diagnosed
failure.

This is the first evidence anywhere of what `open`'s `mode` bits mean, and it is only half
an answer: bit `0x01` is still tested by nothing. `CON-5b` stays open.

#### SIO-7d: The length ends at `-1`

The decrement happens on the way out of the loop as well as inside it, so a completed
write leaves `fcb->length` at `-1` and a zero-length write sets it to `-1` having written
nothing. `FILE-8` then overwrites the field with its own block count, so only something
inspecting the control block mid-call sees it — which a device entry point on another
descriptor can, through `SIO-8`'s `0x6602`.

Reproduced. It is an observable field, not undefined behaviour.

#### SIO-7e: Any other direction aborts

```
ioabort("tty(s2681) bad function", direction)
```

The second argument is the direction formatted as `%s`, which in the reference reads a
string from address `3`. `HEAP-0`: ours passes `""`, as `RING-5c` does.

The **return value is unestablished**. `ioabort` ends in `A0(B2h)` (`RING-8a`) and returns
whatever that left behind, so what `read` or `write` reports for a bad direction depends
on an unread function. Ours returns `0`, recorded here rather than presented as
reproduced.

### SIO-7f: The unit is not bounds-checked

`transfer` and `ioctl` both index the two-channel state with `fcb->unit` and neither
checks it, as the reference does not. Only `SIO-5` produces a control block that reaches
either, and it rejects every unit above `1`, so the path is unreachable from `FILE-8`.
Left unchecked: adding one would mean inventing a result for a case the reference does
not have.

## SIO-8: `ioctl(fcb, cmd, arg)`

| Command | Effect | Returns |
| --- | --- | --- |
| `0x6602` | drain the hardware into the ring | `0` |
| `0x7401` | `arg != 0` sets the ring's verbatim bit (`RING-3`), `arg == 0` clears it | `0` |
| `0x7402` | reset both ring ends to the start of the data | `0` |
| `0x7403` | call this device's own `open` | `open`'s result |
| anything else | `fcb->error = EINVAL` | `-1` |

### SIO-8a: `0x6602` finally has a meaning

`FILE-9` sends it to every open descriptor before every `read` and every `write`, and
`docs/analysis/25` could not say why. It is the polled driver's "service your hardware":
it is what keeps one channel drained while a reader blocks on the other, and what lets
`transmit`'s wait loop see an XON arrive.

### SIO-8b: `0x7401` is not `FILE-11`'s flag

`0x7401` writes the *ring's* flag word; `FILE-11`'s `0x6601` writes the *control
block's*. They share the word "flag" and nothing else.

### SIO-8c: `0x7403` re-opens without closing

It re-runs the whole channel setup, which resets the rate to 9600 (`SIO-5c`) and discards
buffered input (`SIO-6d`).

## SIO-9: `receive(unit)`

```
status = read status
if (!(status & 0x01)) return 0
if (status & 0x10): -> SIO-9a
if (status & 0xC0): -> SIO-9b
c = read the receive holding register
spin(0x1E)
return c | 0x100
```

### SIO-9: The `0x100` marker

`0` means "nothing waiting", so a received `0x00` needs to be distinguishable from it. The
caller passes the whole value to `_cdevinput`, which truncates to eight bits (`RING-6`),
so the marker costs nothing and must not be masked off before the call.

### SIO-9a: An overrun discards everything held

Up to `0x270F` reads of the receive holding register, `spin(0x1E)` on each side, then
`command = 0x40`. Returns `0`. Nothing is reported to the caller and nothing is stored.

### SIO-9b: A BREAK steps the baud rate down

Framing error (`0x40`) or received break (`0x80`):

```
command = 0x50, 0x40
baud[unit] = nextBaud(baud[unit])
opened = 1
setBaud(unit)
printf(" \n\n%s baud rate set to %d\n\n", "s2681(0)" or "s2681(1)", baud[unit])
return 0
```

| From | To |     | From | To |
| --- | --- | --- | --- | --- |
| 19200 | 9600 | | 1200 | 300 |
| 9600 | 4800 | | 300 | 110 |
| 4800 | 2400 | | 110 | 19200 |
| 2400 | 1200 | | anything else | 19200 |

The terminal-side auto-baud convention: hold the line low until the rate matches. 600,
1800 and everything below 110 are reachable through `SIO-6` and not through this table.

Note what it does in the middle of the sequence: it reconfigures the channel and then
prints through the console it has just reconfigured, and `printf` reaches `write`, which
reaches `SIO-7`'s writing path, which calls `transmit`, which calls `_cdevscan`, which
can re-enter `receive`. Reproduced as the reference has it. That the recursion terminates
is an **inference**, not something established here: the `command = 0x40` above should
have cleared the error bits before `printf` runs, so the inner `receive` should not take
this branch again. Nothing in the image proves it, and a part that behaved otherwise
would recurse until the stack ran out.

## SIO-10: `transmit(c, unit)`

```
while (ring->flags & 0x02) _cdevscan()       # stopped by XOFF, no timeout
n = 0x3E7
while (n > 0 and !(status & 0x04)): _cdevscan(); n--
if (n <= 0) return                           # give up; the character is LOST
spin(0x1E)
write the transmit holding register
spin(0x1E)
```

### SIO-10a: An XOFF blocks the transmitter indefinitely

The only thing that clears it is an XON arriving through `_cdevinput`, which only runs
inside `_cdevscan` — which is what this loop calls. An empty spin here would deadlock.

### SIO-10b: The transmitter-ready wait gives up

After 999 polls the character is dropped with no report. So a console with nothing on the
other end costs 999 `_cdevscan` rounds per character and then carries on. It does not
hang, and that bound is what makes the driver safe to install on hardware that is not
there.

### SIO-10c: Writing polls the receiver

`_cdevscan` inside the transmit path means a `write` can take `SIO-9b` and change the
baud rate in the middle of the string it is printing.

## SIO-11: `opened`

Set by `SIO-5` and `SIO-9b`, cleared by `SIO-4`, and read by nothing in either reference
image. Kept, as `CON-6b` keeps the console selector: a variable that is written and never
read is cheaper to carry than to rediscover.

## SIO-12: `C0(1Bh)` selector `1` now installs it

`CON-4a` treated `kPsxConsoleSerial` as unrecognised because there was nothing to
install. There is now, and the switch gains its second case. An unrecognised selector
still means every value above `1`.

`C0(12h)` is unchanged: it threads its argument through, so a machine can boot with
either console (`CON-6`).

## SIO-13: Target-only in two places

`PSX_ROM_UNIT`: `A0(98h)` is an A-function and so is every routine its descriptor points
at, so the whole driver is ROM-resident and none of it may be mixed with a B- or
C-function (`SYS-11a`).

Two accessors sit behind that (`SYS-11b`):

- **The DUART**, as one read and two writes plus the spin — `SIO-2a`, `SIO-2b`. Every
  register sequence in this specification goes through them, so `tests/` substitutes a
  fake part and the sequences themselves are host-verified. That is deliberate: nothing
  emulates this DUART, so this is the only layer that can check them at all.
- **The `C0` vector calls.** `_cdevinput`, `_cdevscan`, `_circgetc` and `_ioabort` are all
  in the relocated kernel, and a `jal` cannot cross (`SYS-11`). The reference answers with
  thunks at `0xBFC0DBB0`-`0xBFC0DBE0`; ours takes the same route through the same vector,
  as `CON-3` and `PRN-11` already do.

`printf` needs no thunk — it is `A0(3Fh)` and ROM-resident, so `SIO-9b` calls it directly.

### SIO-13a: The self-test installs it and opens it, and cannot write

`SELF-1`'s chain runs on an emulator with no DUART at `0x1F802020`, and the emulator maps
that window as **plain memory** — measured, not assumed. Writes stick and reads return
them, so once `SIO-6` has written the clock select, the status register at the same
address reads back that value: `0xBB` at 9600 baud, which has both the receiver-ready and
the overrun bits set.

What that allows and what it does not:

- **Installing and opening work**, and are a step. `C0(1Bh)` selector `1` reaches
  `A0(98h)` through the vector, both `open`s run the whole channel setup on a CPU, and
  `FILE-8` dispatches into a real entry point with a real signature. `SIO-6`'s flush loop
  runs to its `0x3E7` bound each time, which is bounded and fast.
- **Writing does not.** Every poll of `SIO-10b`'s 999 reaches `SIO-9a`'s drain through
  `_cdevscan`, and that runs to its own `0x270F` bound. The step deliberately stops
  short of a write, and says why.
- **Reading cannot**, on any machine without a terminal: `SIO-7b`'s blocking path spins
  until a character arrives, which is the behaviour and not a defect.

So `SIO-4`'s register sequence, `SIO-9`, `SIO-10` and `SIO-7`'s data paths are verified
against `tests/`'s fake part and by nothing else. That is a **known gap**, recorded in
`docs/project-state.md`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SIO-1 | `A0(98h)` installs the descriptor; nothing else is a slot. |
| SIO-2 | An SCN2681 DUART at `0x1F802020`, two channels, byte access. |
| SIO-2a | A bus delay after every register write and receive read. |
| SIO-2b | Base addresses are computed, not cached — unobservable. |
| SIO-3 | The descriptor, `0x03` and four real entry points. |
| SIO-3a | The same name as the dummy console, and `isatty` says yes. |
| SIO-3b | No direct path; everything goes through `transfer`. |
| SIO-3c | `close` does nothing at all. |
| SIO-4 | `init` configures both channels. |
| SIO-4a | Polled, never interrupt-driven. |
| SIO-4b | Baud set 2. |
| SIO-4c | Our rings start valid; the reference's start null. Deviation. |
| SIO-5 | `open` resets the channel and enables it. |
| SIO-5a | Two units; the name is ignored. |
| SIO-5b | The device sets the `0x1000` open bit. |
| SIO-5c | 9600, with no way to ask for another rate. |
| SIO-5d | `ENXIO` for a unit above 1. |
| SIO-6 | `setBaud` and the twelve-rate table. |
| SIO-6a | An unknown rate silently leaves the hardware alone. |
| SIO-6b | The output port write is shared, not per channel. |
| SIO-6c | The POST codes are reproduced, unit 1's collision included. |
| SIO-6d | A rate change discards buffered input. |
| SIO-7 | `transfer` is both data paths. |
| SIO-7a | Input arrives through the line discipline. |
| SIO-7b | `mode` bit `0x04` is non-blocking. |
| SIO-7c | `mode` bit `0x02` is writable; bit `0x01` is still unread. |
| SIO-7d | A write leaves the length at `-1`. |
| SIO-7e | Any other direction aborts; the result is unestablished. |
| SIO-7f | The unit is not bounds-checked, and cannot be reached out of range. |
| SIO-8 | Four `ioctl` commands and an `EINVAL` default. |
| SIO-8a | `0x6602` is "service your hardware". |
| SIO-8b | `0x7401` is the ring's flag, not the control block's. |
| SIO-8c | `0x7403` re-opens without closing. |
| SIO-9 | `receive` marks a character with `0x100`. |
| SIO-9a | An overrun discards everything held. |
| SIO-9b | A BREAK steps the rate down through a six-entry cycle. |
| SIO-10 | `transmit` waits for the transmitter. |
| SIO-10a | An XOFF blocks it indefinitely, by design. |
| SIO-10b | The ready wait gives up after 999 polls and loses the character. |
| SIO-10c | Writing polls the receiver, so a write can change the rate. |
| SIO-11 | `opened` is written and never read. |
| SIO-12 | `C0(1Bh)` selector `1` installs this console. |
| SIO-13 | ROM-resident, with the DUART and the `C0` calls behind accessors. |
| SIO-13a | The self-test installs and opens it; writing and reading need a part. |
