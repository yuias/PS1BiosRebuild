# Specification: The CD-ROM's File System

Derived from [`docs/analysis/48-cdrom-file-system.md`](../analysis/48-cdrom-file-system.md)
and [`49-cdrom-directory.md`](../analysis/49-cdrom-directory.md). Group 3 of the three
`docs/analysis/43-cdrom-survey.md` names, and both of its halves at once — `48`'s `open`
and `read` are unreadable without `49`'s directory cache, and `49`'s cursor is written by
`48`'s `open`.

Group 1 (`docs/spec/37-cdrom-interrupts.md`) owns every register access; group 2
(`docs/spec/38-cdrom-commands.md`) owns issuing a command and finding out what happened.
**This group issues no command and touches no register.** It reaches the drive through
`A0(78h)`, `A0(7Ch)` and `A0(7Eh)`, and finds out what happened through `TestEvent` — so
apart from the vector crossings it is portable, which is what `43` predicted.

## CDF-1: Ten slots and eleven entry points

| Slot(s) | Name here | What |
| --- | --- | --- |
| `A0(96h)` | `psxAddCdRomDevice` | `AddDevice` of the `"cdrom"` record |
| `A0(54h)`, `A0(71h)` | `psxCdFsInit` | the init the boot path uses |
| `A0(56h)`, `A0(72h)` | `psxCdFsDeinit` | the deinit, and the device's `+0x48` |
| `A0(62h)` | `psxCdFsFirstFile` | the device's `+0x34`, published raw |
| `A0(63h)` | `psxCdFsNextFile` | the device's `+0x38`, published raw |
| `A0(64h)` | `psxCdFsSetDir` | the device's `+0x40`, published raw |
| `A0(A4h)` | `psxCdFileFirstSector` | a name's first sector |
| `A0(A5h)` | `psxCdReadSectors` | seek, then read *n* sectors |
| `A0(A6h)` | `psxCdWaitDrive` | one status byte, waited for |

The device record adds `psxCdFsOpen`, `psxCdFsClose` and `psxCdFsRead` at `+0x14`, `+0x1C`
and `+0x24`; every other entry point is the shared stub. `psxCdFsOpenEvents` and
`psxCdFsStartDriver` are internal (`CDF-16`), as are `loadVolume`, `loadDirectory`,
`findChildDirectory`, `resolveName` and `matchEntryName`.

**Three device entry points are also A0 slots, and they keep the device signature.** So
`A0(62h)` and `A0(64h)` take a file control block as their first argument that neither of
them reads, and `A0(63h)` takes one it stores and never loads. Reproduced: a caller reaching
these by slot number has to pass something, and what it passes is unobservable.

### CDF-1a: Two functions in the region are implemented by nothing

`0xBFC07370` (an init variant that zeroes the volume fields) and `0xBFC085D4` (a nine-try
`A0(85h)` with the same two waits `A0(A6h)` uses) are in no table, are the target of no
`jal`, and their addresses appear in no word of the image. They are not implemented here.
`0xBFC07370` is the only code anywhere that would clear the volume stamp, which is why
`CDF-14`'s disc-change trap has no escape.

## CDF-2: The state

Named rather than addressed — ours is a translation unit and the reference's block is at
`49` §3, which also records which of these are written and never read.

| Name | What |
| --- | --- |
| `g_sector` | one `0x800`-byte buffer: volume descriptor, then path table, then directory |
| `g_error` | the device's own error code |
| `g_event[5]` | handles for specs `0x10`, `0x20`, `0x40`, `0x80`, `0x8000` |
| `g_dirCache` | `CDF-7`'s directory entries |
| `g_dirCount` | how many are loaded |
| `g_dirNumber` | which directory they came from; `0` means none |
| `g_pathTable` | `CDF-6b`'s records |
| `g_pathCount` | how many are loaded |
| `g_pathTableBytes`, `g_pathTableLba`, `g_rootLba` | written by `loadVolume`, read by nothing |
| `g_stamp` | the loaded volume's identity |
| `g_currentDir` | the current directory, as a string |
| `g_fullPath` | `resolveName`'s assembled absolute path |
| `g_pattern` | the search pattern `firstfile` builds |
| `g_cursor` | the index the last successful match landed on |
| `g_listingDir` | the directory `firstfile` was listing |
| `g_listingFirst` | set by `firstfile`, cleared by `nextfile` |

`g_pathTableBytes`, `g_pathTableLba` and `g_rootLba` are kept because a third party could
read the reference's words, and because leaving them out would hide that the root's LBA is
computed and discarded. They are `PROTO-8`'s lesson applied deliberately: "nothing reads it"
is a claim about code that does not exist yet.

## CDF-3: Every diagnostic is `SystemError`, and ours returns

`48` §1 established that `A0(A1h)`'s table entry is the thunk that calls `A0(A1h)`, so in
the reference **every failure path in this subsystem hangs the machine** — nine of them,
five in `psxCdReadSectors` alone. `HEAP-9` already decided what we do about that family:
`A0(3Ah)`, `A0(9Ah)`, `A0(9Bh)` and `A0(A1h)` stay on the unimplemented stub, which returns.

The consequence is worth stating rather than discovering: **the code after each
`SystemError` call is dead in the reference and live here.** The reference's authors wrote
`SystemError('D', code); return -1` and the `return` never runs. Ours runs it, so this group
reports failures the reference can only hang on. That is a deviation, and it is `CDF-18`'s.

Diagnostics are emitted as `psxSystemError('D', code)` so the codes stay in the image and a
future `A0(A1h)` makes them visible: `0x0B`, `0x0C`, `0x16`, `0x17` from `psxCdReadSectors`,
`0x1F`, `0x20` from `psxCdWaitDrive`, and `0x29`, `0x2A` from `CDF-1a`'s dead function,
which is not implemented and so does not emit them.

## CDF-4: `A0(A6h)` — nine tries to ask, and an unbounded wait for the answer

```
psxCdWaitDrive():
    status = 0
    n = 9
    while (psxCdAsyncGetStatus(&status) == 0):
        if (--n <= 0) break
    if (n <= 0):
        psxSystemError('D', 0x1F)
        return -1
    forever:
        if (psxTestEvent(g_event[Done])  == 1) return status
        if (psxTestEvent(g_event[Error]) == 1):
            psxSystemError('D', 0x20)
            return -1
```

- **The nine bound the issuing, not the answer.** `A0(7Ch)` refuses with `0` while the
  driver is busy (`CDC-2a`), and that is what the retry is for. What bounds the reply is
  nothing.
- **The status byte is written asynchronously**, by `INT3` through the pointer this call
  passed (`CDC-11a`), so the value returned belongs to the command this call issued —
  provided the event that ended the wait belongs to it, which nothing checks.
- Every caller tests bit `0x10`, the shell-open bit, and nothing tests any other.

The reference's final `if (n > 0) goto loop; return status` is reproduced as the `forever`
above: `n` cannot be `<= 0` there, so the arm decides nothing. `CDC-11d`'s precedent — a
test whose two sides do the same thing becomes a comment, not a branch.

### CDF-4a: A failed status query reads as an open shell

Both failure paths answer `-1`, and `-1 & 0x10` is `0x10`. Every caller tests exactly that
bit, so **a drive that could not be asked is indistinguishable from a drive whose lid is
open** — and all four callers respond by reloading the volume. On a driver that is not
initialised, where `A0(7Ch)` refuses every time, that turns one unanswerable question into a
full `loadVolume` that then fails for the same reason.

## CDF-5: `A0(A5h)` — seek, read, and five ways to hang

```
psxCdReadSectors(count, lba, dest):
    for attempt in 0 .. 9:
        msf = bcdMsf(lba + 150)                                  # CDF-5a
        if (!issue(psxCdAsyncSeek, &msf)):                       # CDF-5b
            psxSystemError('D', 0x0B); return -1
        forever:
            if (psxTestEvent(g_event[Done]) == 1) break
            if (psxTestEvent(g_event[Error]) == 1):
                psxSystemError('D', 0x0C); continue outer
        if (!issue(psxCdAsyncRead, count, dest, 0x80)):
            psxSystemError('D', 0x0C); return -1
        forever:
            if (psxTestEvent(g_event[Done])    == 1) return count
            if (psxTestEvent(g_event[Error])   == 1):
                psxSystemError('D', 0x16); continue outer
            if (psxTestEvent(g_event[DataEnd]) == 1):
                psxSystemError('D', 0x17); return -1
    psxSystemError('D', 0x0C)
    return -1
```

### CDF-5a: The address is a BCD minute/second/frame triple

`lba + 150` — CD-DA's two-second pre-gap — split by `4500` and then by `75`, each field
packed one decimal digit per nibble into one byte, most significant field first. That is
`A0(78h)`'s parameter format (`CDC-8` passes `loc[0..2]` straight to the drive).

The reference computes `4500 * m` and `75 * s` as shift-and-add chains because the
multiplier is a constant; ours multiplies. The results are identical and `HEAP-0` is about
behaviour, not encoding.

### CDF-5b: `99999` bounds the issuing; nothing bounds the answer

Each command is offered up to `99999` times, because `CDC-2a` refuses with `0` while the
token is not idle. Once accepted, the wait for the answer is unbounded — it leaves only when
one of the three events is marked.

**The two waits are not the same set.** The seek waits on done and error; the read waits on
done, error and data-end. `0x10` and `0x40` are opened and enabled by `CDF-16` and tested by
neither, because both belong to paths a driver-transferred read never takes (`49` §9).

**Done means the `Pause` completed, not that a sector arrived.** For a read, `CDC-12b`
issues a `Pause` when the last sector has landed and its `INT2` delivers `0x20`. So one
`0x20` covers the whole transfer, which is why the per-sector `0x10` is not needed.

**An error retries the whole command, from the seek.** `continue outer` re-issues the seek
as well as the read, up to ten times in all. In the reference every one of those paths goes
through `SystemError` first and so is never reached; `CDF-3` is why ours reaches them.

### CDF-5c: The answer is the argument

The success path returns `count`, not what `A0(7Eh)` reported. `A0(7Eh)`'s answer is used
only as "was the command accepted". **A short read cannot be reported**, and the only caller
that compares — `psxCdFsRead` — therefore always agrees.

## CDF-6: `loadVolume` — the primary volume descriptor and the path table

```
loadVolume():
    if (psxCdReadSectors(1, 0x10, g_sector) != 1) return 0
    if (psxMemcmp(g_sector + 1, "CD001", 5) != 0) return 0
    g_pathTableBytes = word(g_sector + 0x84)
    g_rootLba        = leBytes(g_sector + 0x9E, 4)
    g_stamp          = word(g_sector + 0x50)
    g_pathTableLba   = word(g_sector + 0x8C)
    if (psxCdReadSectors(1, g_pathTableLba, g_sector) != 1) return 0
    for w in g_sector: g_stamp ^= w
    ... CDF-6b ...
    g_dirNumber = 0
    return 1
```

- **LBA `0x10` and `"CD001"` are ISO 9660's**, at the standard place and with the standard
  identifier, so the disc format is ISO 9660 read the ordinary way.
- **The second read is the type-L path table**, whose LBA is the descriptor's word at
  `0x8C`. The root directory is not read here at all — every directory including the root is
  reached through the path table (`CDF-7`).
- **The root record's extent is unaligned**, at descriptor offsets `0x9E`-`0xA1`, so it is
  assembled a byte at a time. It is little-endian like every other field; the byte-wise
  read is about alignment and not about byte order.

### CDF-6a: The stamp is the volume size xor the path table's first sector

`g_stamp` starts as the volume space size (descriptor offset `0x50`) and every word of the
loaded path table sector is xor'd into it. `psxCdFsOpen` copies it into the file control
block's `+0x04` and `psxCdFsRead` compares, so **"the same disc" means "the same total size
and the same first `0x800` bytes of path table"** — which two different discs can satisfy
and a rewritten one cannot.

### CDF-6b: The path table is the directory tree, and it is one sector

```
n = 1
while (rec[0] != 0 and n != 45 and rec < g_sector + 0x800):
    e = g_pathTable[n - 1]
    e.number = n                                  # written, read by nothing
    e.parent = rec[6] + rec[7]                    # CDF-6c
    e.lba    = leBytes(rec + 2, 4)
    copy rec[0] bytes of rec + 8 into e.name, terminated       # CDF-18a
    rec += rec[0] + 8 + (rec[0] & 1)
    n += 1
g_pathCount = n - 1
```

- **Directory numbers are one-based**, which is ISO's own convention and is what lets
  `g_dirNumber == 0` mean "nothing is cached".
- **Forty-four directories and one sector, and neither limit is reported.** The loop cannot
  distinguish "the table ended" from "the forty-fifth record arrived" from "the sector ran
  out", and `loadVolume` answers `1` for all three. `g_pathTableBytes` records how much
  there was and nothing consults it.
- The name field is `0x20` bytes, which holds ISO's 31-character maximum identifier and its
  terminator exactly. **This is the one structure here that cannot overrun**, and it is why
  `CDF-18a` does not apply to it.

### CDF-6c: The parent number is the sum of its two bytes

`rec[6] + rec[7]`, where the field is a little-endian sixteen-bit value, so the correct
expression is `rec[6] | rec[7] << 8`. It agrees for every parent below `256` and disagrees
above — and `CDF-6b` stops at forty-four directories, so no parent can reach `256`.

Reproduced as written. It is exact arithmetic with no undefined behaviour, the input that
would expose it cannot occur, and rewriting it would leave the code disagreeing with the
reference for a reason a reader could not check.

`findChildDirectory(parent, name)` walks the table linearly and answers the first record
whose `parent` matches and whose name `strcmp`s equal, as **`index + 1`** — the child's own
one-based number. `-1` when nothing matches, including when `g_pathCount` is zero.

## CDF-7: The directory cache — forty entries of one sector

```
loadDirectory(n):
    if (n == g_dirNumber) return 1                                   # already cached
    if (psxCdReadSectors(1, g_pathTable[n - 1].lba, g_sector) != 1) return -1
    rec = g_sector; i = 0
    while (rec[0] != 0):
        g_dirCache[i].lba  = leBytes(rec + 2, 4)
        g_dirCache[i].size = leBytes(rec + 10, 4)
        copy rec[0x20] bytes of rec + 0x21 into g_dirCache[i].name, terminated
        rec += rec[0]; i += 1
        if (rec >= g_sector + 0x800 or i >= 40) break
    g_dirNumber = n; g_dirCount = i
    return 1
```

- **One sector, forty entries, and both truncations answer success.** Forty is
  `(0xA00095B0 - 0xA00091F0) / 0x18` in the reference — the entry array runs up to the path
  table's base and stops because it collides with it.
- **The cache is keyed on the directory number alone.** Nothing invalidates it when the disc
  changes; `loadVolume` setting `g_dirNumber = 0` is the only invalidation there is, and it
  runs only when `psxCdWaitDrive` reports the shell open. A disc swapped without the lid
  opening leaves a directory cached from the previous one, and only `psxCdFsRead`'s stamp
  comparison catches that.
- **A directory whose first record has length zero caches as empty and succeeds**, and
  `g_dirNumber` is written on that path too, so the empty result sticks.

### CDF-7a: The entry is `0x18` bytes with a hole, and the hole is load-bearing

| Offset | Field |
| --- | --- |
| `+0x00` | never written, never read |
| `+0x04` | the file's first sector |
| `+0x08` | its size in bytes |
| `+0x0C` | its name |

The name field is twelve bytes — eleven characters — but the loader bounds nothing, so a
longer string runs into the next entry's four-byte hole before it reaches a field anyone
reads. **Fifteen characters is the real limit.** ISO 9660 level 1's longest possible name is
`"12345678.123;1"`, fourteen, so a level 1 disc always fits and a level 2 disc corrupts its
own cache.

**The cache is one flat array of `40 * 0x18 + 4` bytes with accessors, not an array of
structs.** A struct array would make the spill from entry *n* into entry *n+1* an
out-of-bounds write on a subobject — undefined in C++ and exactly the kind of thing
`CHAIN-2a` warns cannot be caught below the emulator. The four trailing bytes stand in for
the reference's fortieth-entry spill into the path table, which lands on the path record's
write-only `number` field and is harmless there.

### CDF-7b: `loadDirectory` fails with `-1` and `resolveName` tests `0`

`loadDirectory` never returns `0`, so `resolveName`'s guard never fires. A directory the
drive could not read therefore falls through to a scan of whatever the cache still holds —
with `g_dirCount` left from the *previous* directory, so the scan is over stale entries and
can succeed.

Reproduced: the outcome is a lookup answering an entry from the wrong directory, which is an
observable result and not undefined behaviour.

## CDF-8: `resolveName` — the path walk, the cursor and the wildcard

```
resolveName(start, name):
    if (name[0] == '\\'): g_fullPath = name
    else:                 g_fullPath = g_currentDir + "\\" + name
    dir = 1; parts = 0; p = g_fullPath + 1
    forever:
        component = characters of p up to '\\' or NUL
        if (the terminator was NUL) break
        p += 1
        dir = findChildDirectory(dir, component)
        if (dir == -1): component = ""; break
        parts += 1
        if (parts >= 8) break
    if (parts >= 8 or component == "") return -1
    if (loadDirectory(dir) == 0) return -1                     # CDF-7b: never true
    for i in start .. g_dirCount - 1:
        if (matchEntryName(g_dirCache[i].name, component)):
            g_cursor = i
            return i
    return -1
```

- **Separators are backslashes**, not slashes.
- **A relative name is joined to `g_currentDir` unconditionally**, so with the initial empty
  current directory the result is `"\NAME"` — which is why the walk starts one character in.
- **Eight components, counted after the walk rather than during it.** `parts` counts only
  components that were followed by a separator, so seven directories and a file pass and
  eight directories and a file do not.

### CDF-8a: The cursor is global, and `open` writes it

`g_cursor` is written by **every** successful `resolveName`, `psxCdFsOpen`'s included. So an
`open` between two `nextfile` calls moves the listing.

This is the memory card's defect exactly (`DAPI`), in code that shares nothing with it. Both
are reproduced, and the coincidence is recorded rather than unified: they are two
implementations that happen to agree, not one.

## CDF-9: `matchEntryName` — `'?'` matches anything, and one is enough

```
matchEntryName(entryName, pattern):
    i = 0
    while (entryName[i] != 0):
        if (pattern[i] != '?' and pattern[i] != entryName[i]) return 0
        i += 1
    return (pattern[i] == 0 or pattern[i] == '?')
```

- **The wildcard is in the caller's name**, matching any character of the entry's, so there
  is no way to ask for a literal `'?'`. Same as the memory card's (`DIR-10a`).
- **A pattern may be longer than the entry only if the excess begins with `'?'`, and one is
  enough** — the compare returns as soon as the entry runs out. So `"AB?"`, `"AB??"` and
  twenty `'?'`s all match `"AB"`. That is what makes `CDF-14`'s padding work.
- An entry whose name is empty matches an empty pattern or a pattern starting with `'?'`.
  ISO's `"."` record has a one-byte name of `0x00`, so it is such an entry.

## CDF-10: `A0(A4h)` — the same answer, tested against the wrong value

```
psxCdFileFirstSector(name):
    if (psxCdWaitDrive() & 0x10):
        if (loadVolume() == 0): g_error = 0x10; return -1
    index = resolveName(0, name)
    if (index == 0): g_error = 2; return -1                    # the reference's test
    if (index < 0):  return -1                                 # CDF-18b
    return g_dirCache[index].lba
```

`resolveName` reports failure as `-1`. `psxCdFsOpen` tests `== -1` and is right;
**`A0(A4h)` tests `== 0`**, which is wrong in both directions. The half that is reproduced
is entry `0` being reported missing — in a well-formed ISO directory that is the `"."`
record, so no real file is lost. The half that is not is `CDF-18b`'s.

**The name is passed through unchanged** — no upper-casing and no `";1"`, both of which
`psxCdFsOpen` does. So `A0(A4h)("system.cnf")` and `open(fcb, "system.cnf", …)` do not look
for the same thing, and only the second finds it.

## CDF-11: `psxCdFsOpen` — upper-case, `";1"`, and a stamp over the unit number

```
psxCdFsOpen(fcb, name, mode):
    if (psxCdWaitDrive() & 0x10):
        if (loadVolume() == 0): fcb->error = 0x10; return -1
    copy = toupper(name), truncated to 31 characters           # CDF-18a
    if (copy contains no ';'): strcat(copy, ";1")
    index = resolveName(0, copy)
    if (index == -1): fcb->error = 2; return -1
    fcb->position = 0
    fcb->error    = 0
    fcb->size     = g_dirCache[index].size                     # +0x20
    fcb->head     = g_dirCache[index].lba                      # +0x24
    fcb->unit     = g_stamp                                    # +0x04
    return 0
```

- **`";1"` is appended only when the name has no `';'` at all**, so `"SYSTEM.CNF"` and
  `"SYSTEM.CNF;1"` are the same file and `"X;"` is left alone.
- **`+0x24` holds the first sector here and a directory entry index on the memory card**
  (`DIR-9d`). Two devices, two meanings, one offset — safe because only the owning device
  reads it back, and recorded because the layout looked settled.
- **`+0x04` is overwritten.** `FILE-2a` and `SIO-5a` established that word as the unit
  number the filename's device prefix carried; this puts the volume stamp there and
  `psxCdFsRead` compares it. **The unit number is gone from that block afterwards**, and
  nothing on this device needs it.
- `mode` is read by nothing. It reaches the control block's `flags` through `FILE-2a`'s
  caller, which is what marks the block in use.

## CDF-12: `psxCdFsClose` returns `0` and looks at nothing

Three instructions in the reference: it stores its argument to a stack slot no one allocated
and returns `0`. **A `"cdrom"` file is never closed in any sense the device notices**, so
`+0x04` and `+0x24` survive it and `FILE-7`'s "close frees the descriptor even when the
device's close fails" has nothing here that can fail.

The store is not reproduced. Its destination is outside any object we own, which is
`HEAP-0`'s undefined-behaviour half, and nothing can observe it.

## CDF-13: `psxCdFsRead` — whole sectors in, a clamped count out

```
psxCdFsRead(fcb, dest, length):
    if (length % 0x800 != 0)         { fcb->error = 0x16; return -1 }
    if (fcb->position % 0x800 != 0)  { fcb->error = 0x16; return -1 }
    if (fcb->position >= fcb->size)  { fcb->error = 0x16; return -1 }
    if (psxCdWaitDrive() & 0x10):
        if (loadVolume() == 0)       { fcb->error = 0x10; return -1 }
    if (g_stamp != fcb->unit)        { fcb->error = 0x10; return -1 }
    sectors = length / 0x800
    lba     = fcb->head + fcb->position / 0x800
    if (psxCdReadSectors(sectors, lba, dest) != sectors)
                                     { fcb->error = 0x10; return -1 }
    n = min(length, fcb->size - fcb->position)
    fcb->position += n
    return n
```

- **Everything is measured against `0x800`** — the length, the position and the file's own
  size — so a one-byte read is an error rather than a short read. The memory card, by
  contrast, silently moves a whole frame for a one-byte request (`FIO-4`).
- **Reading past the end is `-1`, not `0`**, so a caller looping until `read` returns `0`
  never terminates. `fcb->position >= fcb->size` is the test, so a read that starts exactly
  at the end fails rather than returning nothing.
- **The transfer is whole sectors and the count is clamped to the file.** A read of `0x800`
  bytes near the end moves a full sector into the caller's buffer — which is `length` bytes
  and so large enough — and reports fewer. **The device writes past the end of the file and
  says it did not.** No buffer is overrun; only the count is a lie.
- **A disc change between `open` and `read` is caught**, and reported as `0x10` — the same
  code as "the shell is open", which is the only other way to get it.
- The reference's sector count is a signed division by `0x800` with the usual round-toward-
  zero fixup. The remainder was refused two lines earlier, so it is exact.

## CDF-14: `firstfile` and `nextfile` — one cursor, and a disc change with no way back

```
psxCdFsFirstFile(fcb, name, entry):
    if (loadVolume() == 0): g_error = 0x10; return 0
    if (name is empty):
        g_pattern = twenty '?'
    else:
        g_pattern = toupper(name) up to NUL or '*', truncated to twenty   # CDF-18a
        if it stopped at '*': pad with '?' to twenty
    g_cursor = 0
    g_listingFirst = 1
    r = psxCdFsNextFile(fcb, entry)
    g_listingDir = g_dirNumber
    return r

psxCdFsNextFile(fcb, entry):
    if (psxCdWaitDrive() & 0x10):
        was = g_stamp
        if (loadVolume() == 0):  g_error = 0x10; return 0
        if (was != g_stamp):     g_error = 0x10; g_stamp = was; return 0
    if (g_listingFirst == 0 and g_dirNumber != g_listingDir) return 0
    g_listingFirst = 0
    i = resolveName(g_cursor + 1, g_pattern)
    if (i == -1): g_error = 2; return 0
    g_cursor = i
    entry->attributes = 0                          # +0x14
    entry->size       = g_dirCache[i].size         # +0x18
    entry->head       = g_dirCache[i].lba          # +0x20
    strcpy(entry->name, g_dirCache[i].name)        # +0x00
    return entry
```

- **The directory entry is the memory card's layout** — name at `+0x00`, attributes at
  `+0x14`, size at `+0x18`, first sector at `+0x20`. `+0x1C`, the link the card's listing
  writes, is not written here.
- **`'*'` is a prefix wildcard and it works by padding** to twenty `'?'`, which `CDF-9`'s
  rule then matches against a shorter name. An empty name becomes twenty `'?'` and matches
  everything.
- **`firstfile` sets the cursor to `0` and `nextfile` searches from `cursor + 1`, so entry
  `0` can never be listed.** In an ISO directory that is the `"."` record; `".."`, at index
  `1`, is listed.
- **`g_listingDir` notices that the directory changed, not that the position did.**
  `CDF-8a`'s shared cursor is therefore invisible to it.
- **A disc change permanently breaks the listing.** The comparison reports `0x10` and then
  writes the *old* stamp back over the freshly loaded one, so the next call reloads the new
  disc, compares against the restored value and fails the same way. Nothing in this group
  clears it; only `psxCdFsOpen` or `psxCdFsRead`, which write the stamp through `loadVolume`
  and leave it, can. Reproduced — it is an observable result, and `CDF-1a`'s unreachable
  function is the only code that would have undone it.
- **`fcb` is unread by both.** `firstfile` forwards it; `nextfile` stores it and never loads
  it back.

## CDF-15: `+0x40` sets the current directory and validates nothing

```
psxCdFsSetDir(fcb, name):
    g_currentDir = toupper(name), truncated to 127 characters   # CDF-18a
    return loadVolume()
```

- **No lookup and no existence check.** What it returns is whether a disc is readable, not
  whether the path is, so a `chdir` to a directory that is not there succeeds and every
  later `open` fails with "no such file".
- **An empty name resets to the root**, because the terminator is written unconditionally.
- The string is read only by `resolveName`, and only for names that do not begin with `\`.

This closes half of `project-state`'s "what `+0x40` and `+0x4C` are for". `+0x4C` is
declined by this device too and stays open.

## CDF-16: The init, the deinit, and two unbalanced critical sections

```
psxCdFsOpenEvents():
    psxEnqueueCdIntr()                                          # A0(A2h)
    for spec in (0x10, 0x20, 0x40, 0x80, 0x8000):
        g_event[i] = psxOpenEvent(0xF0000003, spec, 0x2000, 0)
    for h in g_event: psxEnableEvent(h)
    psxExitCriticalSection()
    g_currentDir = ""

psxCdFsStartDriver():
    psxCdFsOpenEvents()
    while (psxCdInitDriver() == 0) {}                           # A0(95h)

psxCdFsInit():                                                  # A0(54h), A0(71h)
    psxCdFsStartDriver()
    spin 50000 times
    loadVolume()

psxCdFsDeinit():                                                # A0(56h), A0(72h), +0x48
    psxEnterCriticalSection()
    for h in g_event: psxCloseEvent(h)
    psxDequeueCdIntr()                                          # A0(A3h)
```

- **Mode `0x2000` is marking, not callback**, so everything above polls `TestEvent`.
  `EVT-*`'s "`OpenEvent` leaves the event disabled" is why the second loop exists.
- **The init exits a critical section it never entered and the deinit enters one it never
  exits.** Only deinit-then-init balances; init alone enables interrupts whatever its caller
  wanted, and deinit alone leaves them off. Reproduced — both are `syscall`s with observable
  effects on `Status`, not undefined behaviour.
- **Resetting the current directory is the only initialisation any of `CDF-2`'s state
  gets.** The path table, the cache and the counts are first written by `loadVolume`.
- **`A0(95h)` is polled without a bound**, and `CDC-4c` established that the init reports
  failure once and then succeeds, so the loop is what makes that recoverable.
- **The 50000-iteration spin is a delay with no observable purpose.** It is reproduced as a
  loop the compiler cannot remove, because removing it changes how long the drive has after
  `A0(95h)` before `loadVolume` reads a sector, and nothing here establishes that the drive
  does not need it.

### CDF-16a: `psxCdFsOpenEvents` is called twice by two routes

The reference's boot calls `psxCdFsOpenEvents` directly from its kernel bring-up — right
after `EnqueueTimerAndVblankIrqs(1)` and before any device exists — *and* calls
`psxCdFsInit`, which calls it again through `psxCdFsStartDriver`. **Five more events are
opened on the second call and the first five handles are lost**, because `g_event` is
overwritten and nothing closes them.

This answers `48` §8's "whether `C0(12h)`'s init or something else calls it": **`C0(12h)`
does not**, and the boot does, twice.

Our `kernelInit` does not call it. `A0(96h)` does not either — `CDF-17`. Reproducing a leak
of five event descriptors on a table we size ourselves (`EVT-*`) would cost a fifth of it for
no observable gain, and the boot path that does it is not ours to reproduce. **This is a
deviation and it is `CDF-18c`.**

## CDF-17: `A0(96h)` registers the device, and `C0(12h)` calls it

Four instructions: `psxAddDevice(&kCdRomDevice)`.

> **Corrected by `docs/spec/40-gets-and-exit.md` `STD-5`.** This requirement used to say
> that no thunk anywhere in the reference loads function number `0x96`, and that the
> device therefore exists only when software asks for it. It is wrong twice over:
> `C0(12h)` calls `A0(96h)` and `A0(97h)` at the end of the file-system init, through
> kernel thunks at `0x6AA0` and `0x6AB0`. The grep behind the claim covered the **ROM**,
> and the kernel has to be disassembled from its own slice at its own VMA
> (`docs/analysis/50` §5). `CON-1` had it right and said so.

So `"cdrom"` is registered by the boot, like `"tty"`, and `A0(96h)` is published for
software that wants a second one — which `STD-5a` says it will get, because nothing
deduplicates.

The record:

| Field | Value |
| --- | --- |
| `name` | `"cdrom"` |
| `flags` | `0x14` |
| `block_size` | `0x800` |
| `description` | `"CD-ROM"` |
| `open`, `close`, `read` | `CDF-11`, `CDF-12`, `CDF-13` |
| `firstfile`, `nextfile` | `CDF-14` |
| `op40` | `CDF-15` |
| `deinit` | `CDF-16` |

Everything else, `init` at `+0x10` included, is the shared stub. **The device's `init` does
nothing** — what sets this subsystem up is `CDF-16` and is not reached through `AddDevice`.

`flags` is `kPsxDeviceBlock | kPsxDeviceDirect`. Bit `0x04` is set by no other device
analysed and read by nothing; it is carried because `FILE-3` already defines it and a
third-party driver could test it.

## CDF-18: Deviations

### CDF-18a: Every copy is bounded, and the excess is dropped

The reference bounds **none** of five string copies: `open`'s upper-casing into a `0x20`-byte
stack buffer, `resolveName`'s assembled path and its component buffer, `firstfile`'s pattern,
and `setDir`'s current directory. Each overruns into another object, which is `HEAP-0`'s
undefined-behaviour half and is not reproduced.

Every copy here stops at its buffer and terminates. **The excess is dropped silently** —
which is what the reference would do if its buffers had happened to be long enough, and
which adds no success or failure the reference cannot produce. A name too long to fit simply
fails to match anything, which is the same outcome a caller sees for a name that is not
there.

The buffer lengths are the reference's: `0x20` for `open`'s copy, `0x80` for the assembled
path and the current directory, `0x2C` for a path component, twenty characters for the
pattern, and `CDF-7a`'s sixteen for a cached entry's name.

### CDF-18b: `A0(A4h)` refuses `-1` instead of reading below the cache

`CDF-10`'s test lets `-1` through, and the reference then reads
`g_dirCache[-1].lba` — a word below the array. That is undefined behaviour with no result
worth having, so ours returns `-1`.

The half of the defect that *is* a result — entry `0` reported missing — is reproduced.
`HEAP-0`'s two categories, in one function.

### CDF-18c: The events are opened once

`CDF-16a`. The reference's boot opens ten event descriptors and keeps five. Ours opens five.

### CDF-18d: Diagnostics return

`CDF-3`. The reference's nine `SystemError` calls never return, so the error returns after
them are dead code. `HEAP-9` keeps `A0(A1h)` on a stub that returns, so ours are live and
this group can report failures the reference can only hang on.

### CDF-18e: Two dead functions are not implemented

`CDF-1a`.

## CDF-19: What is target-only

`src/boot/cdrom_fs.cpp` holds everything above and is built by `tests/` as well.
`src/boot/cdrom_fs_rom_shim.cpp` holds the vector crossings, and `tests/cdrom_fs_stub.cpp`
replaces it:

The pseudocode above names the plain functions; the implementation reaches every one of
them through the `psxRom*` wrapper `SYS-11b` requires, as `card_directory.cpp` does.

| In the shim | Why |
| --- | --- |
| `psxRomCdAsyncSeek`, `psxRomCdAsyncRead`, `psxRomCdAsyncGetStatus` | A0 vector crossings into group 2 |
| `psxRomOpenEvent`, `psxRomEnableEvent`, `psxRomCloseEvent`, `psxRomTestEvent` | B0 vector crossings |
| `psxRomEnqueueCdIntr`, `psxRomDequeueCdIntr`, `psxRomCdInitDriver` | A0 vector crossings |
| `psxRomEnterCriticalSection`, `psxRomExitCriticalSection` | `syscall` — both already exist |
| `psxRomAddDevice` | B0 vector crossing — already exists |
| `psxRomSystemError` | A0 vector crossing |

### CDF-19a: A buffer the drive filled must be read uncached

`A0(7Eh)` delivers a sector by **DMA**, which writes RAM and leaves the cache holding
whatever was there before. On this CPU nothing invalidates it, so a cached read of the
buffer can see stale bytes — and the kernel zeroing `.bss` at boot is enough to put those
lines in the cache.

**The reference has the same requirement and meets it by construction**: every buffer
address in this subsystem is a `0xA000xxxx` one (`docs/analysis/49` §3), which is kseg1 and
therefore uncached. Ours are ordinary objects, so the alias is applied explicitly —
`psxRomUncachedAlias` in the shim, the identity on a host — and `g_sector` is read through
it everywhere.

It reaches callers too: `psxCdFsRead` passes the caller's `dest` to the driver unchanged,
exactly as the reference does, so **a caller that reads its own buffer through a cached
address sees stale data**. The reference does not defend against that either; on a PS1 the
convention is that such buffers are addressed uncached in the first place. The self-test's
check reads through the alias for this reason, and it is how the requirement was found.

`SYS-11a`: the shim is ROM-resident and has to be — `cdrom_fs.cpp` calls into it and a `jal`
cannot cross between ROM and the relocated kernel. `PSX_ROM_UNIT` goes on both.

**The stub's `psxCdReadSectors` is not stubbed.** `psxCdReadSectors` is `CDF-5`, which is
logic worth testing; what the stub replaces is the three A0 calls under it and `TestEvent`,
so the retry counts, the BCD conversion and the three-way wait all run on the host.

## CDF-20: Verification

| Layer | What it covers here |
| --- | --- |
| `tests/test_cdrom_fs` | the volume parse, the path table, the cache, `resolveName`, `matchEntryName`, all eleven entry points, and `CDF-5` against a synthetic ISO image in memory |
| `tools/checkimage.py` | the ten pinned slots, and that `cdrom_fs.cpp` and its shim are ROM-resident |
| `tools/runimage.py` | `CDF-20a` |

The host test builds an ISO image as a byte array — a primary volume descriptor, a path
table and two directories — and hands it to the stub a sector at a time. That makes every
format claim above testable without a disc: the `"CD001"` check, the unaligned root extent,
the stamp, the forty-entry and forty-four-directory truncations, `CDF-6c`'s sum, `CDF-7a`'s
fifteen-character limit, the eight-component depth, the wildcards, and the cursor `open` and
`nextfile` share.

### CDF-20a: The self-test opens and reads a file on a real disc

Step 17: `psxAddCdRomDevice`, the five events, the driver, `loadVolume`, then
`open("cdrom:SYSTEM.CNF;1")` through the ordinary `FILE-8` path, one `read` of `0x800`
bytes and a `close`. `tools/makeiso.py` builds the disc — the smallest ISO 9660 this group
can read — and `tools/runimage.py` mounts it, so neither the part nor the format is a fake.

**The step does not go through `A0(54h)`, and that is the whole difficulty.** `psxCdFsInit`
polls `A0(95h)` until it answers non-zero, and on this emulator that loop does not converge
in useful time: each call re-issues `Init` and clears every pending cause on the way in,
while the drive's `INT2` lands about 240000 iterations later and the poll gives up at 30000
(`CDC-4c`). Measured with the loop in a step, one run escaped after about 880 calls and
another had not escaped after eight minutes.

So the step assembles `A0(54h)` out of its parts and bounds the one wait that matters:

| Part | How the step reaches it | What bounds it |
| --- | --- | --- |
| the five events, and the chain nodes | `psxCdFsOpenEvents`, called indirectly | nothing to bound |
| the driver's init | `A0(95h)` once, answer discarded | `CDC-4c`'s rule: the first command the driver **accepts** is the first proof the `Init` completed, and `A0(7Ch)` is polled for that under `kDeliveryPollLimit` |
| the volume | `psxCdLoadVolume`, called indirectly | its own retry counts |

`psxCdFsOpenEvents` is ROM-resident and not a published slot, so the self-test reaches it
through a register rather than a `jal` — the same indirect call `AddDevice` already makes
into a device's `init`. Nothing new is published: `A0(54h)` remains the only route the
reference has.

What the step proves that `tests/test_cdrom_fs.cpp` cannot: `A0(96h)`'s descriptor reaches
`FILE-8`'s dispatch, `A0(A5h)`'s BCD address is one a drive accepts, `CDF-6`'s parse runs
against an image a standard tool would also accept, `CDC-7`'s driver-transferred read lands
`0x800` bytes in RAM by DMA, and `CDF-13`'s clamp answers **23** for a 23-byte file whose
whole sector arrived.

### CDF-20b: Three things the step found

None of them is in this group's own code, and all three are now in the tree:

- **`CDF-19a`.** The first version read its buffer cached and saw the zeroes `.bss` left.
- **`CDC-17` left an outstanding command.** It proved the driver alive by issuing `GetStat`
  until one was accepted, then removed the chain nodes — while that last `GetStat`'s `INT3`
  was still in flight. It now waits for the byte `INT3` writes, and then **masks `I_STAT`
  bits 2 and 3**, because the dequeue alone leaves the drive able to raise an interrupt
  that nothing will acknowledge. An unacknowledged source is taken before every
  instruction forever, and `SELF-6`'s trap then stops the next `syscall` retiring; nothing
  posts, so it reads as a hang in whatever ran next. `A0(95h)` unmasks both again, which is
  why step 17 can still use the drive.
- **A marker written after the command it waits for.** The wait for `INT3` set its sentinel
  *after* the accepted `A0(7Ch)`, and `INT3` answers a `GetStat` almost at once — so the
  sentinel landed on top of the byte and the wait never ended. It goes in before the issue.

## CDF-21: Requirement summary

| ID | Requirement |
| --- | --- |
| CDF-1 | Ten slots, eleven entry points, three published both ways. |
| CDF-1a | Two functions in the region are reachable from nothing and are not implemented. |
| CDF-2 | The state, including three words written and read by nothing. |
| CDF-3 | Every diagnostic is `SystemError`, which hangs in the reference and returns here. |
| CDF-4 | `A0(A6h)`: nine tries to ask, an unbounded wait for the answer. |
| CDF-4a | Its failure return has the shell-open bit set, so an unanswerable drive reads as an open lid. |
| CDF-5 | `A0(A5h)`: seek, read, ten outer attempts, five diagnostics. |
| CDF-5a | The address is a BCD MSF triple, `lba + 150`. |
| CDF-5b | `99999` bounds the issuing; the waits are unbounded, and `0x10`/`0x40` are never tested. |
| CDF-5c | The answer is the requested count, so a short read cannot be reported. |
| CDF-6 | `loadVolume`: LBA `0x10`, `"CD001"`, then the type-L path table. |
| CDF-6a | The stamp is the volume size xor the path table's first sector. |
| CDF-6b | Forty-four directories, one sector, and no truncation is reported. |
| CDF-6c | The parent number is the sum of its two bytes, and is reproduced. |
| CDF-7 | The directory cache: forty entries of one sector, keyed on the number alone. |
| CDF-7a | `0x18` bytes with a four-byte hole; fifteen characters fit; a flat array, not a struct array. |
| CDF-7b | `loadDirectory` fails with `-1` and its caller tests `0`, so a failure scans stale entries. |
| CDF-8 | `resolveName`: backslashes, eight components, and an unconditional join to the current directory. |
| CDF-8a | The cursor is global and `open` writes it — the memory card's defect, made twice. |
| CDF-9 | `'?'` matches anything, and one trailing `'?'` matches the whole tail. |
| CDF-10 | `A0(A4h)` tests the lookup's answer against `0` where `open` tests `-1`. |
| CDF-11 | `open`: upper-case, `";1"`, and the stamp over the unit number. |
| CDF-12 | `close` returns `0` and looks at nothing. |
| CDF-13 | `read`: whole sectors in, a count clamped to the file out. |
| CDF-14 | `firstfile`/`nextfile`: `'*'` padding, entry `0` never listed, and a disc change with no way back. |
| CDF-15 | `+0x40` sets the current directory and validates nothing. |
| CDF-16 | The init, the deinit, and two unbalanced critical sections. |
| CDF-16a | The reference's boot opens the five events twice and keeps the second set. |
| CDF-17 | `A0(96h)` registers the device, and `C0(12h)` calls it -- corrected by `STD-5`. |
| CDF-18a | Every string copy is bounded and the excess is dropped. |
| CDF-18b | `A0(A4h)` refuses `-1` instead of reading below the cache. |
| CDF-18c | The events are opened once. |
| CDF-18d | Diagnostics return, so this group's error paths are live. |
| CDF-18e | The two dead functions are not implemented. |
| CDF-19 | The shim holds thirteen vector crossings and two `syscall`s; everything else is portable. |
| CDF-20 | Host tests drive a synthetic ISO image through every entry point. |
| CDF-19a | A buffer the drive filled by DMA must be read through the uncached alias. |
| CDF-20a | The self-test opens and reads a file on a real disc, assembling `A0(54h)` out of its parts so every wait is bounded. |
| CDF-20b | Three defects the step found, none of them in this group: `CDF-19a`, `CDC-17`'s outstanding command, and a sentinel written after its command. |
