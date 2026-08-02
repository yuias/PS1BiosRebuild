# Analysis: The CD-ROM's File System — the Device and the Disc

Group 3 of `docs/analysis/43-cdrom-survey.md`, first part. The `"cdrom"` device's own
entry points and what they do to a file control block, plus the two things the survey left
on the critical path: what `A0(A1h)` is, and whether the reference reads ISO 9660 or
something of its own.

The directory machinery underneath — `A0(A4h)`, `A0(A5h)`, `firstfile`, `nextfile`, `+0x40`
and the on-disc entry format — is group 3b and is not read here.

> **`docs/analysis/49-cdrom-directory.md` corrects four claims below**, marked at §3 and
> §7/§7a. Read 49 alongside this document, not after it.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d930 0xbfc0d960   # A0(9Ah), A0(9Bh), A0(A1h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc071a0 0xbfc07260   # the file system's init
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07410 0xbfc07560   # the volume read
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc078a4 0xbfc079f8   # open
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc079f8 0xbfc07a04   # close
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07a04 0xbfc07b88   # read
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07f28 0xbfc08020   # A0(A6h)
tools/dumpvectors.py assets/SCPH-7000.bin --table a0
```

---

## 1. `A0(A1h)` is a thunk that calls `A0(A1h)`

`43` put reading `SystemError` on the critical path because this subsystem calls it eight
times, and `project-state` has carried it as "named by convention, not read" since group 1.
It is read now, and it is four instructions:

```
0xBFC0D950:  addiu $t2, $zero, 0xA0
             jr    $t2
             addiu $t1, $zero, 0xA1
```

That is the standard "call `A0(A1h)` from ROM" thunk — and **the A0 table's entry for
`A1h` is that thunk's own address.** So `SystemError` jumps to the A0 vector, the
dispatcher reads the table, and control arrives back at the thunk. It never returns and it
never does anything.

`HEAP-9` recorded exactly this shape for `A0(3Ah)`, whose entry is `0xBFC0D8D0`, and called
it a one-off. It is not: **`A0(9Ah)` and `A0(9Bh)` are the same**, at `0xBFC0D930` and
`0xBFC0D940`. Four published slots whose implementation is the thunk that calls them.

| Slot | Table entry | Thunk's function number |
| --- | --- | --- |
| `A0(3Ah)` | `0xBFC0D8D0` | `0x3A` |
| `A0(9Ah)` | `0xBFC0D930` | `0x9A` |
| `A0(9Bh)` | `0xBFC0D940` | `0x9B` |
| `A0(A1h)` | `0xBFC0D950` | `0xA1` |

The reading that fits is that these are slots the kernel **publishes for software to
replace**, and the thunk is what a table entry has to hold to be reachable at all — the
loop is what happens when nobody has replaced it. Either way the observable behaviour as
shipped is a hang, and it is the same defect four times rather than one.

**Every diagnostic path in the CD-ROM's file system therefore hangs the machine.** Two of
them are in `A0(A6h)` below, and they are the ones a missing or unreadable disc reaches.

## 2. Three slots, not two

`43` listed `A0(A4h)` and `A0(A5h)` as the file system's own published entry points. There
is a third: **`A0(A6h)` at `0xBFC07F28`**, inside the same region and called by both `open`
and `read` before anything else.

## 3. The init, and where the five event handles live

`0xBFC071A0`, as `43` summarised it, with the addresses filled in:

```
A0(A2h)                                          # EnqueueCdIntr, through 0xBFC0DBF0
for i, spec in (0x10, 0x20, 0x40, 0x80, 0x8000):
    [0xA000B9B8 + i*4] = OpenEvent(0xF0000003, spec, 0x2000, 0)
EnableEvent(each)
```

Five handles at `0xA000B9B8`-`0xA000B9C8`, which is what `43` found by their addresses.
Mode `0x2000` is marking rather than callback, so everything below polls `TestEvent`.

**Corrected by `49` §13**: the routine ends with two more instructions — an
`ExitCriticalSection` it never entered, and `[0xA0009D80] = 0`, which resets the current
directory. `49` §13 also establishes who calls it, which §8 below lists as open.

## 4. `A0(A6h)` — wait for the drive to say something

```
status = 0
n = 9
while (CdAsyncGetStatus(&status) == 0):          # A0(7Ch), through 0xBFC0DC40
    if (--n <= 0) break
if (n <= 0):
    SystemError('D', 0x1F)                       # hangs (§1)
    return -1
loop:
    if (TestEvent(event[0x20]) == 1) return status
    if (TestEvent(event[0x8000]) == 1):
        SystemError('D', 0x20)                   # hangs
        return -1
    if (n > 0) goto loop
    return status
```

- **Nine attempts to *issue* the command, then an unbounded wait for its answer.** The
  retry count guards `A0(7Ch)`'s refusal (`CDC-2a`: a busy driver answers `0`), not the
  drive's reply. What bounds the reply is nothing — the loop leaves only when one of two
  events is marked.
- **The status byte is written by the driver, asynchronously.** `A0(7Ch)` stores through
  the caller's pointer when `INT3` arrives (`CDC-11a`), so the byte this returns is the one
  the drive reported for the command this call issued — provided the event that ended the
  wait belongs to it, which nothing checks.
- `'D'` is `0x44`, and `0x1F`/`0x20` are the two failures. Both go to `A0(A1h)`.

## 5. `open` — uppercase, `;1`, and a directory index

`0xBFC078A4`, `open(fcb, name, mode)`:

```
if (A0(A6h)() & 0x10):                           # the drive says its shell is open
    if (loadVolume() == 0):                      # 0xBFC07410, §7
        fcb[0x18] = 0x10; return -1
copy = toupper(each byte of name)                # into a 32-byte stack buffer
if (copy contains no ';'):
    strcat(copy, ";1")
index = lookup(0, copy)                          # 0xBFC083CC, group 3b's
if (index == -1):
    fcb[0x18] = 2; return -1
entry = 0xA00091F0 + index * 0x18
fcb[0x24] = entry[0x04]                          # the file's first sector
fcb[0x20] = entry[0x08]                          # its size in bytes
fcb[0x10] = 0                                    # the position
fcb[0x18] = 0                                    # errno
fcb[0x04] = [0xA0009D7C]                         # the loaded volume's stamp, §7
return 0
```

- **The name is upper-cased in place of a case-insensitive compare**, into a buffer of
  `0x20` bytes on the stack with no length check. A name longer than that overruns the
  frame; nothing bounds it.
- **`;1` is appended when the name has no `;` at all**, which is the ISO 9660 version
  suffix. So `"SYSTEM.CNF"` and `"SYSTEM.CNF;1"` are the same file and `"X;"` is left as it
  is.
- **The directory cache is a table of `0x18`-byte entries at `0xA00091F0`**, and `open`
  reads two words out of it. What fills it is `A0(A5h)`'s and group 3b's.
- **`fcb[0x24]` is the file's first sector here.** `DIR-9d` established that the memory
  card's `open` writes its *directory entry index* to the same word. Two devices, two
  meanings, one offset — which is fine because only the owning device ever reads it back,
  and worth recording because the file control block's layout looked settled.
- **`fcb[0x04]` is overwritten.** `FILE-2a` and `SIO-5a` established that word as the unit
  number the filename's device prefix carried; the CD's `open` puts the volume stamp there
  instead, and `read` compares it. The unit number is gone from that block afterwards.

## 6. `close` is three instructions

```
0xBFC079F8:  sw   $a0, 0($sp)
             jr   $ra
             move $v0, $zero
```

It stores its argument to its own stack frame — a slot no one allocated and nothing reads —
and returns `0`. **A `"cdrom"` file is never closed in any sense the device notices**, so a
descriptor's contents survive `close` and the `+0x24`/`+0x04` words above stay whatever
`open` left. `FILE-7`'s "close frees the descriptor even when the device's close fails" has
nothing to fail here.

## 7. `read`, and the disc is ISO 9660

`0xBFC07A04`, `read(fcb, dest, length)`:

```
if (length % 0x800 != 0)     { fcb[0x18] = 0x16; return -1 }
if (fcb[0x10] % 0x800 != 0)  { fcb[0x18] = 0x16; return -1 }
if (fcb[0x10] >= fcb[0x20])  { fcb[0x18] = 0x16; return -1 }
if (A0(A6h)() & 0x10):
    if (loadVolume() == 0)   { fcb[0x18] = 0x10; return -1 }
if ([0xA0009D7C] != fcb[0x04]) { fcb[0x18] = 0x10; return -1 }
lba     = fcb[0x24] + fcb[0x10] / 0x800
sectors = ceil(length / 0x800)
...                                              # A0(A5h), group 3b's
```

**Corrected by `49` §10**: the division is exact, not a ceiling — the remainder was already
refused above, so the two agree and the distinction never shows.

- **Everything is a whole sector.** Length, position and the file's own size are all
  measured against `0x800`, and anything else is `0x16`. `FILE-8`'s block path already
  requires the position to be a multiple of the device's block size; this rejects the
  length too, so a `read` of one byte is an error rather than a short read. The memory
  card, by contrast, silently moves a whole frame for a one-byte request (`FIO-4`).
- **Reading past the end is an error, not zero bytes.** The `fcb[0x10] >= fcb[0x20]` test
  answers `-1` with `0x16`, so a caller looping until `read` returns `0` never terminates.
- **`0xA0009D7C` is the loaded volume's identity**, and `read` refuses when it does not
  match what `open` stamped into `fcb[0x04]`. So swapping a disc between `open` and `read`
  is caught, and reported as `0x10` — the same code as "the shell is open", which is the
  only other way to get it.

### 7a. `loadVolume` reads LBA `0x10` and checks for `"CD001"`

`0xBFC07410`:

```
if (A0(A5h)(1, 0x10, 0xA000B070) != 1) return 0        # one sector at LBA 0x10
if (memcmp(0xA000B071, "CD001", 5) != 0) return 0      # 0xBFC0E2E0
[0xA0009D70] = ...                                     # fields assembled byte by byte,
[0xA0009D74] = ...                                     #   most significant first
[0xA0009D78] = ...
if (A0(A5h)(...) != 1) return 0                        # the root directory's own sectors
[0xA0009D7C] = xor of every word of the loaded directory
```

**LBA `0x10` and the string `"CD001"` are ISO 9660's primary volume descriptor**, at the
standard place and with the standard identifier. That answers `43`'s last open question —
"whether the reference reads ISO 9660 or something of its own" — with ISO 9660, read the
ordinary way. The multi-byte fields are assembled a byte at a time, most significant
first, which is the descriptor's big-endian half rather than its little-endian one.

`0xA0009D7C` is not a field of the descriptor: it is a **checksum the loader computes over
the directory it has just read**, and it is what `read` compares. So "the same disc" means
"a directory whose words xor to the same value", which two different discs can satisfy and
a rewritten one cannot.

**Corrected by `49` §4**, three times over. The second read is the **path table**, not the
root directory — its LBA is the descriptor's word at offset `0x8C`, and the root directory
is never read here at all. The byte-at-a-time field is the root record's extent at offsets
`0x9E`-`0xA1`, and assembling it most significant byte first reconstructs the
**little**-endian half, not the big-endian one; the shifts are there because the field is
unaligned. And the checksum is **seeded with the volume space size** rather than started
from zero. The reading of what the stamp *means* stands; what it covers did not.

## 8. What this leaves

Settled: `A0(A1h)` and the three other self-calling slots; the init and the five event
handles; `A0(A6h)`'s two waits and its two hangs; `open`'s name handling and what it writes
into a file control block; `close`; `read`'s four refusals and its disc-change check; and
that the on-disc format is ISO 9660.

Not settled here, and all of it group 3b — **every item below is closed by
`docs/analysis/49-cdrom-directory.md`**:

- `A0(A5h)` (`0xBFC07C1C`), which every read above goes through, and `A0(A4h)`.
- The directory cache at `0xA00091F0` — who fills it, how large it is, and what the rest of
  each `0x18`-byte entry holds.
- `lookup` at `0xBFC083CC`, `firstfile`, `nextfile` and the device's `+0x40` path parser,
  which `43` saw building something at `0xA0009D80`.
- The rest of `loadVolume`: which descriptor fields land in `0xA0009D70`-`0x9D78`, and how
  much of the root directory is cached.
- `A0(96h)` itself, and whether `C0(12h)`'s init or something else calls the file system's
  init at `0xBFC071A0`.
