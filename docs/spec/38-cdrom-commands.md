# Specification: The CD-ROM's Command Interface

Derived from [`docs/analysis/45-cdrom-commands.md`](../analysis/45-cdrom-commands.md),
[`46-cdrom-int3-and-tokens.md`](../analysis/46-cdrom-int3-and-tokens.md) and
[`47-cdrom-state-functions.md`](../analysis/47-cdrom-state-functions.md). Group 2 of the
three `docs/analysis/43-cdrom-survey.md` names, and both of its halves at once — the tokens
are written by the entry points and consumed by the interrupt handlers, so a specification
for either alone would have to invent the other's meanings (`FIO-7d`).

Group 1 (`docs/spec/37-cdrom-interrupts.md`) owns every register access and the five-way
dispatch. This group owns what the five causes do, and it fills `CDI-9`'s stub.

## CDC-1: Six slots

| Slot | Name here | What |
| --- | --- | --- |
| `A0(78h)` | `psxCdAsyncSeek` | `SetLoc`, then a seek — the only preempting command |
| `A0(7Ch)` | `psxCdAsyncGetStatus` | one status byte |
| `A0(7Eh)` | `psxCdAsyncRead` | `SetMode`, then a read of `n` sectors |
| `A0(81h)` | `psxCdAsyncSetMode` | `SetMode` alone |
| `A0(94h)` | `psxCdGetLastError` | the two bytes `INT5` last recorded |
| `A0(95h)` | `psxCdInitDriver` | the whole driver's init, and the only synchronous call |

The five interrupt causes `CDI-9` stubs become `psxCdOnDataReady`, `psxCdOnComplete`,
`psxCdOnAcknowledge`, `psxCdOnDataEnd` and `psxCdOnError` for causes `1`-`5`. They are not
published, so they are not slots; `psxCdOnInterrupt` dispatches to them.

## CDC-2: One command at a time, named by a token

`0xA0009154` in the reference. `0xFFFF` is idle, and it holds one of:

| Token | Meaning |
| --- | --- |
| `0xFFFF` | idle |
| `0x01`, `0x0E`, `0x13`, `0x14`, `0x15`, `0x16` | that command byte is outstanding |
| `0xF2` | a seek: `SetLoc` issued, the seek itself to follow |
| `0xFE`, `0xEE` | a read: `SetMode` issued, the read to follow |
| `0xF6`, `0xFB` | a read the driver is transferring (`06h`, `1Bh`) |
| `0xE6`, `0xEB` | a read the caller is transferring (`06h`, `1Bh`) |
| `0xFFF` | the `Pause` that ends a read |
| `0xF14` | the first step of the TOC walk |
| `0xCCC` | the init |
| `0xDDD` | the re-init |

**The token is not a command number**, even where it looks like one. What makes `A0(7Eh)`'s
first command a read rather than a `SetMode` is the token `0xFE`, not the byte `0Eh` they
both send.

### CDC-2a: Two guards, and a refusal that records nothing

```
if (token != 0xFFFF) return 0                 # something else is running
...
if ((cd[Index] & 0x10) != 0x10) return 0      # PRMWRDY -- the parameter FIFO is writable
```

Both answer `0`, so **a caller cannot tell a refusal from a busy drive**, and nothing is
recorded either way. `A0(7Ch)` makes only the first check: `GetStat` writes no parameter.

### CDC-2b: The token is written before the command, except twice

Every entry point stores the destination, then the token, then the command byte, so an
interrupt arriving mid-issue finds a state that names itself. The re-init (`CDC-4b`) and
`INT5`'s retry (`CDC-11c`) do the opposite — command first, token second — and neither
checks `PRMWRDY`. Both run with interrupts off, so it is safe; it is reproduced because the
asymmetry is the reference's, not because it matters.

### CDC-2c: A one-deep stack of what a seek interrupted

`0xA0009158`, `0xFFFF` for empty. A seek that preempts a read pushes the read's token here
(`CDC-8`); five of the sequence helpers pop it back into the token word when they finish
(`CDC-12c`). **Nothing re-issues the read's command**, so what is restored is the driver's
belief that a read is running, not the read.

## CDC-3: The state this group owns

Named rather than addressed, since ours is a translation unit and not a fixed block. The
reference's addresses are in `47` §1.

| Name | What |
| --- | --- |
| `g_token` | `CDC-2` |
| `g_savedToken` | `CDC-2c` |
| `g_preemptible` | set by `INT3`, tested by the seek (`CDC-8`) |
| `g_statusDest` | `A0(7Ch)`'s one-byte destination |
| `g_sectorsToStart`, `g_sectorsLeft` | `CDC-7`; the second is `CDI-5`'s |
| `g_readDest`, `g_readDestInFlight` | the next sector's destination, and the one being moved |
| `g_mode`, `g_wordsPerSector` | `CDC-7` |
| `g_error[2]` | `A0(94h)`'s pair |
| `g_reinitTried` | `CDC-11c`'s one-shot flag |
| `g_initState` | `CDC-4a`: `0` pending, `1` succeeded, `2` failed |
| `g_initSpare` | zeroed by the init, read by nothing |
| `g_paramDest`, `g_locDest`, `g_tocBuf`, `g_testDest`, `g_idDest`, `g_idErrDest` | the six destinations nothing in the image writes (`CDC-15`) |
| `g_firstTrack`, `g_lastTrack`, `g_trackCursor` | the TOC walk's |
| `g_report[8]` | the CD-DA report buffer |

Two of these are dead in the reference and kept anyway: `g_readDestInFlight` is written by
`CDC-12b` and read nowhere, and `g_initSpare` (`0xA00091CC`) is zeroed by the init and
touched by nothing else in the image. A variable that exists and is dead is a fact about the
driver; dropping either would make the implementation say something the reference does not,
and both are one word.

## CDC-4: `A0(95h)` — the init

```
psxCdInitDriver():
    g_initState = 0; g_reinitTried = 0; g_initSpare = 0
    psxRomEnterCriticalSection()
    I_MASK &= ~0x04; I_MASK &= ~0x08
    I_STAT = ~0x04;  I_STAT = ~0x08
    psxSetCdIrqAutoAck(1, 1); psxSetCdIrqAutoAck(0, 1)
    DPCR = 0x9099
    DICR = (DICR & 0x00FFFFFF) | 0x88000000
    g_savedToken = 0xFFFF
    g_token = 0xCCC
    g_dmaBusy = 0; g_preemptible = 0        # CDI-5's, which this is the other writer of
    cd[Index] = 1; cd[Reg3] = 0x1F; settle()        # clear every pending cause
    psxCdEnableIrqs()                               # CDI-7: enable every cause
    I_STAT = ~0x04
    I_MASK |= 0x04; I_MASK |= 0x08
    psxRomExitCriticalSection()
    cd[Index] = 0; cd[Reg1] = 0x0A                  # Init
    for (n = 30000; ; --n):
        if (g_initState == 1) return 1
        if (n == 0) return 0
        if (g_initState == 2) return 0
```

- **This is what turns `CDI-6`'s auto-acknowledge flags on**, both of them, before any
  interrupt can arrive. Nothing else in the image calls `psxSetCdIrqAutoAck`.
- **`0x1F` twice, one byte apart, opposite meanings.** Index `1`'s `cd[Reg3]` is the flag
  register and `0x1F` clears every pending cause; index `1`'s `cd[Reg2]` is the enable
  register and `0x1F` enables every cause (`CDI-7`). Clear then enable, in that order.
- **The setup runs with interrupts disabled and the poll with them enabled**, which is the
  only order that can work: the poll waits for a variable only `INT2` writes, so an init
  that spun inside a critical section could never finish. `45` §3 recorded the two calls the
  other way round; `47` §7 has the correction and how it was found.
- **The timeout is checked between the two state tests**, so a failure landing on the last
  iteration is reported as a timeout. Both answer `0`.
- `DPCR = 0x9099` is written whole, not or-ed, so it disables every DMA channel it does not
  name.

### CDC-4a: The completion state, and a failed init that cannot be retried

`g_initState` is written by exactly two places: `INT2` writes `1` for token `0xCCC`
(`CDC-11b`) and `INT5` writes `2` (`CDC-11c`). **`INT5`'s arm leaves the token at `0xCCC`.**

So a failed init leaves every entry point's `CDC-2a` guard refusing forever, including a
second `A0(95h)`, and nothing in the image clears it. Reproduced, and stated here rather
than repaired: the recovery a caller would want does not exist in the reference, and
inventing one would make our driver answer a question the reference refuses.

**The init reports by variable and not by event.** Every other completion delivers
something; this one does not, so an init that runs while a client is watching class
`0xF0000003` produces no event at all.

### CDC-4c: The poll is an order of magnitude shorter than the command it waits for

Measured on a real drive (`docs/emulator-harness.md` §5b): an `Init` acknowledges with
`INT3` almost at once and completes with `INT2` roughly **240000** iterations of a
four-instruction spin later. `A0(95h)` polls **30000** times.

So **`A0(95h)` reports failure on a drive that is working**, and the init then completes
anyway a few tens of milliseconds afterwards — `INT2` writes the state whenever it arrives,
and nothing in `CDC-11b`'s arm cares that the caller has stopped looking. Reproduced
exactly, because the count and the loop are observable and the consequence is a return
value rather than undefined behaviour.

It has a practical consequence worth stating: **a caller cannot use `A0(95h)`'s answer to
decide whether the drive is usable.** What it can use is the next command it issues — the
token is idle only once the init has completed, so the first `A0(7Ch)` that is accepted is
the first proof. That is what `CDC-17`'s self-test step does.

### CDC-4b: The re-init sender

```
psxCdSendReinit():
    g_reinitTried = 1
    g_error[0] = 1; g_error[1] = 0x80
    g_savedToken = 0xFFFF
    g_token = 0xDDD
    cd[Index] = 0; cd[Reg1] = 0x0A
```

Reached from `INT5`'s first error (`CDC-11c`) and from the three `PRMWRDY` failures inside
the TOC walk (`CDC-12d`). It seeds `A0(94h)`'s pair with `1`/`0x80` so that "the parameter
FIFO was not writable" has an error code, and it makes no `PRMWRDY` check of its own.

## CDC-5: `A0(7Ch)` — `GetStat`

```
psxCdAsyncGetStatus(dest):
    if (g_token != 0xFFFF) return 0
    undeliverAll()                                  # CDC-9
    g_statusDest = dest
    cd[Index] = 0
    g_token = 0x01
    cd[Reg1] = 0x01
    return 1
```

The one byte arrives on `INT3` (`CDC-11a`), which stores it through `g_statusDest` and
delivers `0x20`.

## CDC-6: `A0(81h)` — `SetMode`

```
psxCdAsyncSetMode(mode):
    if (g_token != 0xFFFF) return 0
    undeliverAll()
    g_mode = mode                                   # before the FIFO check
    if ((cd[Index] & 0x10) != 0x10) return 0
    cd[Index] = 0
    cd[Reg2] = mode & 0xFF
    g_token = 0x0E
    cd[Reg1] = 0x0E
    return 1
```

**The mode is recorded before the check that can refuse the command**, so a refused
`SetMode` leaves the driver believing the drive is in a mode it never reached — and
`CDC-7`'s read then chooses its command from that belief.

## CDC-7: `A0(7Eh)` — the read, which begins with a `SetMode`

```
psxCdAsyncRead(count, dest, mode):
    if (g_token != 0xFFFF) return 0
    if (count <= 0) return 0
    undeliverAll()
    g_sectorsLeft = count                           # CDI-5 counts this one down
    g_sectorsToStart = count                        # INT1 counts this one down
    g_readDest = dest
    g_mode = mode
    g_preemptible = 0
    if      (mode & 0x10) g_wordsPerSector = 0x246  # 2328 bytes
    else if (mode & 0x20) g_wordsPerSector = 0x249  # 2340 bytes
    else                  g_wordsPerSector = 0x200  # 2048 bytes
    if ((cd[Index] & 0x10) != 0x10) return 0
    cd[Index] = 0
    cd[Reg2] = mode & 0xFF
    g_token = 0xFE
    cd[Reg1] = 0x0E                                 # SetMode, not a read
    return 1
```

- **Two counts of the same thing.** `g_sectorsToStart` gates whether `INT1` starts a DMA;
  `g_sectorsLeft` is `CDI-5`'s and reaches zero when the last DMA *finishes*. Both are set
  here and they are decremented by different interrupts.
- **`g_preemptible` is cleared here** and set again by `INT3`, which is the window
  `CDC-8`'s seek is forbidden in.
- Only the mode's low byte reaches the drive; bit `0x100` is the driver's own (`CDC-12a`).

## CDC-8: `A0(78h)` — the seek, and the only preemption in the subsystem

```
psxCdAsyncSeek(loc):
    if (g_token == 0xE6 || g_token == 0xEB):
        if (g_preemptible == 0) return 0
    else if (g_token != 0xFFFF) return 0
    if ((cd[Index] & 0x10) != 0x10) return 0
    undeliverFive()                                 # CDC-9 -- not the same set
    if (g_token == 0xE6 || g_token == 0xEB) g_savedToken = g_token
    cd[Index] = 0
    cd[Reg2] = loc[0]; cd[Reg2] = loc[1]; cd[Reg2] = loc[2]
    cd[Reg1] = 0x02                                 # SetLoc
    g_token = 0xF2
    return 1
```

**Only a caller-transferred read may be preempted** — `0xE6`/`0xEB` and not `0xF6`/`0xFB`.
A read the driver is DMAing for cannot be interrupted by a seek at all, which is consistent
with `CDC-9` keeping that read's two specs pending.

## CDC-9: Two undeliver sets, and the difference is deliberate

| Helper | Specs |
| --- | --- |
| `undeliverAll()` — `GetStat`, `SetMode`, the read | `0x40`, `0x10`, `0x20`, `0x80`, `0x8000`, `0x100`, `0x200` |
| `undeliverFive()` — the seek alone | `0x20`, `0x80`, `0x8000`, `0x100`, `0x200` |

**The seek keeps `0x10` and `0x40` pending.** `0x10` is a DMA that has finished (`CDI-5`)
and `0x40` is a sector the caller has not drained (`CDC-12b`) — both are transfers already
in flight, and a seek that preempts a read must not throw their completions away.

## CDC-10: `A0(94h)` — the error pair

```
psxCdGetLastError(byte* a, byte* b):
    *a = g_error[0]
    *b = g_error[1]
```

No return value and no bounds anything. The pair is written by `INT5` before it dispatches
(`CDC-11c`) and seeded by `CDC-4b`, so **it reports the last error and not the last
command** — including an error that the driver then absorbed by re-initialising.

## CDC-11: The five causes

`psxCdOnInterrupt(cause)` replaces `CDI-9`'s stub with a five-way call. Each of the five
reads the response FIFO in a fixed pattern, and the pattern is part of the specification —
a handler that reads the wrong number of bytes leaves the FIFO misaligned for the next one.

### CDC-11a: `INT3` — the drive acknowledges

Tokens `0x10` and `0x11` are dispatched **before** any response byte is read; everything
else reads one byte first and dispatches on the token.

| Token | What |
| --- | --- |
| `0x01` | the byte through `g_statusDest`; idle; deliver `0x20` |
| `0x03`, `0x04`, `0x05` | `g_preemptible = 1`; deliver `0x20` |
| `0x0B`, `0x0C` | pop; deliver `0x20` |
| `0x0E`, `0x17` | idle; deliver `0x20` |
| `0x0F` | one byte through `g_paramDest`, three discarded; idle; deliver `0x20` |
| `0x10` | the first three of eight bytes through `g_locDest`; pop |
| `0x11` | the last three of eight through `g_locDest`; pop |
| `0x13`, `0x14`, `0xF14` | the TOC walk (`CDC-12d`) |
| `0x19` | `CDC-12e` |
| `0x50` | pop; deliver `0x20` |
| `0xE2`, `0xF2` | issue `16h`/`15h`; the token becomes that byte |
| `0xE6`, `0xEB`, `0xF6`, `0xFB` | `g_preemptible = 1` and nothing else |
| `0xEE`, `0xFE` | issue the read (`CDC-12a`) |
| `0x07`, `0x08`, `0x09`, `0x12`, `0x15`, `0x16`, `0x1A`, `0xCCC`, `0xDDD`, `0xFFF` | nothing at all |
| `0xFFFF` | deliver `0x200` |

**`g_preemptible` means "the drive has acknowledged, so the parameter FIFO is free
again"**, which is why `CDC-8`'s seek waits for it. `CDC-7` clears it as a read starts, and
that interval — command issued, drive not yet answered — is the one time a read may not be
interrupted.

### CDC-11b: `INT2` — a command completes

One response byte is read and discarded before anything is decided.

| Token | What |
| --- | --- |
| `0x12` | start the TOC walk (`CDC-12d`) |
| `0x08`, `0x09`, `0x15`, `0x16` | clear `g_savedToken` if it holds `0xE6`, `0xEB`, `3`, `4` or `5`; idle; deliver `0x20` |
| `0x1A` | four bytes through `g_idDest`; idle; deliver `0x20` |
| `0xCCC` | `g_initState = 1`; idle; **deliver nothing** |
| `0xDDD` | `g_reinitTried = 0`; idle; deliver `0x8000` |
| `0xFFFF` | deliver `0x200`, leaving the token alone |
| anything else | idle; deliver `0x20` |

- **A completed re-init is reported as `0x8000`**, the same spec every failure uses. A
  client cannot tell "the drive failed and has been reset" from "the drive failed".
- The `0x08`/`0x09`/`0x15`/`0x16` arm **discards** a remembered read rather than popping it,
  which is the opposite of `CDC-12c`. So a `Stop`, `Pause` or seek completing while a read
  is stacked throws the read away.

### CDC-11c: `INT5` — an error, and one re-init per episode

```
g_error[0] = cd[Reg1]; g_error[1] = cd[Reg1]        # unconditionally, before the dispatch

if (g_token == 0x1A):
    g_idErrDest[0] = g_error[0]; g_idErrDest[1] = g_error[1]
    g_idErrDest[2] = cd[Reg1];   g_idErrDest[3] = cd[Reg1]
    g_savedToken = 0xFFFF; g_token = 0xFFFF
    deliver 0x8000
else if (g_token == 0xCCC):
    g_initState = 2                                 # CDC-4a: the token is left set
else if (g_reinitTried != 0):
    g_reinitTried = 0
    g_savedToken = 0xFFFF; g_token = 0xFFFF
    deliver 0x8000
else:
    g_reinitTried = 1
    g_savedToken = 0xFFFF
    cd[Index] = 0; cd[Reg1] = 0x0A
    g_token = 0xDDD
```

**The driver absorbs one error silently.** The client sees nothing until the re-init
completes and then sees `0x8000` (`CDC-11b`); a second error before that reports `0x8000`
and gives up. Note this last arm sets the token *after* the command, unlike `CDC-4b`, which
sets it before — the two re-init paths do not agree with each other.

### CDC-11d: `INT1` — a sector is ready

One response byte is read first, unconditionally, so a data-ready interrupt always consumes
one byte whatever state the driver is in. Then, routing on the current token **and** on
`g_savedToken`, so data for a preempted read still reaches the read's own handler:

| Token or saved token | What |
| --- | --- |
| `0xF6`, `0xFB` | DMA the sector (`CDC-12b`) |
| `0xE6`, `0xEB` | deliver `0x40` and nothing else |
| `0x03`, `0x04`, `0x05` (current only) | eight bytes into `g_report`; deliver `0x40` |
| anything else | deliver `0x200` |

The reference tests `token == 0xFFFF` before the last arm and both sides of the test do the
same thing. Reproduced as a comment, not as a branch: the test decides nothing, and
`ABORT-3`'s lesson is about reading what code does, not about preserving its shape.

### CDC-11e: `INT4` — end of data, and a completion reported twice

Reads no response byte at all.

```
t = g_token
if (t or g_savedToken is 0xF6 or 0xFB):
    if (g_sectorsLeft > 0) deliver 0x80
    if (t is one of them) t = 0xFFFF else g_savedToken = 0xFFFF
if (t or g_savedToken is 0xE6 or 0xEB):
    g_token = t; deliver 0x80
    if (t is one of them) t = 0xFFFF else g_savedToken = 0xFFFF
if (t is 3, 4 or 5):
    g_token = t; deliver 0x80; g_token = 0xFFFF; return
g_token = t
deliver 0x200
```

**A read that ends here is reported twice** — `0x80`, then `0x200`, which `CDC-14` says
means "an interrupt arrived with nothing running". The second delivery is an artefact of
the handler clearing its own copy of the token before the last test reads it. It is an
observable result and not undefined behaviour, so `HEAP-0` says reproduce it; `DLV-2` is why
it is harmless, since the two are different specs and neither hides the other.

The `0xF6`/`0xFB` arm is gated on `g_sectorsLeft`, the *completed* count, so a read whose
DMAs have all landed says nothing on `0x80`. The `0xE6`/`0xEB` arm has no such gate.

## CDC-12: The sequences

### CDC-12a: A read is `SetMode`, then `06h` or `1Bh`

```
cd[Index] = 0
if (g_mode & 0x100) { g_token = (g_token == 0xFE) ? 0xFB : 0xEB; cd[Reg1] = 0x1B }
else                { g_token = (g_token == 0xFE) ? 0xF6 : 0xE6; cd[Reg1] = 0x06 }
```

Both digits of the token mean something: **the low digit is the command byte** (`6` for
`06h`, `B` for `1Bh`), chosen by mode bit `0x100` — which never reaches the drive, since
`CDC-7` sends only the low byte. **The high digit is which entry token started it**, and
`0xEE` is written by nothing in the image (`CDC-15`).

### CDC-12b: The DMA sector path

```
if (g_sectorsToStart <= 0):
    if (g_sectorsToStart == 0) g_sectorsToStart -= 1
    return
g_readDestInFlight = g_readDest
cd[Index] = 0; read it back
cd[Reg3] = 0; read it back                          # clear the data request
cd[Index] = 0
cd[Reg3] = 0x80                                     # ask for the sector
CD_DELAY  = 0x00020943                              # 0x1F801018
COM_DELAY = 0x0000132C                              # 0x1F801020
g_sectorsToStart -= 1
psxCdStartDma(g_readDest, g_wordsPerSector)         # CDC-13
g_readDest += g_wordsPerSector * 4
if (g_sectorsToStart == 0):
    cd[Index] = 0; g_token = 0xFFF; cd[Reg1] = 0x09 # Pause ends the read
```

- **A sector arriving past the count is dropped silently** — the count goes to `-1`, no DMA
  is started, nothing is reported, and every later sector takes the early return.
- **The two memory-controller delay registers are rewritten before every sector**, not once
  at init. They are the only hardware this subsystem touches outside `CDI-2`'s four, and
  they belong in the shim with the rest (`CDC-16`).
- The read ends by issuing `Pause` under token `0xFFF`, whose completion (`INT2`, default
  arm) is what finally reports `0x20`.

### CDC-12c: Popping the interrupted token

```
g_token = g_savedToken; g_savedToken = 0xFFFF; deliver 0x20
```

Used by tokens `0x0B`, `0x0C`, `0x50`, `0x10` and `0x11`. The first three do it unguarded
and the last two test `g_savedToken != 0xFFFF` first — which reaches the same place, because
the empty value and the idle value are the same word.

### CDC-12d: The TOC walk

Five commands, started by a `SetSession` (`0x12`) completing:

```
0x12 completes:  if PRMWRDY fails -> psxCdSendReinit(); else GetTD(0), token 0xF14
0xF14:           two bytes -> g_tocBuf[0..1]; GetTN, token 0x13
0x13:            g_firstTrack = bcd2dec(cd[Reg1]); g_lastTrack = bcd2dec(cd[Reg1])
                 if PRMWRDY fails -> g_trackCursor = g_firstTrack; psxCdSendReinit()
                 else GetTD(dec2bcd(g_firstTrack)), token 0x14; g_trackCursor = first + 1
0x14:            g_tocBuf[3 * (g_trackCursor - 1) + 0..1] = two bytes
                 if (g_trackCursor > g_lastTrack) { idle; deliver 0x20 }
                 else if PRMWRDY fails -> psxCdSendReinit()
                 else GetTD(dec2bcd(g_trackCursor)), token 0x14; g_trackCursor += 1
```

- **The entry stride is three bytes and two are written**; the third is never touched.
- **The offset is computed from the cursor's next value**, which is why it does not collide
  with `GetTD(0)`'s: the cursor already names the track after the one being answered, so
  track `T` lands at `3 * T` and the lead-out keeps offsets `0`-`2`.
- **A busy parameter FIFO mid-walk re-inits the drive** and abandons the walk with no
  report at all.

### CDC-12e: Token `0x19`'s length comes out of the caller's buffer

```
g_testDest[0] = response
n = (g_testDest[1] - 1) & 0xFF
for i in 0..n-1: g_testDest[2 + i] = cd[Reg1]
idle; deliver 0x20
```

The second byte of the caller's own buffer is **read, not written**: it is how many bytes
the caller expects, and it gets `n - 1` of them at offset `2`. A buffer that says `0` asks
for `0xFF`.

## CDC-13: Starting the DMA

```
psxCdStartDma(dest, words):
    DICR = (DICR & 0x00FFFFFF) | 0x00880000         # channel 3's enable and the master
    DPCR |= 0x8000
    DMA3_MADR = dest
    DMA3_BCR  = words | 0x00010000                  # one block
    DMA3_CHCR = 0x11000000                          # start, to RAM
```

Note it clears `DICR`'s flag byte on the way past, which is a second acknowledge path for
the bits `CDI-5` acknowledges.

## CDC-14: The seven specs

| Spec | Meaning | Producer |
| --- | --- | --- |
| `0x0010` | a transfer has finished | `CDI-5` |
| `0x0020` | a command has finished | `INT2`, `INT3` |
| `0x0040` | a sector or a report is ready and **the driver has not moved it** | `INT1` |
| `0x0080` | end of data | `INT4` |
| `0x0100` | — | **nothing anywhere** |
| `0x0200` | an interrupt arrived with nothing running | `INT1`, `INT2`, `INT3`, `INT4` |
| `0x8000` | an error, or a re-init that recovered from one | `INT2`, `INT5` |

The file system opens five of them (`43`), so `0x100` and `0x200` are delivered to nobody
the reference registers — the same shape as the memory card's fifth outcome (`PROTO-9`), and
`DIR-4f` is the reminder that a spec nobody opens still has to be delivered exactly.

## CDC-15: The arms this image cannot reach are implemented anyway

`47` §6: eighteen token values are written by nothing in the image, and six of the
destination pointers their handlers store through are written by nothing either. The TOC
walk, `SeekP`, `GetID`, `GetParam`, `GetlocL`/`GetlocP`, the CD-DA report and `Test` are all
in that set.

They are implemented, in full, for one reason: **the token word and the six destinations are
RAM at fixed addresses, and this project's ABI is addresses.** Shipped software patches
kernel state in place; a caller outside the image that writes a destination and a token is
exactly what these arms are for, and it is the same argument that makes the A0 table's
layout binding.

This is not a `HEAP-0` exception. `HEAP-0` refuses to reproduce a defect whose effect is
undefined behaviour; nothing here is a defect. Storing through a pointer that no caller set
is undefined behaviour, but the reference does it only when a caller has already written the
token without the pointer — so the undefined behaviour is the caller's, in the reference and
here alike, and reproducing the arm faithfully is what keeps it that way.

**What we add is a way to reach them.** `psxCdSetDestinations`-style setters, ours and not
the reference's, so that `tests/` can drive every arm. That converts eighteen unreachable
tokens into eighteen tested ones, which is the opposite of what leaving them out would do.

## CDC-16: Target-only surface

`CDI-10`'s shim gains two accessors and two vector crossings:

- `psxCdDelayWrite(which, value)` — the two memory-controller delay registers `CDC-12b`
  rewrites per sector, which the reference reaches through two more pointers in `CDI-2`'s
  ROM table.
- `psxDpcrRead`/`psxDpcrWrite` and the three `DMA3` registers, for `CDC-13`.
- `psxRomEnterCriticalSection`/`psxRomExitCriticalSection` — a `syscall` with `1` or `2` in
  `$a0`, the same pair `src/kernel/card_shim.cpp` raises. An instruction rather than a
  `jal`, so it needs no thunk; it is in the shim to keep the target-only calls together.

Everything else is portable: the token machine, the five handlers, the sequences, the two
counts, the BCD conversions.

## CDC-17: What the self-test adds, and it is a first

`CDI-11` said group 2 is the first place a register sequence can be checked against
something other than `tests/`' own fake, and this is it. Step 16:

```
A0(A2h)                                   # both nodes onto chain 0
A0(95h)                                   # and the answer is discarded -- CDC-4c
wait until A0(7Ch) is accepted            # the init completed
wait until A0(7Ch) is accepted again      # INT3 stored the status byte
check the byte changed
A0(A3h)
```

What that proves, on a CPU and against a real part: the enqueue, the mask and enable
writes, the `Init` command, a drive interrupt, `CDI-4`'s flag read and dispatch,
`CDC-11b`'s `0xCCC` arm, the token going idle, a second command issued through the
published slot, `INT3`'s dispatch and `CDC-11a`'s store through the caller's pointer.

**It waits on a published slot rather than on `psxCdInitState`.** `CDC-4c` is why the return
value cannot be the check, and using one of our own readers would make the step prove
something about our implementation rather than about the drive. `A0(7Ch)`'s refusal is the
reference's own signal that something is running.

`GetStat` answers with an empty tray, so no disc is needed; `-iso` is group 3's. Both waits
are bounded, so a drive that never answers fails rather than hanging.

## CDC-18: What is not reproduced

One thing, and it is `CDI-6a`'s precedent: `psxCdGetLastError` and the destination setters
take pointers the reference does not bound either, and we do not bound them. Nothing is
added. This section exists to record that **no deviation was needed in this group** — every
quirk above is an observable result, and every one is implemented as found.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CDC-1 | Six A0 slots, and five unpublished interrupt handlers. |
| CDC-2 | One command at a time, named by a token that is not a command number. |
| CDC-2a | Two guards; a refusal is indistinguishable from a busy drive. |
| CDC-2b | Token before command, except in the two re-init paths. |
| CDC-2c | A one-deep stack of what a seek interrupted; popping it does not re-issue anything. |
| CDC-3 | The state, including one variable that is written and read by nothing. |
| CDC-4 | `A0(95h)`: the init, the auto-acknowledge flags, and a 30000-iteration poll. |
| CDC-4a | Two writers for the completion state, and a failed init wedges the driver. |
| CDC-4b | The re-init sender seeds the error pair and checks nothing. |
| CDC-4c | The poll is 30000 iterations and the command takes about 240000, so the init reports failure and then succeeds. |
| CDC-5 | `A0(7Ch)`: one status byte, no parameter check. |
| CDC-6 | `A0(81h)`: the mode is recorded before the check that can refuse it. |
| CDC-7 | `A0(7Eh)`: two counts, three sector sizes, and a read that starts as a `SetMode`. |
| CDC-8 | `A0(78h)`: only a caller-transferred read may be preempted, and only once acknowledged. |
| CDC-9 | Two undeliver sets; the seek keeps `0x10` and `0x40` pending. |
| CDC-10 | `A0(94h)` reports the last error, not the last command. |
| CDC-11 | The five causes replace `CDI-9`'s stub; each reads a fixed number of response bytes. |
| CDC-11a | `INT3`, and what `g_preemptible` means. |
| CDC-11b | `INT2`, including the init's silent completion and the `0x8000` re-init report. |
| CDC-11c | `INT5`, the error pair, and one re-init per episode. |
| CDC-11d | `INT1` routes on the saved token as well as the current one. |
| CDC-11e | `INT4` reports a read's end twice, on `0x80` and then `0x200`. |
| CDC-12a | Mode bit `0x100` picks `1Bh` over `06h` and never reaches the drive. |
| CDC-12b | The DMA sector path, the two delay registers, and a sector past the count dropped. |
| CDC-12c | Five helpers pop the interrupted token instead of going idle. |
| CDC-12d | The TOC walk, its three-byte stride, and its off-by-one-looking offset. |
| CDC-12e | Token `0x19` takes its response length out of the caller's buffer. |
| CDC-13 | The DMA start, which acknowledges `DICR` a second time. |
| CDC-14 | Seven specs, one of which nothing produces. |
| CDC-15 | The unreachable arms are implemented, and given test-only setters to reach them. |
| CDC-16 | The delay registers, the DMA registers and two more vector crossings are target-only. |
| CDC-17 | The self-test gains the project's first device transaction against a real part, and waits on a published slot rather than a reader of ours. |
| CDC-18 | No deviation was needed. |
