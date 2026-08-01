# Specification: The Directory API

Derived from `docs/analysis/41-card-directory-api.md`. Group 4 of the memory card, and the
last of it: the eight `B0` slots `FILE-14` deferred, the six memory-card entry points they
reach, and format.

Two layers in one group because neither is observable without the other — the dispatchers
have nothing to dispatch to, and the entry points have no caller.

## DAPI-1: Eight slots, eight device entry points

| Slot | Name here | Device offset |
| --- | --- | --- |
| `B0(40h)` | `psxFileOp40` | `+0x40` |
| `B0(41h)` | `psxFormatDevice` | `+0x3C` |
| `B0(42h)` | `psxFirstFile` | `+0x34` |
| `B0(43h)` | `psxNextFile` | `+0x38` |
| `B0(44h)` | `psxRenameFile` | `+0x44` |
| `B0(45h)` | `psxDeleteFile` | `+0x2C` |
| `B0(46h)` | `psxUndeleteFile` | `+0x30` |
| `B0(59h)` | `psxFileOp4C` | `+0x4C` |

`+0x40` and `+0x4C` are named after their slots because what they are *for* is not
established: the only device that populates the rest declines both (`DAPI-10`), and no
caller of either exists to read. The other six are named after what the memory card does
with them.

There are no `A0` aliases. Unlike `open`/`read`/`write`, the directory API is `B0` only.

### DAPI-1a: The dispatcher

Five of the eight are the same function with one offset changed:

```
dirOp(name):
    file = allocFileControlBlock()
    rest = resolveFileName(name, &device, &unit)
    if (rest == null) { errno = kPsxENoDev; file->flags = 0; return 0 }
    file->unit = unit; file->device = device
    r = device-><offset>(file, rest)
    file->flags = 0
    if (r != 0) { errno = file->error; return 0 }
    return 1
```

- The control block is **not** a descriptor. Its `flags` word is never given a `mode`, so
  it is free the whole time it is in use, and it is released on every path.
- The device returns `0` for success and the dispatcher returns `1`, so the sense inverts
  once. `open` reads its device's result the same way (`FILE-5`).
- `errno` comes from the block's `error` field, and only on failure.

### DAPI-1b: The full-table branch is unreachable, again

The reference writes `kPsxEMFile` when the allocator returns null. `ABORT-3a` established
that it does not return null — it `ioabort`s — so the branch is dead in five more places
and is not reproduced, exactly as `psxOpen` does not reproduce its own.

## DAPI-2: `rename` allocates two control blocks

```
rename(old, new):
    file1 = allocFileControlBlock(); file2 = allocFileControlBlock()
    rest1 = resolveFileName(old, &device1, &unit1)
    if (rest1 == null) { errno = kPsxENoDev; goto fail }
    rest2 = resolveFileName(new, &device2, &unit2)
    if (device1 != device2) { errno = kPsxEXDev; goto fail }
    if (rest2 == null)     { errno = kPsxENoDev; goto fail }
    file1->unit = unit1; file1->device = device1
    file2->unit = unit2; file2->device = device2
    r = device1->+0x44(file1, rest1, file2, rest2)
    release both; if (r != 0) { errno = file1->error; return 0 }
    return 1
```

- **`file2` is `file1`.** `psxAllocFileControlBlock` marks nothing (`FD-5`), and nothing
  between the two calls writes a `flags` word, so both calls return the first free block.
  The second pair of stores wins, and the entry point runs with the **new** name's unit —
  in the one block both of its control-block arguments point at. Reproduced by having the
  allocator behave as it already does; nothing extra is needed to get it.
- **The cross-device test compares device pointers, not units.** `rename("bu00:A",
  "bu01:B")` passes it, and with the aliasing above the memory card looks for `A` on unit
  `1`. Reproduced.
- **A second name that names no device reports `kPsxEXDev`, not `kPsxENoDev`**, because
  the comparison runs first and the resolver stores a null device before returning failure.
  Reproduced; it is the resolver's unconditional store that makes it deterministic.
- `0x12` is `EXDEV` by the same inference `FD-6` makes about the other four numbers. The
  number is what is normative.

## DAPI-3: `firstfile` keeps its control block; `nextfile` never allocates one

`B0(42h)` allocates on its first call only and keeps the block in a kernel variable — the
reference's `0x7480`, which `project-state` listed as unidentified. `B0(43h)` takes that
block and dispatches through the device it holds.

Both **tail-call**, so what reaches the caller is the device's own return value and not
`DAPI-1a`'s inverted `0`/`1`. Neither writes `errno` on a device failure.

### DAPI-3a: `nextfile` before any `firstfile`

The reference dereferences a null block and calls whatever address `0x1C` holds. `HEAP-0`:
a wild jump is undefined behaviour, not an observable result. Ours returns null.

### DAPI-3b: A failed resolve in `firstfile` frees the block and keeps the pointer

Released to the allocator, still recorded as the listing's block. A later `open` can be
handed the same block, and the next `firstfile` will then overwrite that descriptor's
`unit` and `device`. Observable, and reproduced.

## DAPI-4: The memory card's `firstfile`

```
firstfile(file, name, entry):
    file->error = kPsxCardErrorGeneric
    if (operation[chan] != 0) return null
    resetState()
    if (readDirectory(file->unit) == 0) return null
    buildPattern(name)
    lastFound = -1
    return nextfile(file, entry)
```

### DAPI-4a: `'*'` is expanded into `'?'`, here and only here

```
buildPattern(name):
    if (name is empty): pattern = twenty '?'
    else: copy name up to '*' or NUL; if it stopped at '*', pad to twenty with '?'
```

`DIR-10a`'s comparator already treated `'?'` as "any one character" and knew nothing about
`'*'`. So the whole subsystem has one wildcard, and `firstfile` is the only thing that
turns the other one into it. An empty name lists the card.

The pattern buffer is twenty characters and a terminator, shared by every channel — the
reference's `0xA0009F98`.

### DAPI-4b: The copy is bounded

The reference's is not: the non-`'*'` path copies to the terminator with no limit and runs
off the end of the buffer. Same shape and same answer as `FILE-4d` — undefined behaviour,
not reproduced. A name longer than twenty characters is truncated to twenty.

### DAPI-4c: `firstfile` does not force the find mode

`open` forces it to `0` (`DIR-9d`). `firstfile` does not, so a listing made after
`C0(1Ah)`'s mode has been set to `1` enumerates **deleted** files. That is the only way to
discover a name to hand to `DAPI-8`, and it is deliberate.

## DAPI-5: The memory card's `nextfile`

```
nextfile(file, entry):
    if (operation[chan] != 0) { file->error = kPsxCardErrorGeneric; return null }
    resetState()
    i = findEntry(file->unit, lastFound + 1, pattern)
    if (i == -1) { file->error = kPsxCardErrorNotFound; return null }
    entry->attribute = dir[chan][i].state & 0xF0
    entry->size      = dir[chan][i].size
    entry->head      = i * 64 + 64
    strcpy(entry->name, dir[chan][i].name)
    file->error = 0
    return entry
```

- **No transfer happens.** The listing walks the cache; only `firstfile` reads the card.
- **`entry->head` is `FIO-1`'s map restated**: the file's first data frame.
- **The attribute is `state & 0xF0`**, so a caller sees `0x50` or `0xA0` and cannot tell a
  head from a continuation. It never sees a continuation — `DIR-10` matches heads only.
- Nothing writes past `entry->head`, so the struct's size past `+0x20` is the caller's
  business and is not established (`DAPI-14`).

### DAPI-5a: The cursor is global

`DIR-10` recorded that every successful lookup writes an index that nothing reads; this is
its reader. It is one word for the whole subsystem, not one per channel and not one per
listing, so **an `open` between two `nextfile` calls moves the listing** — `open`'s own
lookup writes it. Reproduced.

A failed `nextfile` does not write it, which is what makes a finished listing stay
finished.

## DAPI-6: The deleted states

Deleting sets bit `0x80` and keeps the rest:

| Live | Deleted |
| --- | --- |
| `0x51` head | `0xA1` |
| `0x52` continuation | `0xA2` |
| `0x53` last | `0xA3` |

Nothing on the card is erased, data blocks included, which is what makes `DAPI-8` a pure
state change. `kPsxCardEntryDeleted` (`0xA1`) already existed for `DIR-10`'s find mode;
`0xA2` and `0xA3` are this group's.

## DAPI-7: `delete`

```
delete(file, name):
    file->error = kPsxCardErrorGeneric
    if (operation[chan] != 0) return 1
    resetState()
    if (readDirectory(file->unit) == 0) return 1
    setFindMode(0)
    i = findEntry(file->unit, 0, name)
    if (i == -1) { file->error = kPsxCardErrorNotFound; return 1 }
    marks[] = 0
    dir[i].state = 0xA1; marks[i] = kPsxCardEntryFirst
    walk the chain, marking each 0x52 as 0xA2 with marks[] = kPsxCardEntryMiddle
    if a terminal 0x53 remains, mark it 0xA3 with marks[] = kPsxCardEntryMiddle
    if (writeDirectory(file->unit, marks) != 0):
        free every marked entry in the cache
        file->error = kPsxCardErrorGeneric
        return 1
    file->error = 0
    return 0
```

### DAPI-7a: The commit order is create's, and it is wrong for delete

`marks` drives `DIR-8a`'s two passes, so the continuations go to the card first and the
head last. Create needs that: a half-written file must not exist. Delete gets the same
order for free, and for delete it means an interruption leaves a **live head whose chain
runs through deleted blocks** — the inconsistency `DIR-7`'s repair destroys the file over.
Reproduced; the ordering is `writeDirectory`'s and not the caller's to choose.

### DAPI-7b: The walk trusts the chain

It follows `0x52` links and stops at anything else, so a chain already damaged is partly
deleted and the rest is orphaned. The terminal entry is retired only if it is `0x53` *and*
ends the chain.

### DAPI-7c: The rollback frees the file

A refused directory write frees every marked entry in the **cache**, head included, so a
delete that failed loses the file rather than leaving it. `DIR-9c`'s rollback destroys a
file that never existed; this one destroys a file that did. Reproduced.

## DAPI-8: `undelete`

The mirror of `DAPI-7`, with two things it does not have.

```
undelete(file, name):
    ... the same prologue, through readDirectory ...
    setFindMode(0)
    if (findEntry(file->unit, 0, name) != -1) { file->error = kPsxCardErrorExists; return 1 }
    setFindMode(1)
    i = findEntry(file->unit, 0, name)
    setFindMode(0)
    if (i == -1 || dir[i].state != 0xA1) { file->error = kPsxCardErrorNotFound; return 1 }
    if (the deleted chain does not end on 0xA1 or 0xA3) { file->error = kPsxCardErrorNotFound; return 1 }
    walk it again, writing 0x51 / 0x52 / 0x53 and the marks
    writeDirectory, with DAPI-7c's rollback on failure
```

- **A live file of the same name refuses it**, with `DIR-9b`'s "already exists".
- **The lookup runs three times** and the find mode is swapped around the middle one. This
  is the only caller that changes the mode, and it puts it back.
- **The validation pass is the only chain check made before a write** anywhere in the
  subsystem, and it is why `DIR-7`'s repair validates deleted chains at all: a deleted file
  whose chain is broken must not come back.
- **The rollback frees**, so a failed undelete leaves the file neither deleted nor live but
  gone — the one case where the obvious retry cannot work.

## DAPI-9: `format`

The device entry point refuses a busy channel, resets, and calls the card format:

```
format(file):
    if (operation[chan] != 0) { file->error = kPsxCardErrorGeneric; return 1 }
    resetState()
    if (formatCard(file->unit) == 0) { file->error = kPsxCardErrorGeneric; return 1 }
    file->error = 0; return 0
```

```
formatCard(unit):
    frame = the channel's frame buffer
    bzero(frame); frame[0] = 'M'; frame[1] = 'C'; stamp(frame)
    newCard()
    if (cardWrite(unit, 0, frame) != 1) return 0
    waitOk()                                          # discarded
    for i in 0..14:
        free dir[chan][i] and zero its name
        memcpy(frame, &dir[chan][i], 0x20); stamp(frame)
        if (cardWrite(unit, 1 + i, frame) != 1) return 0
        waitOutcome()                                 # discarded
    for i in 0..19:
        broken[chan][i] = kPsxCardSpareUnused
        memcpy(frame, &broken[chan][i], 4); stamp(frame)
        if (cardWrite(unit, 0x10 + i, frame) != 1) return 0
        waitOutcome()                                 # discarded
    return 1
```

This is what `DIR-5c`'s auto-format reaches, and `psxCardFormat`'s stub goes.

### DAPI-9a: No outcome is checked

Thirty-six writes, thirty-six blocking waits, and not one result is read. Only the
transport **refusing** a request fails a format. So a card that accepts every request and
writes nothing is formatted successfully, and the caller is told so. Every other caller in
the subsystem tests `psxCardWaitOk`; this is the only one that does not, and the waits are
still called because the next request cannot be queued while one is outstanding.

### DAPI-9b: The frame buffer is not cleared between phases

It is zeroed once. Each directory frame overwrites the first `0x20` bytes and each
broken-list frame the first `4`, so the twenty broken-list frames go to the card carrying
the fifteenth directory entry's bytes `4`-`0x1F`. Nothing reads past the fields (`FIO-3`),
so this is free to reproduce and is.

### DAPI-9c: Frames `0x24`-`0x3E` are not written

The twenty spares and the write test keep whatever they held. Consistent with `FIO-3`: a
spare is reachable only through a broken-list slot, and every slot has just been cleared.

### DAPI-9d: The cache is formatted too

Both caches end valid and empty, so the next `open` on a good header (`DIR-5`) reuses a
directory that really is empty rather than reloading one.

## DAPI-10: The memory card declines `+0x40` and `+0x4C`

The reference points both at a bare `jr $ra`, which returns **whatever `$v0` held at the
call** — at both dispatch sites, the resolver's non-null remainder. So both slots reliably
report failure, and `errno` takes whatever the freshly allocated block's `error` field
held.

We cannot return the caller's register, so ours returns a non-zero value: the same failure,
by the only means C has. What `errno` ends up holding is the block's stale `error` either
way, which is `FD-5`'s "as its previous owner left it" and is not made any more defined
here.

A device that leaves these on the *shared* stub (`FILE-2b`) reports success instead,
because that stub returns `0`. Two stubs, opposite meanings; nothing in the reference
reconciles them.

## DAPI-11: A correction — the block count truncates

`DIR-1b`'s `continuationBlocks` rounds up. The reference truncates: all four sites emit
`size / 0x2000 - 1` with the `0x1FFF` fixup taken only for a negative size. The two agree
for every size the create path can produce (`DIR-9a` builds them as whole blocks) and
disagree for any other, which is any size a card already holds that is not a multiple of
`0x2000`. Corrected here, in the one helper all four sites share: `repairChain`,
`loadDirectory`'s reachability pass, `DAPI-7` and `DAPI-8`.

## DAPI-12: Target-only surface

Four new dispatches through a bare address out of a caller-supplied struct, which is
`FILE-13`'s problem and gets `FILE-13`'s answer — `src/kernel/file_shim.cpp` on the target
and `tests/file_stub.cpp` on the host:

```
psxInvokeDeviceDirName(op, file, name)                  # +0x2C, +0x30, +0x3C, +0x40, +0x4C
psxInvokeDeviceFirstFile(op, file, name, entry)         # +0x34
psxInvokeDeviceNextFile(op, file, entry)                # +0x38
psxInvokeDeviceRename(op, file1, name1, file2, name2)   # +0x44
```

Everything else in the group is portable: the dispatchers are table walks and the six
memory-card entry points reach the transport through `DIR-13`'s existing thunks.

## DAPI-13: What the self-test can add

Nothing past `DIR-14`, for `FIO-10`'s reason: the emulator has no controller port, so every
entry point here stops at the same untimed wait. What the self-test does gain is that
`DIR-14`'s step still passes with seven real entry points in the descriptor instead of the
shared stub, and `checkimage` gains eight more pinned slots.

## DAPI-14: What is deliberately absent

- `A0(ACh)`, `A0(AFh)` and the five remaining operation codes (`DIR-4f`).
- `0xBFC09914`, which resets both channels and loads both directories and is reached from
  no entry point.
- The `PsxDirEntry` struct past `+0x20`. Nothing writes or reads it; the caller owns it.
- Whatever `+0x40` and `+0x4C` mean on a device that implements them.

## Requirements summary

| ID | Requirement |
| --- | --- |
| DAPI-1 | Eight `B0` slots, one device entry point each; no `A0` aliases. |
| DAPI-1a | The shared dispatcher: allocate, resolve, dispatch, release, invert. |
| DAPI-1b | The full-table branch is unreachable, as in `psxOpen`. |
| DAPI-2 | `rename` allocates two blocks and compares device pointers. |
| DAPI-3 | `firstfile` keeps its block in a kernel static; both it and `nextfile` tail-call. |
| DAPI-3a | `nextfile` before `firstfile` is undefined behaviour; ours returns null. |
| DAPI-3b | A failed resolve in `firstfile` frees the block and keeps the pointer. |
| DAPI-4 | The memory card's `firstfile`: read the directory, build the pattern, delegate. |
| DAPI-4a | `'*'` is expanded into `'?'` here and nowhere else. |
| DAPI-4b | The pattern copy is bounded; the reference's overrun is not reproduced. |
| DAPI-4c | `firstfile` does not force the find mode, so a listing can enumerate deletions. |
| DAPI-5 | The memory card's `nextfile` fills four fields from the cache and transfers nothing. |
| DAPI-5a | The listing cursor is global, so `open` moves a listing in progress. |
| DAPI-6 | Deleting sets bit `0x80`: `0x51`/`0x52`/`0x53` become `0xA1`/`0xA2`/`0xA3`. |
| DAPI-7 | `delete` marks the chain and writes the directory back. |
| DAPI-7a | The commit order is create's, which is wrong for delete. Reproduced. |
| DAPI-7b | The walk trusts the chain and orphans the rest of a damaged one. |
| DAPI-7c | A failed write frees the file in the cache. |
| DAPI-8 | `undelete` refuses a live name, validates the deleted chain, then restores it. |
| DAPI-9 | `format`: the header, fifteen directory frames and twenty broken-list frames. |
| DAPI-9a | No outcome is checked, so a card that writes nothing formats successfully. |
| DAPI-9b | The frame buffer is not cleared between phases. |
| DAPI-9c | Frames `0x24`-`0x3E` are not written. |
| DAPI-9d | The cache is formatted with the card. |
| DAPI-10 | `+0x40` and `+0x4C` are declined by a stub that reports failure. |
| DAPI-11 | The block count truncates; `DIR-1b`'s helper is corrected. |
| DAPI-12 | Four new device dispatches, on `FILE-13`'s terms. |
| DAPI-13 | The self-test gains nothing past `DIR-14`. |
| DAPI-14 | The asynchronous API, `0xBFC09914` and the `direntry` tail are out of scope. |
