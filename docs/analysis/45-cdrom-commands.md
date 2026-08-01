# Analysis: The CD-ROM's Command Interface

Group 2a of `docs/analysis/43-cdrom-survey.md`. Everything a caller does to start something:
the driver's init, the four asynchronous commands, the error report, and the two helpers
they share.

What happens *afterwards* — the five interrupt state functions `CDI-9` leaves stubbed — is
group 2b. The split is at the interrupt: this document ends where the command reaches the
drive.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04910 0xbfc04aa0   # A0(95h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04aa0 0xbfc04abc   # A0(94h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04abc 0xbfc04bc4   # A0(78h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04bc4 0xbfc04c38   # A0(7Ch)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04c38 0xbfc04d50   # A0(7Eh)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04d50 0xbfc04dec   # A0(81h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc064d8 0xbfc06620   # the two undelivers, the DMA
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0661c 0xbfc06680   # the Init command sender
```

---

## 1. The busy word is a token, not a command number

`0xA0009154`, the subsystem's most-referenced variable. `0xFFFF` is idle, and every entry
point below refuses to start while it holds anything else. What it holds otherwise is a
mixture:

| Value | Set by | Meaning |
| --- | --- | --- |
| `0xFFFF` | the state functions | idle |
| `0x01` | `A0(7Ch)` | a `GetStat`, which is also command byte `01h` |
| `0x0E` | `A0(81h)` | a `SetMode`, which is also command byte `0Eh` |
| `0xF2` | `A0(78h)` | a seek: `SetLoc` issued, more to follow |
| `0xFE` | `A0(7Eh)` | a read: `SetMode` issued, more to follow |
| `0xCCC` | `A0(95h)` | the driver's init |
| `0xDDD` | `0xBFC0661C` | a second init path, not reached from here |
| `0xE6`, `0xEB` | group 2b | a read in progress — the only values a seek may preempt |

So the small values are the command byte and the large ones name a multi-step sequence.
Nothing distinguishes the two cases in code; the state functions read the same word and
switch on it, which is group 2b's.

## 2. Every entry point checks the same two things

```
if (busy != 0xFFFF) return 0                  # nothing else may be running
...
if ((cd[Index] & 0x10) != 0x10) return 0      # the parameter FIFO must be writable
```

The second is `PRMWRDY`, read from the index register — the same byte that selects the
bank. **A caller that loses this race is told `0` and nothing is recorded**, so a refused
command is indistinguishable from a busy one.

## 3. `A0(95h)` — the init, and the only synchronous thing in the driver

```
[0x91C4] = 0; [0x91C8] = 0; [0x91CC] = 0
EnterCriticalSection()
I_MASK &= ~0x04; I_MASK &= ~0x08
I_STAT = ~0x04;  I_STAT = ~0x08
autoAck[1] = 1; autoAck[0] = 1                 # CDI-6's switch, both on
DPCR = 0x9099
DICR = (DICR & 0x00FFFFFF) | 0x88000000
[0x9158] = 0xFFFF
busy = 0xCCC
[0x9160] = 0; [0x915C] = 0
0xBFC05120()                                   # group 2b's
psxCdEnableIrqs()                              # CDI-7
I_STAT = ~0x04
I_MASK |= 0x04; I_MASK |= 0x08
ExitCriticalSection()
cd[Index] = 0; cd[Reg1] = 0x0A                 # Init
for (n = 30000; ; --n):
    if ([0x91C4] == 1) return 1
    if (n == 0) return 0
    if ([0x91C4] == 2) return 0
```

- **This is what turns the auto-acknowledge flags on**, which `CDI-6` recorded as
  "something has to, and what does is group 2's". Both, unconditionally, before any
  interrupt can arrive.
- **It runs with interrupts disabled and ends with them enabled.** `EnterCriticalSection`
  at the top and `ExitCriticalSection` before the command, so the poll below is the one
  part that runs with the drive's interrupt live — which it has to be, since `INT2` is the
  only thing that can end it. (This bullet had the two the wrong way round until `47` §7;
  the two wrappers at `0xBFC0D960` and `0xBFC0D8C0` are `syscall(1)` and `syscall(2)`.)
- **`0x91C4` is the init's completion state**: `1` succeeded, `2` failed, `0` pending, and
  group 2b writes it.
- **30000 iterations of a three-test loop**, and the timeout is checked *between* the two
  state tests, so a failure that lands on the last iteration is reported as a timeout.
  Both answer `0`, so nothing observes the difference.
- `DPCR = 0x9099` sets channel 3's priority and enable along with two others; the value is
  written whole rather than or-ed, so it also disables every channel it does not name.

## 4. `A0(7Ch)` — `GetStat`, the simplest shape

```
if (busy != 0xFFFF) return 0
undeliverAll()                                 # seven specs, §7
[0x9164] = destination
cd[Index] = 0
busy = 1
cd[Reg1] = 0x01
return 1
```

Note the order: **the busy word is written before the command**, and the destination
before both. Every entry point below does the same, so an interrupt arriving mid-issue
finds a consistent state.

There is no parameter-FIFO check here — `GetStat` takes no parameters, so nothing is
written to the FIFO to need one.

## 5. `A0(81h)` — `SetMode`

```
if (busy != 0xFFFF) return 0
undeliverAll()
[0x9190] = mode
if ((cd[Index] & 0x10) != 0x10) return 0
cd[Index] = 0
cd[Reg2] = mode & 0xFF                         # the parameter
busy = 0x0E
cd[Reg1] = 0x0E
return 1
```

**The mode is recorded before the FIFO check**, so a refused `SetMode` still leaves the
driver believing the drive is in a mode it never reached. `A0(7Eh)` below writes the same
word.

## 6. `A0(7Eh)` — the read, which starts with a `SetMode`

```
if (busy != 0xFFFF) return 0
if (count <= 0) return 0
undeliverAll()
sectorsLeft = count            # 0x9180 -- CDI-5's countdown
sectorTotal = count            # 0x917C
destination  = dest            # 0x9188
mode         = mode            # 0x9190
[0x915C] = 0
if      (mode & 0x10) wordsPerSector = 0x246   # 2328 bytes
else if (mode & 0x20) wordsPerSector = 0x249   # 2340 bytes
else                  wordsPerSector = 0x200   # 2048 bytes
if ((cd[Index] & 0x10) != 0x10) return 0
cd[Index] = 0
cd[Reg2] = mode & 0xFF
busy = 0xFE
cd[Reg1] = 0x0E                                # SetMode, not a read
return 1
```

- **A read begins by setting the mode.** The command byte is `0Eh`; what makes it a read
  rather than `A0(81h)` is the token `0xFE`, which group 2b switches on when the drive
  answers. So the read is a sequence and its first step is indistinguishable at the
  hardware from a plain `SetMode`.
- **Three sector sizes, chosen by two mode bits**, and the word count lands in `0x9198`
  for the DMA to use. `0x246` words is `0x918` bytes and `0x249` is `0x924`; the default
  `0x200` is one `0x800`-byte sector, which is the device descriptor's block size.
- **`sectorsLeft` is `CDI-5`'s countdown**, so this is what arms the DMA verifier's single
  `0x0010` delivery. `sectorTotal` keeps the original, and nothing read so far reads it
  back.
- The mode's low byte reaches the drive; the rest of the word is the driver's own.

## 7. `A0(78h)` — the seek, and the only preemption in the subsystem

```
seek(loc):
    if (busy == 0xE6 || busy == 0xEB):
        if ([0x915C] == 0) return 0            # a read is running and this flag forbids it
    else if (busy != 0xFFFF) return 0
    if ((cd[Index] & 0x10) != 0x10) return 0
    undeliverFive()                            # NOT the same set -- §8
    if (busy == 0xE6 || busy == 0xEB) [0x9158] = busy    # remember what was interrupted
    cd[Index] = 0
    cd[Reg2] = loc[0]; cd[Reg2] = loc[1]; cd[Reg2] = loc[2]
    cd[Reg1] = 0x02                            # SetLoc
    busy = 0xF2
    return 1
```

- **The only entry point that may start while something else is running**, and only when
  that something is a read (`0xE6`/`0xEB`) *and* `0x915C` is set. `A0(7Eh)` clears
  `0x915C` as it starts a read, so a read is preemptible only after group 2b sets it
  again — which is where the flag's meaning is settled.
- **The interrupted token is saved to `0x9158`**, the word `A0(95h)` and `0xBFC0661C` also
  initialise to `0xFFFF`. So there is a one-deep stack of what to go back to.
- Three parameters, written to the same FIFO register in order — minute, second, frame by
  convention, not established here.

## 8. Two undeliver sets, and the difference is deliberate

| Helper | Specs |
| --- | --- |
| `0xBFC06548`, used by `GetStat`, `SetMode`, the read | `0x40`, `0x10`, `0x20`, `0x80`, `0x8000`, `0x100`, `0x200` |
| `0xBFC064D8`, used by the seek alone | `0x20`, `0x80`, `0x8000`, `0x100`, `0x200` |

**The seek keeps `0x10` and `0x40` pending.** `0x10` is the DMA's "transfer finished"
(`CDI-5`), so a seek that preempts a read does not throw away the completion of data
already in flight. What `0x40` is has not been established.

Seven specs, where the file system opens five (`43`). So `0x100` and `0x200` are delivered
to nobody the reference registers — the same shape as the memory card's fifth outcome,
whose spec `PROTO-9` recorded as delivered and unwatched.

## 9. `A0(94h)` — the error pair

```
getLastError(byte* a, byte* b):
    *a = [0x91B4]
    *b = [0x91B5]
```

Two bytes, no return value, no bounds anything. `0xBFC0661C` seeds them with `1` and
`0x80` before its Init; group 2b is what writes them for real.

## 10. `0xBFC065C0` — starting the DMA

```
startDma(destination, words):
    DICR = (DICR & 0x00FFFFFF) | 0x00880000    # channel 3's enable and the master enable
    DPCR |= 0x8000                             # channel 3 on
    DMA3_MADR = destination
    DMA3_BCR  = words | 0x00010000             # one block of `words` words
    DMA3_CHCR = 0x11000000                     # trigger and start, to RAM
```

Called from group 2b, and recorded here because it is the other half of `A0(7Eh)`'s word
count. Note it clears `DICR`'s flag byte on the way past, which is a second acknowledge
path for the same bits `CDI-5` acknowledges.

## 11. What this leaves

Settled: the busy token and its eight values, the two guards every entry point makes, the
init end to end including who turns `CDI-6`'s flags on, all four asynchronous commands,
the three sector sizes, the two undeliver sets and why they differ, the error pair, and
the DMA setup.

Not settled, and all of it group 2b:

- The five state functions, and how the tokens above become the next command in a
  sequence.
- `0x91C4`'s writer — the init's completion state.
- `0x915C`, which decides whether a read may be preempted.
- `0xBFC05120`, called by the init before the interrupts are unmasked.
- `0xBFC0661C`'s `0xDDD` path, which nothing in this group reaches.
- What specs `0x40`, `0x100` and `0x200` mean, and to whom.
