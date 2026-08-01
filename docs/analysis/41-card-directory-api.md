# Analysis: The Directory API — the Seven Entry Points, and Format

Group 4 of `docs/analysis/32-memory-card-survey.md`, and the last of the memory card. It
is two layers rather than one: eight kernel dispatchers that `FILE-14` recorded as
"reserved and reached by nothing", and the six memory-card entry points behind them.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x35ac 0x3744   # B0(40h), B0(59h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3744 0x3a70   # B0(45h), B0(46h), B0(41h), B0(42h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3a70 0x3c2c   # B0(43h), B0(44h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a4b4 0xbfc0a5e4   # nextfile
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a5e4 0xbfc0a754   # firstfile
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a8bc 0xbfc0ab60   # delete
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0ab60 0xbfc0ad08   # rename
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0ad08 0xbfc0b0d0   # undelete
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0b0d0 0xbfc0b394   # format
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06fdc 0xbfc06fe4   # the shared stub
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0c1f4 0xbfc0c1fc   # the other stub
tools/dumpvectors.py assets/SCPH-7000.bin --table b0
```

---

## 0. Eight slots, eight offsets

`B0(40h)`-`B0(46h)` are seven consecutive kernel functions of nearly identical shape, and
`B0(59h)` is an eighth of the same shape sitting between them in ROM. Each dispatches
through exactly one device entry point, and between them they account for every offset
`FILE-14` left open:

| Slot | Address | Device offset | What the memory card puts there |
| --- | --- | --- | --- |
| `B0(45h)` | `0x3744` | `+0x2C` | `0xBFC0A8BC` delete |
| `B0(46h)` | `0x3810` | `+0x30` | `0xBFC0AD08` undelete |
| `B0(42h)` | `0x39A4` | `+0x34` | `0xBFC0A5E4` firstfile |
| `B0(43h)` | `0x3A70` | `+0x38` | `0xBFC0A4B4` nextfile |
| `B0(41h)` | `0x38D8` | `+0x3C` | `0xBFC0B0D0` format |
| `B0(40h)` | `0x35AC` | `+0x40` | `0xBFC0C1F4` — the bare stub |
| `B0(44h)` | `0x3AAC` | `+0x44` | `0xBFC0AB60` rename |
| `B0(59h)` | `0x3678` | `+0x4C` | `0xBFC0C1F4` — the bare stub |

The names are this document's, taken from what each one does. `+0x40` and `+0x4C` are what
the survey called "not this one": the memory card declines both.

The A0 table has no aliases for any of these. `A0(41h)`-`A0(46h)` are ROM addresses in the
string and cache groups, so unlike `open`/`read`/`write` the directory API exists at `B0`
only.

## 1. The dispatchers are one function with one line changed

`B0(45h)`, `B0(46h)`, `B0(41h)`, `B0(40h)` and `B0(59h)` are byte-for-byte the same but for
the offset they load:

```
dirOp(name):                                  # B0(45h) delete, and four others
    fcb = allocFileControlBlock()             # 0x3060
    if (fcb == 0) { errno = 0x18; return 0 }
    rest = resolveName(name, &device, &unit)  # 0x31E8
    if (rest == -1) { fcb->flags = 0; errno = 0x13; return 0 }
    fcb->unit   = unit
    fcb->device = device
    r = device-><offset>(fcb, rest)
    fcb->flags = 0                            # both paths -- it is in the delay slot
    if (r != 0) { errno = fcb->error; return 0 }
    return 1
```

Four things fall out.

- **A control block is allocated and freed around every call.** These are not descriptors:
  nothing is left open, and `fcb->flags` is never given a `mode`, so the block is free the
  whole time it is in use. Only `+0x04`, `+0x1C` and `+0x18` are read.
- **The result convention is inverted twice.** The device returns `0` for success; the
  dispatcher returns `1` for success and `0` for failure. `open`'s dispatch (`FILE-5`)
  reads its device's result the same way, so this is the group's convention, not a new one.
- **`errno` is written from `fcb->error` only on failure**, which is `DIR-9e`'s "the last
  thing that went wrong" surfacing one level up.
- **The `EMFILE` branch is unreachable here too.** `ABORT-3a` established that
  `psxAllocFileControlBlock` does not return null — it `ioabort`s. `0x18` is a value the
  reference defines and never writes, in five more places.

`0x13` is `ENODEV`, the same value `open` writes for an unresolvable name (`FILE-5`).

### 1a. `rename` allocates two

`B0(44h)` is the same shape with the whole prologue doubled:

```
rename(old, new):
    fcb1 = allocFileControlBlock(); if (!fcb1) { errno = 0x18; return 0 }
    fcb2 = allocFileControlBlock(); if (!fcb2) { errno = 0x18; fcb1->flags = 0; return 0 }
    rest1 = resolveName(old, &dev1, &unit1)
    if (rest1 == -1) { errno = 0x13; goto fail }
    rest2 = resolveName(new, &dev2, &unit2)
    if (dev1 != dev2) { errno = 0x12; goto fail }
    if (rest2 == -1)  { errno = 0x13; goto fail }
    fcb1->unit = unit1; fcb1->device = dev1
    fcb2->unit = unit2; fcb2->device = dev2
    r = dev1->+0x44(fcb1, rest1, fcb2, rest2)
    fcb2->flags = 0; fcb1->flags = 0
    if (r != 0) { errno = fcb1->error; return 0 }
    return 1
fail:
    fcb2->flags = 0; fcb1->flags = 0; return 0
```

- **The two allocations return the same block.** `0x3060` scans for a zero `flags` word
  and marks nothing (`FD-5`), and nothing between the two calls writes one — so `fcb2` is
  `fcb1`. The second pair of stores therefore wins, and the entry point runs with the
  *new* name's unit in the block both its arguments point at.
- **The cross-device test compares device pointers, not units.** `rename("bu00:A",
  "bu01:B")` passes it, and with the aliasing above the memory card then looks for `A` on
  unit `1`. The caller is told it worked or that the file does not exist, depending on
  what unit `1` holds.
- **The device comparison runs before the second name's own result is tested**, so a second
  name that names no device reports `0x12` (cross-device) rather than `0x13`.
  `resolveName` stores its device pointer unconditionally — the store is in the delay slot
  of the branch that decides its result (`0x337C`) — so a failure leaves `dev2` null, and
  null never equals a `dev1` that got this far.
- `0x12` is one below `ENODEV` and is written nowhere else. `EXDEV` in conventional
  numbering, and the same inference `FD-6` makes about the rest.

### 1b. `firstfile` keeps its control block, and `nextfile` never allocates one

`B0(42h)` and `B0(43h)` are the pair that breaks the shape, and the reason is that they
have to share state across two calls:

```
firstfile(name, direntry):                    # B0(42h)
    if (0x7480 == 0):
        0x7480 = allocFileControlBlock()
        if (0x7480 == 0) { errno = 0x18; return 0 }
    fcb = 0x7480
    rest = resolveName(name, &device, &unit)
    if (rest == -1) { errno = 0x13; fcb->flags = 0; return 0 }
    fcb->unit = unit; fcb->device = device
    return device->+0x34(fcb, rest, direntry)     # tail call

nextfile(direntry):                           # B0(43h)
    fcb = 0x7480
    return fcb->device->+0x38(fcb, direntry)      # tail call
```

- **`0x7480` is `firstfile`'s control block**, allocated once and never released. This
  closes one of the two kernel variables `project-state` lists as unidentified.
- **Neither forwards through the `r != 0` convention.** Both tail-call, so what the caller
  sees is the *device's* return value — for the memory card, the `direntry` pointer or `0`.
  `errno` is not written on a device failure at all.
- **`nextfile` does not check `0x7480`.** Called before any `firstfile`, it loads
  `+0x1C` from address `0` and `jalr`s whatever the exception vector area holds.
- **A failed `resolveName` in `firstfile` frees the block but leaves `0x7480` pointing at
  it**, so the next `firstfile` reuses a block the allocator now considers free — and
  `open` may have handed the same block out in between.

## 2. `0xBFC0A5E4` — firstfile, and the pattern

```
firstfile(fcb, name, direntry):
    fcb->error = 0x10
    chan = fcb->unit / 16
    if (operation[chan] != 0) return 0
    resetState()
    if (readDirectory(fcb->unit) == 0) return 0
    if (strlen(name) == 0):
        fill pattern[0..19] with '?'
    else:
        copy name into pattern, stopping at '*' or NUL
        if (*name was '*') fill the rest of pattern with '?'
    pattern[end] = 0
    lastFound = -1                            # 0xA0009F8C
    return nextfile(fcb, direntry)            # 0xBFC0A4B4, a real call
```

- **The pattern buffer is `0xA0009F98`, twenty bytes plus a terminator**, and it is the
  same buffer `DIR-10`'s lookup is handed. `'*'` is expanded here, into the `'?'` the
  comparator already understood — so the wildcard is one character wide everywhere below
  this line, and only `firstfile` knows about `'*'`.
- **An empty name is a full wildcard.** `firstfile("bu00:", …)` lists the card.
- **The copy loop that is not the `'*'` case is unbounded.** It stops at the terminator
  with no length check, so a name longer than twenty characters runs off the end of the
  buffer and into `0xA0009FAC` onward. Same shape as `FILE-4d`, and the same answer:
  undefined behaviour, not an observable result.
- **The find mode is not forced.** `open` forces it to `0` (`DIR-9d`); `firstfile` does
  not, so a `C0(1Ah)`-set mode of `1` makes the listing enumerate *deleted* files. That is
  how a caller finds a name to hand to undelete, and it is the only way.
- The directory is read here and nowhere in the walk, so a card swapped mid-listing is
  never noticed.

## 3. `0xBFC0A4B4` — nextfile

```
nextfile(fcb, direntry):
    chan = fcb->unit / 16
    if (operation[chan] != 0) { fcb->error = 0x10; return 0 }
    resetState()
    i = findEntry(fcb->unit, lastFound + 1, pattern)     # 0xBFC0A754
    if (i == -1) { fcb->error = 2; return 0 }
    e = &dir[chan][i]
    direntry->+0x14 = e->state & 0xF0
    direntry->+0x18 = e->size
    direntry->+0x20 = i * 64 + 64
    strcpy(direntry, e->name)                            # +0x00, 0x14 bytes
    fcb->error = 0
    return direntry
```

- **The cursor `0xA0009F8C` is `findEntry`'s own.** `DIR-10` recorded it as written on
  every successful lookup and read by nothing; this is the reader. It is *global*, not
  per-channel and not per-listing, so an `open` between two `nextfile` calls moves the
  listing — `open`'s lookup writes the cursor too, and the walk resumes after whatever it
  found.
- **A failed `nextfile` does not move the cursor**, so the listing terminates and stays
  terminated. That is the one thing keeping this from looping.
- **`nextfile` reads the cache and never the card.** No transfer happens; `resetState` is
  called for its undeliveries alone.
- **`direntry->+0x20` is the file's first data frame**, `64 * (index + 1)` — `FIO-1`'s map
  restated. `+0x1C` is not written by anything here, and neither is anything past `+0x20`.
- **The attribute is `state & 0xF0`**, so a caller sees `0x50` for live and `0xA0` for
  deleted and cannot tell a head from a continuation. It never sees a continuation, because
  `findEntry` matches heads only.

## 4. `0xBFC0A8BC` — delete

```
delete(fcb, name):
    fcb->error = 0x10
    chan = fcb->unit / 16
    if (operation[chan] != 0) return 1
    resetState()
    if (readDirectory(fcb->unit) == 0) return 1
    setFindMode(0)
    i = findEntry(fcb->unit, 0, name)
    if (i == -1) { fcb->error = 2; return 1 }

    marks[0..14] = 0
    dir[chan][i].state = 0xA1                       # a deleted head
    marks[i] = 0x51
    n = dir[chan][i].size / 0x2000 - 1
    j = dir[chan][i].next
    while (n > 0 && j != 0xFFFF && dir[chan][j].state == 0x52):
        dir[chan][j].state = 0xA2
        marks[j] = 0x52
        n -= 1
        j = dir[chan][j].next
    if (n > 0 && dir[chan][j].next == 0xFFFF && dir[chan][j].state == 0x53):
        dir[chan][j].state = 0xA3
        marks[j] = 0x52

    if (writeDirectory(fcb->unit, marks) != 0):
        for i in 0..14: if (marks[i]) freeEntry(&dir[chan][i])
        fcb->error = 0x10
        return 1
    fcb->error = 0
    return 0
```

- **Deleting sets bit `0x80` and keeps the rest.** `0x51`/`0x52`/`0x53` become
  `0xA1`/`0xA2`/`0xA3`, so the chain survives intact and undelete is a pure state change.
  Nothing on the card is erased, including the data blocks.
- **The head is marked `0x51` and the continuations `0x52`**, which is what `DIR-8a`'s two
  passes read — so the continuations are committed to the card first and the head last.
  For a delete that ordering is the wrong way round: an interruption leaves a live head
  whose chain runs through deleted blocks, which is exactly the inconsistency `DIR-7`'s
  repair destroys the file over. Create needs the order it has; delete inherits it.
- **The walk trusts `0x52` and stops at anything else**, so a chain already damaged is
  partly deleted and the rest is orphaned. The terminal entry is accepted only if it is
  `0x53` *and* ends the chain.
- **The rollback frees every marked entry**, head included, so a card that refuses the
  write loses the file outright rather than keeping it. `DIR-9c`'s rollback destroys a file
  that never existed; this one destroys a file that did.

## 5. `0xBFC0AD08` — undelete

The mirror, with a validation pass in front of it that delete does not have:

```
undelete(fcb, name):
    ... the same prologue, through readDirectory ...
    setFindMode(0)
    if (findEntry(fcb->unit, 0, name) != -1) { fcb->error = 0x11; return 1 }
    setFindMode(1)
    i = findEntry(fcb->unit, 0, name)
    setFindMode(0)
    if (i == -1 || dir[chan][i].state != 0xA1) { fcb->error = 2; return 1 }

    # pass 1: walk the deleted chain and require it to end on 0xA1 or 0xA3
    n = dir[chan][i].size / 0x2000 - 1
    j = (the chain end reached by following 0xA2 links n times)
    if (dir[chan][j].state != 0xA1 && dir[chan][j].state != 0xA3) { fcb->error = 2; return 1 }

    # pass 2: the same walk, writing 0x51 / 0x52 / 0x53 and the marks
    ... identical in shape to delete's, with the states swapped ...
    if (writeDirectory(fcb->unit, marks) != 0):
        for i in 0..14: if (marks[i]) freeEntry(&dir[chan][i])
        fcb->error = 0x10
        return 1
    fcb->error = 0
    return 0
```

- **Undelete is refused when a live file of the same name exists** — `0x11`, the same
  "already exists" create reports (`DIR-9b`).
- **The lookup runs three times**, twice with the mode swapped around it. `DIR-10`'s note
  that the mode is re-read from inside the scan matters here: this is the only caller that
  changes it, and it puts it back.
- **The validation pass is the only place in the subsystem that checks a chain before
  writing it.** It is also why `DIR-7`'s repair bothers to validate deleted chains: a
  deleted file whose chain is broken must not come back.
- **The rollback frees the entries**, which means a failed undelete leaves the file neither
  deleted nor live but gone — the one case where the retry a caller would naturally make
  cannot work.

## 6. `0xBFC0B0D0` and `0xBFC0B170` — format

The device entry point is a wrapper:

```
format(fcb):
    chan = fcb->unit / 16
    if (operation[chan] != 0) { fcb->error = 0x10; return 1 }
    resetState()
    if (formatCard(fcb->unit) == 0) { fcb->error = 0x10; return 1 }
    fcb->error = 0
    return 0
```

and `0xBFC0B170` is the thing `DIR-5c` can already reach through auto-format:

```
formatCard(unit):
    chan = unit / 16
    frame = 0xA000BE48 + chan * 0x80
    bzero(frame, 0x80)
    frame[0] = 'M'; frame[1] = 'C'
    stampChecksum(frame)
    _new_card()
    if (_card_write(unit, 0, frame) != 1) return 0
    waitOk()                                        # result discarded

    for i in 0..14:
        e = &dir[chan][i]
        bzero(e, 0x20); e->state = 0xA0; e->size = 0; e->next = 0xFFFF
        memcpy(frame, e, 0x20)
        stampChecksum(frame)
        if (_card_write(unit, i + 1, frame) != 1) return 0
        waitOutcome()                               # result discarded

    for i in 0..19:
        broken[chan][i] = -1
        memcpy(frame, &broken[chan][i], 4)
        stampChecksum(frame)
        if (_card_write(unit, 0x10 + i, frame) != 1) return 0
        waitOutcome()                               # result discarded
    return 1
```

- **Thirty-six writes, and not one outcome is looked at.** Both waits are called for their
  blocking alone, and their results are dead. So format reports success on a card that
  accepted every request and wrote nothing — a write-protected or absent card fails only if
  the *transport* refuses, which it does not for a card the driver believes is present.
  Every other caller in the subsystem tests `waitOk`; this is the only one that does not.
- **The frame buffer is never cleared between phases.** The header phase leaves `'M'`,
  `'C'` and a checksum; each directory frame overwrites the first `0x20` bytes; each
  broken-list frame overwrites the first `4`. So the twenty broken-list frames carry the
  fifteenth directory entry's bytes `4`-`0x1F` on the card, and frame `1` carries no trace
  of the header only because `0x20 > 2`. Harmless — nothing reads past the fields — and
  free to reproduce.
- **It formats the cache as well as the card**, and leaves both consistent, so the next
  `open` on a good header (`DIR-5`) reuses a directory that is genuinely empty.
- **Frames `0x24`-`0x3E` are not written.** The twenty spares and the write test keep
  whatever they held, which is consistent with `FIO-3`: a spare is only ever reached
  through a broken-list slot, and every slot has just been set to `-1`.
- `_new_card()` before the header write is the transport's "forget what you think is in
  this port" (`CARD-1`), so the first write cannot be answered from a stale card identity.

## 7. The two stubs are not the same stub

| Address | Body | Where |
| --- | --- | --- |
| `0xBFC06FDC` | `move $2, $zero; jr $ra` | `init`, `transfer`, `ioctl` — every device |
| `0xBFC0C1F4` | `jr $ra` | the memory card's `+0x40` and `+0x4C` |

The second returns **whatever `$v0` held at the call**, and at both dispatch sites that is
`resolveName`'s remainder pointer, which is non-zero for every name that got this far. So
`B0(40h)` and `B0(59h)` on a memory card reliably report failure and set `errno` from an
uninitialised control block. The effect is deterministic; the value `errno` takes is not.

Contrast a device that leaves `+0x40` on the shared stub: `0` is success, so `B0(40h)`
returns `1` having done nothing at all.

## 8. A correction: the block count truncates

Four sites compute "how many blocks after the head" from an entry's size, and all four
emit the same sequence:

```
bgez  $7, +8
addiu $1, $1, 0x1fff        # the signed-division fixup, taken only when size < 0
sra   $7, $1, 0xd
addiu $7, $7, -0x1
```

That is `size / 0x2000 - 1` **truncating**, with the `0x1FFF` there for negative sizes
alone. `docs/spec/33`'s `continuationBlocks` rounds up instead, which agrees for every size
`DIR-9a` can produce — the create path builds sizes as `(mode >> 16) << 13` — and disagrees
for any size a card actually holds that is not a whole number of blocks. The sites are
`repairChain` (`0xBFC09060`), `loadDirectory`'s reachability pass (`0xBFC08E4C`), delete
(`0xBFC0A9E4`) and undelete (`0xBFC0AE48`).

## 9. What this leaves

Settled: all eight dispatchers, the six memory-card entry points, the pattern buffer and
its `'*'`, the listing cursor, the deleted-state encoding, format end to end, both stubs,
`0x7480`, and errno `0x12`.

Not settled, and now the whole of what the memory card has left:

- `A0(ACh)` `0xBFC0C140` and `A0(AFh)` `0xBFC0C048`, and the operation codes their
  completions dispatch on (`DIR-4f`). Codes `1`, `2` and `3` are implemented; five remain.
- `0xBFC09914`, which resets both channels and loads both directories, reached from none of
  the device's entry points.
- The five handlers behind the flag setters — `0xBFC0B394`, `0xB54C`, `0xB5A0`, `0xB5F4`,
  `0xB648` — of which `0xBFC0B7F4`, the write completion `FIO-7d` took on symmetry, is
  reachable from the first.
- Why `resetState`'s undeliveries name class `0xF4000001` when the driver delivers on
  `0xF0000011`.
- The `direntry` struct past `+0x20`. Nothing in this group writes or reads it, so its size
  is the caller's business and is not established here.
