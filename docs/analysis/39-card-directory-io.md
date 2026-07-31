# Analysis: The Directory's Transfers, the Lookup, and Opening an Existing File

Group 3 of `docs/analysis/32-memory-card-survey.md`, second half of the first part. This
finishes what [`38-card-directory.md`](38-card-directory.md) left open: the four routines
`open` reaches that were not read there, and everything they delegate to.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09c58 0xbfc09cdc   # open, existing file
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a754 0xbfc0a8b8   # the name lookup
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a43c 0xbfc0a4b4   # the comparator
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc089c0 0xbfc08b3c   # the directory read
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc08b3c 0xbfc08ffc   # the directory load
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc08ffc 0xbfc09144   # the chain repair
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09144 0xbfc091c0   # the blocking wait
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0895c 0xbfc089c0   # the other blocking wait
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09720 0xbfc098a8   # the directory write pass
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc098a8 0xbfc09914   # the directory write
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc08720 0xbfc0884c   # the two checksums
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0c0dc 0xbfc0c2e8   # A0(ABh)-A0(AEh)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d980 0xbfc0da60   # the B0 thunks
```

---

## 0. The thunks, first, because everything below is written in terms of them

`0xBFC0D980`-`0xBFC0DBD0` is a run of sixteen-byte stubs, all the same shape:

```
addiu $t2, $zero, 0xB0
jr    $t2
addiu $t1, $zero, <n>        # delay slot
```

That is a **tail call through a syscall vector**: `$t1` takes the function number, `jr`
reaches an address `j` cannot (project-state §3), and `$ra` is left alone so the vector's
own `jr $ra` returns to the original caller. The reference answers the region-crossing
problem the same way `trampolineA0` does, one thunk per callee.

Decoding the run gives every call target in this group:

| Thunk | Call | Thunk | Call |
| --- | --- | --- | --- |
| `0xBFC0D990` | `B0(20h)` `UnDeliverEvent` | `0xBFC0DA20` | `B0(4Eh)` `_card_write` |
| `0xBFC0D9F0` | `B0(47h)` `AddDevice` | `0xBFC0DA40` | `B0(4Dh)` `_card_info` |
| `0xBFC0DA00` | `B0(4Fh)` `_card_read` | `0xBFC0DB80` | `C0(1Ah)` set find mode |
| `0xBFC0DA10` | `B0(50h)` `_new_card` | `0xBFC0DB90` | `C0(1Dh)` get find mode |

So the directory layer is an ordinary client of the transport this project already has
(`docs/spec/29`-`32`). It queues `_card_read`/`_card_write`/`_card_info` and waits.

---

## 1. How it waits — and why `XFER-7b` is wrong

The transport is interrupt-driven and reports through five outcomes (`XFER-7`). The
directory layer is synchronous. The bridge is five words of kernel RAM and five A0 slots.

### The five flags

`0xA000B9D0`, five words, one per outcome. `resetState` (`0xBFC0884C`) clears all five and
then calls `0xBFC0C354`, which is four `UnDeliverEvent` calls:

```
UnDeliverEvent(0xF4000001, 0x0004)      # done
UnDeliverEvent(0xF4000001, 0x8000)      # failed
UnDeliverEvent(0xF4000001, 0x2000)      # a card not seen before
UnDeliverEvent(0xF4000001, 0x0100)      # timed out
```

Note the class: **`0xF4000001`**, not the `0xF0000011` the driver delivers on (`XFER-7`).
Both are conventionally "memory card". Nothing read so far delivers on `0xF4000001`, so
what these four undeliveries are for is not established — the flags below, not the events,
are what the waits actually test.

### The five slots

Reading the A0 master table at `0xBFC04300` (`docs/analysis/03`) for the entries that hold
the five one-line functions at `0xBFC0C220`-`0xBFC0C2C0`:

| Slot | Address | Sets | Then calls |
| --- | --- | --- | --- |
| `A0(A7h)` | `0xBFC0C220` | flag `0` | `0xBFC0B648` |
| `A0(A8h)` | `0xBFC0C248` | flag `1` | `0xBFC0B5A0` |
| `A0(A9h)` | `0xBFC0C270` | flag `2` | `0xBFC0B54C` |
| `A0(AAh)` | `0xBFC0C298` | flag `3` | `0xBFC0B5F4` |
| `A0(AEh)` | `0xBFC0C2C0` | flag `4` | `0xBFC0B394` |

Each is `flag = 1; tail-call a handler`. The driver calls the slot **through the A0
vector** immediately before delivering its event (`XFER-7`'s callback column).

**This contradicts `XFER-7b` and `PROTO-8`.** Both say the slots are user-installable and
that none is read, and leave all five on the unimplemented stub. They are read — by the
reference's own `"bu"` file system, which cannot complete a single transfer without them.
The stubs have to go before any of group 3 can work.

This is the third instance of the shape `DEV-2a` and `ABORT-3` record: a conclusion of
"nothing reads it" drawn from having read only the half of the system that writes it.

### The two waits

Both spin on the five flags with no timeout of their own — the transfer's timeout is
`SCHED-4b`'s one frame, and the scheduler's failure report is itself a flag.

`0xBFC0895C` returns **which** flag fired:

```
forever:
    for i in 0..4:
        if (flag[i] == 1) { resetState(); return i }
```

`0xBFC09144` returns whether it was the good one:

```
forever:
    if (flag[0] == 1) { resetState(); return 1 }
    for i in 1..4:
        if (flag[i] == 1) { resetState(); return 0 }
```

So flag `0` — `A0(A7h)` — is success, and the other four are failures. Everything below
calls `0xBFC09144` except the header read, which needs to tell flag `3` apart.

Both call `resetState` before returning, so the flags are consumed and the driver state is
cleared by the act of observing the result.

---

## 2. The frames

The whole geometry falls out of the code, and it agrees with `38`'s arithmetic:

| Frame | Contents | Read by | Written by |
| --- | --- | --- | --- |
| `0` | the header; bytes `0`,`1` are `'M'`,`'C'` | §3, §4 | — |
| `1`-`15` | the fifteen directory entries, one per frame | §4 | §7 |
| `16`-`35` | twenty words, cached at `0xA000B9E8` | §4 | — |
| `63` | written back with the header's own bytes | — | §4 |

Twenty frames of one word each, at the fixed position after the directory, is the card's
**broken-sector list**; `-1` in a slot means "none". Nothing in this group consults the
cache after filling it, so that reading is an inference from the layout, not from a use.

The device descriptor at `0xBFC0E3E4` sets the device's block size to `0x80` — one frame —
which is the first non-zero block size any device in this project has had.

### The two checksums

`0xBFC08720` and `0xBFC087C4` are the same unrolled loop over bytes `0`-`126`, XOR-ed
together into one byte. The first compares it against byte `127` and returns `1` on a
match; the second stores it into byte `127`. Every frame read is verified and every frame
written is stamped.

---

## 3. `0xBFC089C0` — what `open` actually calls

`38` called this "the directory read". It reads one frame and mostly delegates:

```
readDirectory(unit):
    chan = unit / 16
    buf  = 0xA000BE48 + chan * 0x80
    if (_card_read(unit, 0, buf) != 1) goto invalidate
    ev = waitWhichFlag()
    if (ev != 0):
        if (ev == 3) return loadDirectory(unit)     # tail call
        return 0
    if (buf[0] == 'M' && buf[1] == 'C') return 1
    if (autoFormat == 1) return format(unit)        # 0xBFC0B170, tail call
invalidate:
    for i in 0..14: bzero(&dir[chan][i], 0x20)
    for i in 0..19: broken[chan][i] = -1
    return 0
```

Three things.

- **A good header returns success without reading the directory at all.** The cache is
  reused. It is `loadDirectory` that fills it, and the only thing that reaches
  `loadDirectory` from here is flag `3`.
- **Flag `3` is `A0(AAh)`, the "card you have not seen" report.** So the cache is refilled
  exactly when the transport says the card changed, and on no other event. Everything else
  trusts a cache that may be arbitrarily old — the file system has no other invalidation.
- **A failure that is neither flag `0` nor flag `3` returns `0` and leaves the cache
  alone.** Only a refused `_card_read` and a bad header without auto-format invalidate. So
  a timed-out header read leaves a stale directory in place and reports failure.

`autoFormat` is the word at `0xA0009F90`, zeroed by the state init at `0xBFC088A0` and
swapped by `A0(ADh)` (`0xBFC0C1DC`), which stores its argument and returns the old value.
Off by default, so an unformatted card is a failure rather than a format.

---

## 4. `0xBFC08B3C` — the directory load

Five passes. The first three transfers, the last two are pure cache work, and the fifth is
another twenty transfers.

```
loadDirectory(unit):
    _new_card()                                  # B0(50h)
    buf = 0xA000BE48 + chan * 0x80
    if (_card_read(unit, 0, buf) != 1 || waitOk() == 0) goto invalidate
    if (buf[0] != 'M' || buf[1] != 'C'):
        if (autoFormat == 1) return format(unit)
        goto invalidate

    _new_card()
    _card_write(unit, 0x3F, buf)                 # the write test, result ignored
    waitOk()                                     # ignored too

    for i in 0..14:                              # pass 1: empty the cache
        bzero(&dir[i], 0x20); dir[i].state = 0xA0; dir[i].size = 0

    for i in 0..14:                              # pass 2: fifteen frames in
        if (_card_read(unit, i + 1, buf) != 1 || waitOk() == 0) goto invalidate
        if (verifyChecksum(buf) == 0) goto invalidate
        memcpy(&dir[i], buf, 0x20)

    for i in 0..14: repairChain(chan, i)         # pass 3, below

    refs[0..14] = 0                              # pass 4: reachability
    for i in 0..14:
        if (dir[i].state != 0x51 && dir[i].state != 0xA1) continue
        refs[i] += 1
        n = ceil(dir[i].size / 0x2000) - 1
        next = dir[i].next
        while (n > 0 && next != 0xFFFF):
            refs[next] += 1
            next = dir[next].next
            n -= 1
    for i in 0..14:                              # pass 5: free the unreachable
        if (refs[i] == 0):
            dir[i].size = 0; dir[i].state = 0xA0; dir[i].next = 0xFFFF

    for i in 0..19:                              # pass 6: the broken-sector list
        if (_card_read(unit, 0x10 + i, buf) != 1 || waitOk() == 0) goto invalidate
        if (verifyChecksum(buf) == 0) goto invalidate
        memcpy(&broken[i], buf, 4)               # four bytes of a 128-byte frame
    return 1

invalidate:
    for i in 0..14: bzero(&dir[i], 0x20)         # state becomes 0, not 0xA0
    for i in 0..19: broken[i] = -1
    return 0
```

- **It writes to the card before it has been asked to.** Frame `0x3F` gets the header's own
  128 bytes back, with no checksum fixup and with both the result and the completion
  ignored. That is a write test, and it means merely opening a file on a card touches it.
- **Thirty-six transfers.** Fifteen directory frames plus twenty list frames plus the
  header, each one a full request/schedule/interrupt-driven round trip with a blocking
  spin. At one channel serviced per frame (`SCHED-3`), a directory load is on the order of
  half a second of wall clock.
- **Nineteen of every twenty bytes read in pass 6 are discarded.** Four bytes are copied
  out of each 128-byte frame.
- **The failure path zeroes the entries instead of freeing them.** `bzero` leaves state `0`,
  which is not `0xA0`, so `& 0xF0` is `0x00` and `open`'s free-entry scan counts none of
  them. A card whose load failed reports "not enough free blocks" (`0x1C`) for every
  create, rather than "no card". The success paths are careful to write `0xA0`; this one is
  not.
- **Reachability seeds only on `0x51` and `0xA1`.** See §5 for why that is consistent.

---

## 5. `0xBFC08FFC` — the chain repair, and a dead store

```
repairChain(chan, i):
    st = low byte of dir[i].state
    if      (st == 0x51) bad = 0xA0      # a live file must not run through free blocks
    else if (st == 0xA1) bad = 0x50      # a deleted file must not run through live ones
    else return 0

    n = ceil(dir[i].size / 0x2000) - 1
    next = dir[i].next
    ok = 1
    while (n > 0 && next != 0xFFFF):
        if ((dir[next].state & 0xF0) == bad) { ok = 0; break }
        next = dir[next].next; n -= 1
    if (ok) return 0

    dir[i].name[0] = 0                   # the head only
    walk the chain again, setting every entry to state 0xA0, size 0, next 0xFFFF
    return 1
```

A file whose chain has been partly overwritten is destroyed rather than truncated, in the
cache. **Nothing writes the repaired directory back**, so the repair survives only until
the next load — and the card still holds the inconsistency.

`loadDirectory` stores `0x52` into a local array when `repairChain` returns `1`, and then
unconditionally zeroes that whole array four instructions later, before anything reads it.
The call is made for its side effect alone; the store is dead. It shares the array with
pass 4's `refs`.

### `0x51` is also a one-block file

`38` states that the only entry of a single-block file is marked `0x53`. It is the other
way round. In `open`'s create loop the head is written `0x51`, and `0x53` is written over
the **last** entry only when two or more blocks were claimed (`slti $1, $3, 0x2` guards
it). A one-block file therefore stays `0x51` with `next = 0xFFFF`.

That is what makes pass 4 above correct: seeding on `0x51` alone still reaches every live
file, because every live file's head is `0x51`. Had `38` been right, every one-block file
would be collected as unreachable on the next load.

---

## 6. `0xBFC0A754` — the lookup, and `C0(1Ah)`'s find mode

```
findEntry(unit, start, pattern):
    if (start >= 15) return -1
    chan = unit / 16
    for (i = start; i < 15; i++):
        want = (getFindMode() == 0) ? 0x51 : 0xA1
        e = &dir[chan][i]
        if (e->state != want) continue
        if (strlen(e->name) == 0) continue
        if (match(e->name, pattern) == 0) continue
        lastFound = i                     # 0xA0009F8C
        return i
    return -1
```

- **The state test is an exact word compare, not `& 0xF0`.** So the lookup finds heads and
  nothing else, which is what `open` wants and what makes `0x52`/`0x53` invisible to it.
- **`C0(1Ah)`/`C0(1Dh)` swap the lookup between live and deleted files.** Find mode `0` looks
  for `0x51`; anything else looks for `0xA1`, a deleted head. `0xA1` is `0xA0 | 1` — a free
  entry that still remembers it was the first block of something. That is an undelete
  path, and it is why `repairChain` bothers to validate deleted chains at all.
- **The mode is re-read on every iteration**, from inside the loop, through the syscall
  vector. Changing it from a callback mid-scan would change what the rest of the scan
  matches.
- `0xA0009F8C` records the last index found and is written on success only. Nothing read
  so far reads it back.

### `0xBFC0A43C` — the comparator takes wildcards

```
match(name, pattern):        # returns 1 on a match, 0 otherwise
    '?' in the pattern matches any one character
    both ends must terminate together
```

`0x3F` is `'?'`. It is tested against the **pattern** side only, so a `'?'` stored in a file
name is an ordinary character. A file name can therefore be opened by a pattern, and
`open` passes the caller's filename straight through as the pattern — `open("bu00:?????")`
opens whatever matches first. The name is compared over its whole length, not the `0x14`
bytes the entry reserves, because `strlen` gates the call.

---

## 7. `0xBFC098A8` — the directory write

```
writeDirectory(unit, marks):
    if (setjmp(jb) != 0) return 1                 # 0xBFC02240
    writePass(unit, jb, skipUnless0x52, marks)
    writePass(unit, jb, skipUnless0x51, marks)
    return 0

writePass(unit, jb, filter, marks):
    for i in 0..14:
        if (filter != NULL && filter(marks[i]) != 0) continue
        buf = 0xA000BE48 + chan * 0x80
        memcpy(buf, &dir[chan][i], 0x20)
        storeChecksum(buf)
        if (_card_write(unit, i + 1, buf) == 1 && waitOk() != 0) continue
        longjmp(jb, 1)                            # 0xBFC0227C
    if (cardInfo(unit) == 1 && waitOk() != 0) return 1
    longjmp(jb, 1)
```

The two filters are the two three-instruction functions at `0xBFC09890` and `0xBFC0989C`,
`(mark ^ 0x52) != 0` and `(mark ^ 0x51) != 0`. A non-zero result skips the entry, so the
first pass writes **only** the entries marked `0x52` and the second **only** those marked
`0x51`. `open`'s create path marks the head `0x51`, the continuation blocks `0x52`, and
everything it did not touch `0`.

- **The continuation blocks are committed before the head.** An interruption leaves the
  head still saying what it said before, so the half-written file does not exist rather
  than existing with a chain that goes nowhere. This is the only ordering decision in the
  subsystem that looks deliberate.
- **Untouched entries are never written.** Creating a file costs one frame per allocated
  block, not fifteen.
- **A failed frame write does not return — it `longjmp`s.** Same shape as `ioabort`
  (`ABORT-3`), and the only reason `writeDirectory` has a return value at all is that
  `setjmp` gives it one. `writePass` itself always returns 1.
- **Each pass ends with `A0(ABh)`**, `0xBFC0C0DC`: it sets `busy[chan] = 1`, issues
  `_card_info(unit)`, clears `busy[chan]` again and returns `0` if the request was refused,
  otherwise returns `1`. So both passes end with an info handshake, and a card that has
  gone away between the last frame and the handshake still fails the write. Two passes
  means two handshakes even when the second pass writes nothing.

### The rollback in `open` does not terminate

`38` records that a failed directory write is rolled back by walking the chain and freeing
every entry. The walk is at `0xBFC09BE4`:

```
sh   $16, 0x8($2)        # dir[i].next = 0xFFFF
lhu  $19, 0x8($2)        # i = dir[i].next        <- reads back what was just stored
sw   $9, 0x0($2)         # dir[i].state = 0xA0
bnez $19, back           # 0xFFFF is not 0
sw   $zero, 0x4($2)      # dir[i].size = 0
```

`$16` is `0xFFFF` on every path that reaches here — it was loaded with `0xFFFF` at
`0xBFC09BA8` to terminate the chain and is callee-saved across the `writeDirectory` call.
So the loop stores `0xFFFF`, reads `0xFFFF` back, and continues with index `0xFFFF`, whose
entry address is `0xA000BA88 + 0x1FFFE0` — two megabytes past the table. It never
terminates and it writes outside the directory the whole time.

The rollback is reachable by any card write failure, which is the ordinary case for a
write-protected or absent card. `HEAP-0` is the requirement that decides what to do with
it: the effect is a hang plus out-of-range stores, which is undefined behaviour rather than
an observable result, so the spec should implement the rollback as written in `38` — walk,
free, terminate — and say so in its own requirement.

---

## 8. `0xBFC09C58` — opening an existing file

The other half of `38`'s `open`, and the shortest thing in this group:

```
setFindMode(0)
idx = findEntry(fcb->unit, 0, name)
if (idx == -1) { fcb->error = 2; return 1 }
fcb->+0x24 = idx
fcb->+0x10 = 0
fcb->error = 0
fcb->size  = dir[chan][idx].size
return 0
```

- **Control block `+0x24` is the directory entry's index.** `FD-10` listed `+0x20` and
  `+0x24` as unaccounted for; `38` closed `+0x20`, and this closes `+0x24`. It is what
  group 3b's `read` and `write` will resolve a file offset through.
- **`+0x10` is cleared here and nowhere else in this group**, which is consistent with it
  being the current position but does not establish it.
- **`errno` is `2` for "not found"**, which is `ENOENT` under `FD-6`'s numbering — unlike
  `0x10`, `0x11` and `0x1C`, which are not.
- **The find mode is forced to `0` first**, so `open` can never open a deleted file however
  `C0(1Ah)` was left. Undeleting has to go through the directory API in group 4.

### `0x11` is "the file already exists"

`38`'s errno table calls `0x11` "the lookup path's failure". It is more specific than that:
the **create** path runs the same lookup first and sets `0x11` when it *succeeds*. Create
fails if a live file of that name is already there. The open-an-existing path's failure is
`2`, above.

---

## 9. What this leaves

Settled: the two directory transfers end to end, the frame geometry, the checksums, the
blocking wait and the five A0 slots it runs on, the lookup and its wildcards, the find
mode, `open`'s existing-file path, control block `+0x24`, and the errno assignments.

Not settled:

- `0xBFC0B170`, format, reached from both directory reads when `A0(ADh)` has been turned on.
- The five handlers behind the flag setters — `0xBFC0B394`, `0xB54C`, `0xB5A0`, `0xB5F4`,
  `0xB648`. The flag is set before they run, so the waits do not depend on them, but they
  are the rest of what an outcome means.
- `A0(ACh)` `0xBFC0C140` and `A0(AFh)` `0xBFC0C048`, and `0xBFC09914`, which resets both
  channels and loads both directories and is reached from none of the device's entry
  points.
- Why the undeliveries in `resetState` name class `0xF4000001` when the driver delivers on
  `0xF0000011`.
- What the twenty words of the broken-sector list are used for. Nothing in group 3a reads
  the cache after filling it.
- `read` (`0xBFC09D3C`) and `write` (`0xBFC0A080`) — group 3b — and the seven directory-API
  entry points at descriptor `+0x2C`-`+0x44` — group 4.
