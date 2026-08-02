# Analysis: The CD-ROM's File System — the Directory

Group 3 of `docs/analysis/43-cdrom-survey.md`, second part, and everything
`docs/analysis/48-cdrom-file-system.md` §8 left open: `A0(A4h)`/`A0(A5h)`, the directory
cache at `0xA00091F0`, the lookup, `firstfile`/`nextfile`, the `+0x40` path entry point and
`A0(96h)`. It also **corrects three claims in `48` §7a and one in §3**, which are marked
where they occur.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc071a0 0xbfc07330   # init, deinit
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07330 0xbfc07410   # the three inits
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07410 0xbfc07664   # loadVolume
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07664 0xbfc07700   # findSubdir
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07700 0xbfc078a4   # loadDir
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07a04 0xbfc07b88   # read's tail
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07b88 0xbfc07c1c   # A0(A4h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc07c1c 0xbfc07f28   # A0(A5h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc08020 0xbfc08098   # matchName
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc08098 0xbfc081fc   # nextfile
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc081fc 0xbfc08354   # firstfile
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc08354 0xbfc083cc   # chdir
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc083cc 0xbfc085b0   # lookup
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc085b0 0xbfc086b0   # A0(96h)
tools/dumpvectors.py assets/SCPH-7000.bin --table a0
```

---

## 1. Ten published slots, not three

`43` listed `A0(A4h)` and `A0(A5h)`; `48` §2 added `A0(A6h)`. The vector table has ten
entries in this subsystem, and four of them are duplicate pairs:

| Slot(s) | Address | What it is |
| --- | --- | --- |
| `A0(96h)` | `0xBFC085B0` | `AddDevice` of the `"cdrom"` record (§2) |
| `A0(54h)`, `A0(71h)` | `0xBFC073A0` | the init the boot path uses (§11) |
| `A0(56h)`, `A0(72h)` | `0xBFC072B8` | the deinit, and the device's `+0x48` (§11) |
| `A0(62h)` | `0xBFC081FC` | the device's `firstfile`, published raw (§9) |
| `A0(63h)` | `0xBFC08098` | the device's `nextfile`, published raw (§9) |
| `A0(64h)` | `0xBFC08354` | the device's `+0x40`, published raw (§10) |
| `A0(A4h)` | `0xBFC07B88` | name → first sector (§7) |
| `A0(A5h)` | `0xBFC07C1C` | read *n* sectors at an LBA (§8) |
| `A0(A6h)` | `0xBFC07F28` | wait for the drive (`48` §4) |

**Three device entry points are published as A0 slots as well.** `A0(62h)`, `A0(63h)` and
`A0(64h)` are the *same addresses* the device record holds at `+0x34`, `+0x38` and `+0x40`,
so they can be called either through `B0(40h)`-style dispatch or directly by number. They
keep the device signature when called directly, which means **`A0(62h)` and `A0(64h)` take a
file control block as `$a0` that neither of them reads** (§9, §10).

`A0(96h)` itself is four instructions: `AddDevice(0xBFC0E2F0)` through `B0(47h)`. **Nothing
in the ROM calls it** — no thunk anywhere loads function number `0x96` — so the `"cdrom"`
device is registered only when software asks for it, unlike `"tty"`, which `C0(12h)`
installs.

`0xBFC085D4`, the function immediately after `A0(96h)`, is **reachable from nothing**:
no `jal` targets it and its address appears in no table and in no word of the image. It
issues `A0(85h)` up to nine times and then waits on the same two events `A0(A6h)` does. It
is dead code, as is `0xBFC07370` (§11).

## 2. The device record

`0xBFC0E2F0`, the argument `A0(96h)` hands to `AddDevice`:

| Offset | Value | |
| --- | --- | --- |
| `+0x00` | `0xBFC0E340` | `"cdrom"` |
| `+0x04` | `0x14` | flags |
| `+0x08` | `0x800` | block size |
| `+0x0C` | `0xBFC0E348` | `"CD-ROM"` |
| `+0x14` | `0xBFC078A4` | `open` |
| `+0x1C` | `0xBFC079F8` | `close` |
| `+0x24` | `0xBFC07A04` | `read` |
| `+0x34` | `0xBFC081FC` | `firstfile` |
| `+0x38` | `0xBFC08098` | `nextfile` |
| `+0x40` | `0xBFC08354` | set the current directory |
| `+0x48` | `0xBFC072B8` | `deinit` |

Every other slot — `init` at `+0x10` included — is `0xBFC06FDC`, the shared `jr $ra` /
`$v0 = 0` stub. So:

- **The device's `init` does nothing.** Whatever sets this subsystem up is not reached
  through `AddDevice` (§11).
- **`+0x40` is populated, and by the only device that populates it.** `project-state`
  carries "what `+0x40` and `+0x4C` are *for* is still open" because the memory card
  declines both. `+0x40` is now closed: it is **`chdir`** (§10). `+0x4C` is still declined
  here too and stays open.
- Flags `0x14` — bit `0x04` and bit `0x10`, and not bit `0x01`, which is the tty-only bit
  `project-state` already lists as unread. `0x10` is the block-device bit `FILE-8`
  dispatches on; **`0x04` is set by no other device analysed and is read by nothing.**

## 3. Where the file system keeps everything

Every address is in the uncached `0xA000xxxx` alias, which is how the code forms them.

| Address | Size | Contents |
| --- | --- | --- |
| `0xA000B070` | `0x800` | the one sector buffer — volume descriptor, path table and directory all land here in turn |
| `0xA000B9B4` | 4 | the device's own error code |
| `0xA000B9B8` | 5×4 | the five event handles, specs `0x10`, `0x20`, `0x40`, `0x80`, `0x8000` |
| `0xA00091F0` | 40×`0x18` | the directory entry cache (§6) |
| `0xA00095B0` | 44×`0x2C` | the path table (§5) |
| `0xA0009D70` | 4 | the path table's size in bytes |
| `0xA0009D74` | 4 | the path table's LBA |
| `0xA0009D78` | 4 | the root directory's LBA |
| `0xA0009D7C` | 4 | the loaded volume's stamp |
| `0xA0009D80` | `0x80` | the current directory, as a string |
| `0xA0009E00` | 4 | how many path table records are loaded |
| `0xA0009E04` | 4 | how many directory entries are cached |
| `0xA0009E08` | 4 | which directory is cached; `0` means none |
| `0xA0009E0C` | 4 | set by `firstfile`, cleared by `nextfile` |
| `0xA0009E10` | 4 | the cursor — the index the last successful match landed on |
| `0xA0009E14` | 4 | the directory `firstfile` was listing |
| `0xA0009E18` | `0x80` | the assembled absolute path |
| `0xA0009E98` | 21 | the search pattern, 20 characters and a terminator |

Four of these are **written and never read anywhere in the image**, which a grep over the
whole disassembly establishes rather than a reading of one caller (`DEV-2a`):

- `0xA0009D70`, `0xA0009D74` and `0xA0009D78` — the path table's size and LBA and the root
  directory's LBA. `loadVolume` computes all three, uses the path table's LBA out of a
  register, and never consults any of them again. **The root's LBA in particular is dead
  weight**: every directory including the root is reached through the path table (§5).
- `0xA000B9B4`, the error code. `A0(A4h)` and `firstfile`/`nextfile` write `2` and `0x10`
  into it — the same codes `open` and `read` put in the file control block — and nothing
  reads it back. It is the only failure detail those three entry points produce, and they
  produce it write-only.

## 4. `loadVolume`, completed — and three corrections to `48` §7a

`0xBFC07410`:

```
if (readSectors(1, 0x10, 0xA000B070) != 1) return 0
if (memcmp(0xA000B071, "CD001", 5) != 0)   return 0
[0xA0009D70] = sector[0x84]                       # path table size, one word
[0xA0009D78] = sector[0xA1..0x9E]                 # the root record's extent
[0xA0009D7C] = sector[0x50]                       # volume space size, one word
[0xA0009D74] = sector[0x8C]                       # path table LBA, one word
if (readSectors(1, [0xA0009D74], 0xA000B070) != 1) return 0
for w in 0xA000B070 .. 0xA000B870:  [0xA0009D7C] ^= w
... parse the path table (§5) ...
[0xA0009E00] = the number of records parsed
[0xA0009E08] = 0                                  # no directory is cached
return 1
```

`48` §7a got the shape right and three details wrong:

- **The second read is the path table, not "the root directory's own sectors".** Its LBA is
  the primary volume descriptor's word at offset `0x8C`, which is the type-L path table.
  The root directory is never read here at all.
- **The byte-at-a-time field is little-endian, not big-endian.** Only one field is assembled
  byte by byte — the root directory record's extent at sector offsets `0x9E`-`0xA1` — and
  the expression is `s[0xA1]<<24 | s[0xA0]<<16 | s[0x9F]<<8 | s[0x9E]`. Written most
  significant byte first, it reconstructs the **little**-endian half. The compiler wrote a
  shift-and-add chain because the field is unaligned; there is no endianness quirk here. The
  other three fields are ordinary aligned `lw`s of little-endian words.
- **The stamp is seeded, not started from zero.** `[0xA0009D7C]` is the volume space size
  before the loop, and the loop xors every word of the **path table's sector** into it. So
  "the same disc" means "the same total size and the same first `0x800` bytes of path
  table". `48`'s reading of what it *means* stands; what it covers was wrong.

Two things follow that neither document said:

- **Only the first sector of the path table is read.** The size is recorded at
  `0xA0009D70` and never used, so a path table longer than `0x800` bytes is silently
  truncated — as is the directory count, at 44 (§5).
- **The sector buffer is shared.** `0xA000B070` holds the volume descriptor, then the path
  table, then whatever directory `loadDir` last read. Anything that wanted the descriptor
  after `loadVolume` returns has to re-read it.

## 5. The path table is the directory tree

`loadVolume`'s parse, `0xBFC07560`. ISO 9660 type-L path table records: byte `0` is the
identifier's length, bytes `2`-`5` the extent, bytes `6`-`7` the parent's number, byte `8`
onward the name, padded to an even length.

```
n = 1
while (rec[0] != 0 and n != 45 and rec < 0xA000B870):
    entry = 0xA00095B0 + (n-1) * 0x2C
    entry[0x00] = n                                   # written, never read
    entry[0x04] = rec[6] + rec[7]                     # the parent -- see below
    entry[0x08] = rec[5]<<24 | rec[4]<<16 | rec[3]<<8 | rec[2]
    memcpy(entry + 0x0C, rec + 8, rec[0]); entry[0x0C + rec[0]] = 0
    rec += rec[0] + 8 + (rec[0] & 1)
    n += 1
[0xA0009E00] = n - 1
```

- **Directory numbers are one-based**, which is ISO's own convention and is what lets
  `0xA0009E08 == 0` mean "nothing is cached".
- **The parent number is the sum of its two bytes, not their concatenation.** `rec[6] +
  rec[7]` where the field is a little-endian 16-bit value. It is right for every parent
  below 256 and wrong above — and since the loop stops at 44 records, no parent can reach
  256, so the defect is unreachable as written. It is `HEAP-0`'s second category and stays a
  note, not a requirement.
- **The name field is exactly the right size and the entry is not.** `0x2C - 0x0C = 0x20`
  holds ISO's 31-character maximum identifier and its terminator with nothing to spare, so
  the path table is the one structure here that cannot overrun. The directory cache is the
  one that can (§6).
- **44 directories, and a truncated path table is not reported.** The loop's exit condition
  does not distinguish "the table ended" from "the forty-fifth record arrived" from "the
  sector ran out", and the return value is `1` for all three.

`findSubdir(parent, name)`, `0xBFC07664`, walks it linearly: the first record whose `+0x04`
equals `parent` and whose `+0x0C` `strcmp`s equal to `name`, answered as **`index + 1`**,
i.e. the child's own one-based number. `-1` when nothing matches, including when the count
is zero.

## 6. The directory cache is one sector and forty entries

`loadDir(n)`, `0xBFC07700`:

```
if (n == [0xA0009E08]) return 1                       # already cached
if (readSectors(1, pathTable[n-1][0x08], 0xA000B070) != 1) return -1
rec = 0xA000B070; entry = 0xA00091F0; count = 0
while (rec[0] != 0):
    entry[0x04] = rec[5]<<24 | rec[4]<<16 | rec[3]<<8 | rec[2]     # extent
    entry[0x08] = rec[0xD]<<24 | rec[0xC]<<16 | rec[0xB]<<8 | rec[0xA]  # size
    memcpy(entry + 0x0C, rec + 0x21, rec[0x20])       # the name, rec[0x20] bytes
    entry[0x0C + rec[0x20]] = 0
    rec += rec[0]; entry += 0x18; count += 1
    if (rec >= 0xA000B870 or entry >= 0xA00095B0) break
[0xA0009E08] = n; [0xA0009E04] = count
return 1
```

- **One sector, forty entries, and neither limit is reported.** A directory longer than
  `0x800` bytes or holding more than forty records is truncated and `loadDir` still answers
  `1`. Forty is exact: `(0xA00095B0 - 0xA00091F0) / 0x18`, and the loop's second guard is
  the path table's base address.
- **The cache is keyed on the directory number alone.** Nothing invalidates it when the disc
  changes; `loadVolume` sets `[0xA0009E08] = 0` and that is the only invalidation there is.
  It is reached from `open`, `read`, `firstfile` and `nextfile` — but only when
  `A0(A6h)` reports the shell open. A disc swapped without the lid opening leaves a
  directory cached from the previous one, and the volume stamp catches it only for `read`.
- **A directory whose first record has length zero caches as empty and succeeds.**
  `[0xA0009E08]` is written on that path too, so the empty result sticks until another
  directory displaces it.
- **The entry's `+0x00` is a four-byte hole that exists to absorb long names.** The loader
  writes `+0x04`, `+0x08` and the name at `+0x0C`; nothing writes `+0x00` and nothing reads
  it. The name field is therefore `0x0C`-`0x17` — twelve bytes, eleven characters — but a
  string may run three bytes further into the next entry's hole before it reaches a field
  anyone reads. **Fifteen characters is the real limit**, and ISO 9660 level 1's longest
  possible name, `"12345678.123;1"`, is fourteen. A level 2 disc with thirty-character
  names corrupts its own cache; a level 1 disc cannot.
- **The fortieth entry overruns into the path table**, at `0xA00095B0`, and lands on path
  record `1`'s `+0x00` — the directory number that §5 established nothing reads. Harmless
  by luck, in both directions.

## 7. `A0(A4h)` inverts the test `open` gets right

`0xBFC07B88`:

```
if (A0(A6h)() & 0x10):
    if (loadVolume() == 0): [0xA000B9B4] = 0x10; return -1
index = lookup(0, name)                               # §8's caller, unmodified name
if (index == 0):        [0xA000B9B4] = 2; return -1
return (0xA00091F0 + index * 0x18)[0x04]
```

`lookup` reports failure as **`-1`** and success as an index in `0 .. count-1`. `open`
(`48` §5) tests `index == -1` and is right. **`A0(A4h)` tests `index == 0`**, which is
wrong in both directions:

- **"Not found" is treated as found.** `-1` passes the test, and the entry address becomes
  `0xA00091F0 - 0x18 + 0x04 = 0xA00091DC` — a word below the cache, belonging to whatever
  precedes it. The slot answers that word as a file's first sector.
- **Entry `0` is treated as missing.** In a well-formed ISO directory index `0` is the `"."`
  record, so no real file is lost to this; it is only wrong, not damaging.

Note also that `A0(A4h)` passes the caller's name through **unchanged** — no upper-casing,
no `";1"`. `open` does both (`48` §5). So `A0(A4h)("system.cnf")` and
`open(fcb, "system.cnf", …)` do not look for the same thing, and only the second one finds
it.

## 8. `lookup` — the path walk, the cursor and the wildcard

`0xBFC083CC`, `lookup(start, name)`:

```
if (name[0] == '\\'): strcpy(0xA0009E18, name)
else:                 strcpy(0xA0009E18, 0xA0009D80); strcat(_, "\\"); strcat(_, name)
dir = 1; parts = 0; p = 0xA0009E19                    # past the leading separator
while (parts < 8):
    component = chars of p up to '\\' or NUL
    if (terminator was NUL) break
    dir = findSubdir(dir, component)                  # §5
    if (dir == -1): component = ""; break
    parts += 1
if (parts == 8 or component == "") return -1
if (loadDir(dir) == 0) return -1                      # §6
for i in start .. [0xA0009E04]-1:
    if (matchName(cache[i] + 0x0C, component)):
        [0xA0009E10] = i
        return i
return -1
```

- **A relative name is resolved against `0xA0009D80`**, the string `+0x40` sets (§10), and
  the join is unconditional: `cwd + "\\" + name`. With the initial empty `cwd` that is
  `"\NAME"`, which is why the walk starts at `0xA0009E18 + 1`.
- **Separators are backslashes**, not the ISO/POSIX slash.
- **Eight components, and the depth check fires after the walk, not during it.** `parts`
  counts only components followed by a separator, so a path of eight directories and a file
  is rejected while seven directories and a file is not.
- **Neither buffer is bounded.** `0xA0009E18` is `0x80` bytes before `0xA0009E98`'s pattern
  buffer, and the component buffer is `0x2C` bytes of `lookup`'s own frame. `strcpy` and
  `strcat` build the first, and the component loop copies until a separator or a NUL; a long
  name overruns both.
- **The cursor at `0xA0009E10` is written by every successful lookup**, `open`'s included.
  That is the `"bu"` device's defect (`DAPI`, `project-state`) reproduced exactly: an `open`
  between two `nextfile` calls moves the listing. Here it is worse in one respect — the two
  devices share no code, so this is the same mistake made twice.
- `loadDir`'s failure is `-1` and `lookup` tests `== 0`. **`loadDir` never returns `0`**, so
  the test never fires and a directory the drive could not read falls through to a scan of
  whatever the cache still holds. The `[0xA0009E04]` count is left from the previous
  directory, so the scan is over stale entries and can succeed.

`matchName`, `0xBFC08020`, is a wildcard compare and `'?'` is the wildcard:

```
matchName(entryName, pattern):
    i = 0
    while (entryName[i] != 0):
        if (pattern[i] != '?' and pattern[i] != entryName[i]) return 0
        i += 1
    return (pattern[i] == 0 or pattern[i] == '?')
```

- **`'?'` is in the caller's name, matching any character of the entry's.** The `"bu"`
  device does the same thing (`project-state`), and has the same consequence: there is no
  way to ask for a literal `'?'`.
- **A pattern may be longer than the entry only if the excess starts with `'?'`**, and one
  `'?'` is enough — the compare returns as soon as the entry runs out. So `"AB?"`, `"AB??"`
  and twenty `'?'`s all match `"AB"`. That is what makes `firstfile`'s padding work (§9).

## 9. `A0(A5h)` — seek, read, and two unbounded waits

`0xBFC07C1C`, `readSectors(count, lba, dest)`:

```
for attempt in 0 .. 9:
    msf = bcd(lba + 150)                              # minutes, seconds, frames
    n = 99999
    while (A0(78h)(&msf) == 0):  if (--n <= 0) break  # issue the seek
    if (n <= 0): SystemError('D', 0x0B); return -1
    forever:
        if (TestEvent(event[0x20]) == 1) break                       # seek complete
        if (TestEvent(event[0x8000]) == 1): SystemError('D', 0x0C); retry outer
    n = 99999
    while ((got = A0(7Eh)(count, dest, 0x80)) == 0): if (--n <= 0) break
    if (n <= 0): SystemError('D', 0x0C); return -1
    forever:
        if (TestEvent(event[0x20]) == 1) return count                # read complete
        if (TestEvent(event[0x8000]) == 1): SystemError('D', 0x16); retry outer
        if (TestEvent(event[0x80])   == 1): SystemError('D', 0x17); return -1
SystemError('D', 0x0C); return -1
```

- **`+150` and BCD.** `lba + 150` is CD-DA's two-second pre-gap, and the result is split by
  `4500` and `75` and packed one BCD digit per nibble into three bytes — the address format
  `A0(78h)` takes. The multiplications by `4500` and `75` are shift-and-add chains, which is
  what makes the constants recognisable in the disassembly.
- **Every failure path is `SystemError`, and `48` §1 established that `SystemError` hangs.**
  Five of them here. The retry counts and the outer loop of ten therefore describe control
  flow that only ever ends one way: either the drive answers or the machine stops.
- **The two waits are unbounded.** `99999` bounds the *issuing* of a command, the way
  `A0(A6h)`'s nine does (`48` §4). What bounds the answer is nothing at all — the poll loops
  leave only on an event.
- **The read's completion is `0x20`** — `CDC-14`'s "a command has finished", which for a
  driver-transferred read is delivered by the `INT2` of the `Pause` `CDC-12b` issues once
  the last sector has landed. The seek's is the same spec, from the `SeekL`'s own `INT2`.
- **`0x10` and `0x40` are opened, enabled, and tested nowhere in the subsystem.** They are
  the two the file system cannot need: `0x10` is one DMA finishing (`CDI-5`), which happens
  once per sector and says nothing about the read, and `0x40` is a sector the driver has
  *not* moved (`CDC-11d`), which only a caller-transferred read produces. Every read here is
  driver-transferred, mode `0x80`.
- **A short read cannot be reported.** The success path returns `count`, the argument, not
  `got`, the driver's answer. `got` is loaded into a callee-saved register and only ever
  used as "was the command accepted"; the only caller that could tell the difference is
  `read`, which compares against `count` and so always agrees.

## 10. `read`'s tail, and the byte count it invents

`0xBFC07A04`'s second half, after `48` §7's four refusals:

```
lba     = fcb[0x24] + fcb[0x10] / 0x800
sectors = length / 0x800
if (readSectors(sectors, lba, dest) != sectors): fcb[0x18] = 0x10; return -1
n = min(length, fcb[0x20] - fcb[0x10])
fcb[0x10] += n
return n
```

- **The transfer is a whole number of sectors and the answer is clamped to the file.** The
  count returned is truncated at the file's size, but the transfer that produced it was not:
  a `read` of `0x800` bytes at `size - 1` moves a full sector into the caller's buffer and
  reports one byte. **The device writes past the end of the file into the caller's buffer
  and says it did not.**
- `48` §7 called the sector count `ceil(length / 0x800)`. It is an exact division —
  `length % 0x800 != 0` was already refused — so ceiling and truncation agree and the
  distinction never shows.

## 11. `firstfile`, `nextfile`, and one cursor for everything

`nextfile(fcb, direntry)` is `0xBFC08098`; `firstfile(fcb, name, direntry)` is `0xBFC081FC`
and ends by calling it. **Both ignore `fcb`** — `firstfile` stores it to its frame and
forwards it, `nextfile` stores it to its frame and never loads it back.

`firstfile`:

```
if (loadVolume() == 0): [0xA000B9B4] = 0x10; return 0
if (strlen(name) == 0):
    pattern = "????????????????????"                  # twenty, filling 0xA0009E98
else:
    copy toupper(name) into 0xA0009E98 up to NUL or '*'
    if it stopped at '*': pad with '?' to twenty
[0xA0009E10] = 0                                      # the cursor
[0xA0009E0C] = 1
r = nextfile(fcb, direntry)
[0xA0009E14] = [0xA0009E08]
return r
```

`nextfile`:

```
if (A0(A6h)() & 0x10):
    was = [0xA0009D7C]
    if (loadVolume() == 0):    [0xA000B9B4] = 0x10; return 0
    if (was != [0xA0009D7C]):  [0xA000B9B4] = 0x10; [0xA0009D7C] = was; return 0
if ([0xA0009E0C] == 0 and [0xA0009E08] != [0xA0009E14]) return 0
[0xA0009E0C] = 0
i = lookup([0xA0009E10] + 1, 0xA0009E98)
if (i == -1): [0xA000B9B4] = 2; return 0
[0xA0009E10] = i
entry = 0xA00091F0 + i * 0x18
direntry[0x14] = 0                                    # attributes
direntry[0x20] = entry[0x04]                          # first sector
direntry[0x18] = entry[0x08]                          # size
strcpy(direntry, entry + 0x0C)                        # name
return direntry
```

- **The directory entry the caller gets is the memory card's layout**: name at `+0x00`,
  attributes at `+0x14`, size at `+0x18`, first sector at `+0x20`. `+0x1C`, the link the
  card's listing uses, is not written here.
- **`'*'` is a prefix wildcard and it works by padding.** `"SYS*"` becomes
  `"SYS?????????????????"`, and §8's rule that a trailing `'?'` matches the end of the entry
  is what makes twenty characters match a twelve-character name. An empty name becomes
  twenty `'?'`s and matches everything.
- **The pattern is upper-cased and unbounded.** The copy stops at NUL or `'*'` and nothing
  limits it to the buffer's twenty characters, so a longer name runs past `0xA0009EAC`.
  Only the `'*'` and empty-name paths respect the bound.
- **`firstfile` starts the cursor at `0` and `nextfile` searches from `cursor + 1`, so entry
  `0` can never be listed.** In an ISO directory that is the `"."` record; `".."`, at index
  `1`, is listed.
- **The listing is one global, shared with `open`.** `[0xA0009E10]` is the same cursor
  §8 said every successful `lookup` writes, so an `open` between two `nextfile` calls moves
  the listing — and `[0xA0009E14]` only notices that the *directory* changed, not that the
  position did.
- **A disc change permanently breaks the listing.** The stamp comparison reports `0x10` and
  then **writes the old stamp back over the newly loaded one**, so the next call reloads the
  new disc, compares against the restored old value and fails again. There is no call
  sequence that clears it; only `open` or `read`, which write the stamp through
  `loadVolume` and leave it, can.

## 12. `+0x40` sets the current directory

`0xBFC08354`, `chdir(fcb, name)` — `fcb` unread again:

```
for c in name: [0xA0009D80 + i++] = toupper(c)
[0xA0009D80 + i] = 0
return loadVolume()
```

- **It stores the string and validates nothing.** No lookup, no check that the directory
  exists; the answer is `loadVolume`'s, so it reports whether a disc is readable, not
  whether the path is.
- **An empty name resets to the root**, because the terminator is written unconditionally.
- **Unbounded again**, into a `0x80`-byte buffer.
- The string is used only by `lookup` (§8), and only for names that do not begin with `\`.

## 13. The init, the deinit, and who calls them

`48` §3 read `0xBFC071A0` as `EnqueueCdIntr` plus five `OpenEvent`s and five
`EnableEvent`s. Two instructions were missed, and both matter:

```
0xBFC071A0:
    A0(A2h)                                           # EnqueueCdIntr
    five OpenEvent(0xF0000003, spec, 0x2000, 0) into 0xA000B9B8..0xA000B9C8
    five EnableEvent
    ExitCriticalSection()                             # syscall 2
    [0xA0009D80] = 0                                  # the current directory, to the root
```

- **It exits a critical section it never entered**, so it enables interrupts unconditionally
  whatever its caller wanted.
- **It resets the current directory**, which is the only initialisation any of §3's
  variables gets. The path table, the cache and the counts are left as they are and are
  first written by `loadVolume`.

`0xBFC072B8`, the deinit and `A0(56h)`/`A0(72h)`, is the mirror and mismatched the same way:
`EnterCriticalSection()`, five `CloseEvent`s, `DequeueCdIntr`, **and no exit**. Init leaves
interrupts on, deinit leaves them off, and only the sequence deinit-then-init balances.

Three functions wrap the init:

| Address | Does |
| --- | --- |
| `0xBFC07330` | the init, then `A0(95h)` until it answers non-zero |
| `0xBFC07370` | `0xBFC07330`, then `bzero(0xA0009D70, 0x10)` — **unreferenced** |
| `0xBFC073A0` | `0xBFC07330`, a 50000-iteration delay loop, then `loadVolume()` |

`0xBFC073A0` is `A0(54h)` and `A0(71h)`, and the boot path calls it at `0xBFC069AC` and
`0xBFC06DB0` — in both cases immediately after clearing `I_MASK` and `I_STAT`.

The init at `0xBFC071A0` is *also* called directly, at `0xBFC06F8C`, from the kernel's
bring-up at `0xBFC06F28` — `SysInitMemory`, `EnqueueSyscallHandler`, `EnqueueIrqHandler(3)`,
`EnqueueTimerAndVblankIrqs(1)`, then this. That answers `48` §8's last question:
**`C0(12h)` does not call it; the boot path does, twice over and by two different routes**,
and the events are opened before any device is registered.

`0xBFC07370`'s zeroing of `0xA0009D70`-`0x9D7C` is the only code anywhere that would clear
the volume stamp, and nothing reaches it.

## 14. What this leaves

Group 3 is read. Settled here: the ten published slots and the device record; the memory
map and its four write-only words; `loadVolume` in full, with `48` §7a corrected; the path
table and the directory cache and both of their limits; `lookup`'s path walk, cursor and
wildcard; `A0(A4h)`'s inverted test; `A0(A5h)`'s seek-and-read and its five hangs; `read`'s
byte count; `firstfile`/`nextfile` and their shared cursor; `+0x40` as `chdir`; and the
init's two callers.

Not settled:

- **Spec `0x100`.** Group 2 found the driver undelivering it before every command and
  producing it nowhere; the file system opens five events and `0x100` is not among them, so
  group 3 does not explain it either. It is now a question with no group left to ask.
- **Event specs `0x10` and `0x40`** are opened and enabled by the init and tested by nothing
  in this subsystem (§9). Both belong to paths the file system does not take, so "for
  software" is the reading; nothing here establishes it.
- **Device flag bit `0x04`**, set only here.
- **Device entry point `+0x4C`**, which both devices that populate anything decline.
- What the word below the directory cache, at `0xA00091DC`, belongs to. `A0(A4h)` returns it
  for every name it cannot find (§7), so it is observable, but nothing in this subsystem
  writes it.
