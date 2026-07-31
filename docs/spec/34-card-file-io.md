# Specification: The Memory Card's `read` and `write`

Derived from `docs/analysis/40-card-file-io.md`. Group 3b of the memory card: the `"bu"`
device's two transfer entry points, the file-offset-to-sector map, and the bad-frame
reallocation they share.

The directory (`docs/spec/33`) gave the device an `open`. This gives it data.

## FIO-1: The card's first block, completely

`DIR-2` mapped four of the sixty-four frames of block `0`. This accounts for the rest, and
the numbers all come out of the code that uses them.

| Frame | Contents |
| --- | --- |
| `0` | header |
| `1`-`15` | the fifteen directory entries |
| `16`-`35` | the broken-frame list, one word per frame |
| `36`-`55` | the twenty replacement frames |
| `63` | the write test (`DIR-6a`) |
| `64`-`1023` | the fifteen data blocks, `64` frames each |

Data block `N` of a file's chain begins at frame `64 * (N + 1)`. `CARD-4b`'s sector limit
of `0x400` is `64 * 16` — the directory's block plus fifteen data blocks — so the
transport's range check is exactly this map's.

## FIO-2: A file offset becomes a sector by walking the chain

```
sectorOf(chan, entry, frame):
    while (frame >= 64):
        next = dir[chan][entry].next
        frame -= 64
        if (next == 0xFFFF) return -1
        entry = next
    return entry * 64 + frame + 64
```

`entry` is the control block's `+0x24` (`DIR-9d`), so every transfer starts from the
descriptor and re-walks the chain. There is no cached position.

### FIO-2a: `-1` is not checked by either caller

It is passed to `_card_read`/`_card_write`, whose range check refuses it (`CARD-4b`), so
an offset past the end of the chain is reported as a short transfer rather than as a bad
offset. Reproduced: the result is observable and the failure is caught, just not where it
was made.

## FIO-3: The broken-frame list is a remap table

```
brokenSlot(chan, sector):
    for i in 0..19:
        if (broken[chan][i] == (int16_t)sector) return 0x24 + i
    return -1
```

Every frame either entry point transfers is remapped through this first. Slot `i` names a
frame that has been retired; frame `36 + i` stands in for it. This is what `DIR-2` cached
and could not explain.

### FIO-3a: A slot has three states

| Value | Meaning |
| --- | --- |
| `-1` | unused |
| `-2` | the spare itself failed and is permanently retired |
| otherwise | the frame number this spare replaces |

Neither `-1` nor `-2` can match a real sector, so both are invisible to `FIO-3`'s scan.
`DIR-5b`'s invalidation fills the cache with `-1`, which is therefore "no remapping in
force" and not merely "unknown".

## FIO-4: Retiring a frame

Reached when a frame write reports outcome `4` (`FIO-7`).

```
reallocate(unit, badSector, buffer):
    for (;;):
        i = the first slot holding -1
        if (i >= 20) return 0                          # out of spares
        broken[i] = -2
        if (_card_write(unit, 0x24 + i, buffer) != 1) return 0
        if (waitOk()) break
        # this spare will not take data either: leave it at -2, rescan from 0
    broken[i] = badSector
    frame = the channel's frame buffer
    bzero(frame, 0x80); copy the one word in; stamp its checksum
    if (_card_write(unit, 0x10 + i, frame) != 1) return 0
    return waitOk()
```

- **`-2` is written before the data and replaced by the real frame number after**, so a
  spare is never claimed for a frame it has not actually taken. That ordering is the same
  care `DIR-8a` takes and is worth keeping for the same reason.
- **The rescan restarts at slot `0`.** Quadratic in the number of dead spares, bounded at
  twenty. Reproduced; it is not worth being cleverer than the reference here.
- **The list frame is rewritten from zero**, so the other `124` bytes of frame `0x10 + i`
  are destroyed. Nothing reads them (`FIO-3`), and reproducing the destruction is free.

## FIO-5: What both entry points check

```
fcb->error = 0x10
chan = fcb->unit / 16
if (operation[chan] != 0) return -1
resetState()
if ((fcb->position & 0x7F) != 0) { fcb->error = 0x16; return -1 }
if (fcb->position >= fcb->size)  { fcb->error = 0x16; return -1 }
first  = fcb->position >> 7
frames = ceil(length / 0x80)
```

- **The position must be frame-aligned**, so `lseek` to an odd offset makes the descriptor
  unusable until it is seeked back. `FILE-7` does no such check of its own.
- **Only a transfer that *starts* past the end is refused.** One that starts inside the
  file and runs past it is not — it simply ends short when `FIO-2` runs out of chain.
- **The length is rounded up to whole frames.** A one-byte read writes `0x80` bytes into
  the caller's buffer. There is no partial-frame path anywhere in the device, which is
  what `kPsxDeviceBlock` and a block size of `0x80` are telling the caller (`DIR-12`).
- `0x16` is `EINVAL` under `FD-6` and is the only error value this group adds.

### FIO-5a: `mode` bit `0x8000` means something else here

At `open` it skips the directory read (`DIR-9`). On the same descriptor's `read` and
`write` it selects the asynchronous path (`FIO-7`). One bit, two unrelated meanings, on
one word. Reproduced, and recorded as the trap it is.

## FIO-6: The synchronous path

```
while (frames > 0):
    chunk = min(64 - (first % 64), frames)
    moved = transferFrames(fcb->unit, sectorOf(chan, fcb->entry, first), chunk, buffer)
    if (moved != chunk * 0x80) break
    first += chunk; buffer += moved; done += chunk; frames -= chunk
fcb->position += done * 0x80
fcb->error = 0
operation[chan] = 0
return (done * 0x80 == length) ? length : -lastError[chan]
```

Chunked by block because a chunk is contiguous on the card only within one, and `FIO-2`
decides where the next one starts.

### FIO-6a: The frame loop

```
transferFrames(unit, sector, count, buffer):
    for count frames:
        s = brokenSlot(chan, sector); if (s == -1) s = sector
        if (transport(unit, s, buffer) != 1) return 0
        ev = waitWhichFlag()
        if (ev != 0) { lastError[chan] = ev; return bytesMoved }
        ++sector; buffer += 0x80; bytesMoved += 0x80
    return bytesMoved
```

The write's loop is the same with `_card_write`, plus `FIO-4` on outcome `4`.

`DIR-4c`'s untimed wait runs once per frame, so a transfer of `n` frames is `n` chances to
hang if the card is not started.

### FIO-6b: A refused request and a failed one are not distinguishable

A refusal returns `0` without setting `lastError`, so the caller's negated error is
whatever the previous failure left there. Reproduced — `DIR-9e`'s "the last failure wins"
one level down.

### FIO-6c: The return value is the byte count only for a whole number of frames

The comparison is `length == done * 0x80`, against the **caller's** length and not against
what was asked of the card. `FIO-5` rounded the length up to whole frames, so a request
that is not a multiple of `0x80` can never match — a one-byte read moves a frame, advances
the position by `0x80`, and returns **`0`**.

Everything else returns the **negated outcome index**: `-1` refused, `-2` timed out, `-3`
a card not seen before, `-4` a frame the card would not write that could not be
reallocated. And `-lastError` is `0` when nothing has failed, which is where the
zero-for-a-partial-length above comes from — the same value means "moved a frame
successfully" and "moved nothing, and nothing went wrong".

`FIO-5`'s early checks also return `-1`, so that value means either "busy or misaligned"
or "the transport refused". All of it reproduced.

## FIO-7: The asynchronous path

With `mode & 0x8000`, the request is recorded and only the first frame is started:

| Per-channel word | Contents |
| --- | --- |
| operation code | `2` for read, `3` for write |
| frame index | how far into the file the transfer has reached |
| remaining | frames still to do |
| buffer | where the next frame goes |
| control block | the descriptor |

`read` and `write` then return `0` immediately, and the rest runs from the completion
slots of `DIR-4e`.

### FIO-7a: One frame per completion

```
completion(chan):                       # operation code 2, and 3 by symmetry
    if (--remaining == 0) { finishOperation(chan, 0x0004); return }
    buffer += 0x80
    ctlblock->position += 0x80
    frameIndex += 1
    sector = sectorOf(chan, ctlblock->entry, frameIndex)
    if (transport(unit, brokenSlot(sector), buffer) != 1):
        flag[Done] = 0; flag[Failed] = 1
        finishOperation(chan, 0x8000)
```

So `fcb->position` advances a frame at a time here and once at the end on the synchronous
path (`FIO-6`). A caller that polls the descriptor mid-transfer sees different things
depending on which path it asked for. Reproduced.

### FIO-7b: The driver forges an outcome

When the next request is refused there is no transfer to report one, so the completion
clears the Done flag and sets the Failed flag by hand. It is the only thing outside the
five slots of `DIR-4` that writes a flag, and `DIR-4b`'s waits cannot tell the difference —
which is the point.

### FIO-7c: A zero-frame asynchronous request completes itself

It clears the error, sets the Done flag and calls the shared completion, so a caller
waiting on the event still gets one. The synchronous path answers a zero-length request by
falling straight out of its loop and returning `0`.

### FIO-7d: Operation code `3` is deferred

The read's completion is read; the write's, at `0xBFC0B7F4`, is not. Implemented by
symmetry with `FIO-7a` plus `FIO-4`, and marked here as the one thing in this group taken
on a structural argument rather than from the disassembly.

## FIO-8: The channel-busy test is made twice

Once at entry and once after the mode split, with nothing between that could change it.
Reproduced; it costs a load.

## FIO-9: Target-only in the same place as `DIR-13`

Nothing new. The frame loops reach the transport through the same seven `B0` thunks the
directory uses, and everything else — `FIO-2`'s walk, `FIO-3`'s scan, `FIO-4`'s
reallocation, the chunking and the return convention — is portable and host-testable
against the same fake card.

## FIO-10: What the self-test can add

Nothing past `DIR-14`'s answer. The emulator has no controller port, so a `read` on a
descriptor that could not be opened is unreachable; the step would have to fake an open,
and faking one is what `tests/` is for. Group 3b's self-test contribution is that
`DIR-14`'s step still passes with `read` and `write` wired into the descriptor instead of
the shared stub.

## Requirements summary

| ID | Requirement |
| --- | --- |
| FIO-1 | The card's first block, completely; data block `N` starts at frame `64*(N+1)`. |
| FIO-2 | A file offset becomes a sector by walking the chain from `+0x24`. |
| FIO-2a | `sectorOf`'s `-1` is caught by the transport's range check, not by its callers. |
| FIO-3 | The broken-frame list is a remap table; frame `36+i` replaces slot `i`'s. |
| FIO-3a | A slot is unused (`-1`), a dead spare (`-2`), or a live remapping. |
| FIO-4 | A frame the card will not write is retired and its data moved to a spare. |
| FIO-5 | Both entry points check alignment and start-past-end, and round up to frames. |
| FIO-5a | `mode` bit `0x8000` means something different here than at `open`. |
| FIO-6 | The synchronous path, chunked by block. |
| FIO-6a | The frame loop, one untimed wait per frame. |
| FIO-6b | A refused request and a failed one report the same thing. |
| FIO-6c | The byte count comes back only for a whole number of frames; `-1` is overloaded. |
| FIO-7 | The asynchronous path records the request and starts one frame. |
| FIO-7a | Each completion advances by one frame and starts the next. |
| FIO-7b | A refused continuation makes the driver forge an outcome. |
| FIO-7c | A zero-frame asynchronous request completes itself. |
| FIO-7d | The write's completion is implemented by symmetry, not from the disassembly. |
| FIO-8 | The channel-busy test is made twice. |
| FIO-9 | No target-only surface beyond `DIR-13`'s. |
| FIO-10 | The self-test gains nothing past `DIR-14`. |
