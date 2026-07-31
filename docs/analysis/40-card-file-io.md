# Analysis: The Memory Card's `read` and `write`

Group 3b of `docs/analysis/32-memory-card-survey.md`. The `"bu"` device's two transfer
entry points, and everything they need that group 3a did not.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09d3c 0xbfc0a080   # read
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a080 0xbfc0a3d4   # write
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0a3d4 0xbfc0a43c   # file frame -> sector
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09540 0xbfc09598   # the broken-sector lookup
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc091cc 0xbfc092ec   # the read's frame loop
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc092ec 0xbfc09540   # the write's frame loop
```

The two are the same function twice, and the differences are worth naming first:

| | `read` `0xBFC09D3C` | `write` `0xBFC0A080` |
| --- | --- | --- |
| operation code | `2` | `3` |
| transport call | `B0(4Fh)` | `B0(4Eh)` |
| frame loop | `0xBFC091CC` | `0xBFC092EC` |
| extra state | — | the mapped sector, a halfword at `0xA0009F88 + chan*2` |

Everything else below is common to both.

## 1. The frame map, finished

`docs/spec/33`'s `DIR-2` mapped frames `0`, `1`-`15` and `16`-`35` and left the rest
unexplained. `sectorOf` and the broken-sector lookup account for all of it.

| Frame | Contents | Established by |
| --- | --- | --- |
| `0` | header | `DIR-2` |
| `1`-`15` | the fifteen directory entries | `DIR-2` |
| `16`-`35` | the broken-sector list, one frame number per frame | `DIR-2`, §3 |
| `36`-`55` | the twenty **replacement** frames | §3 |
| `63` | the write test | `DIR-6a` |
| `64`-`1023` | the fifteen data blocks, `64` frames each | §2 |

So block `N` of a file's chain occupies frames `64*(N+1)` through `64*(N+2)-1`, and the
`+64` is the directory's own block getting out of the way. `CARD-4b`'s sector limit of
`0x400` is exactly `64 * 16`.

## 2. `sectorOf(chan, entry, frame)` — `0xBFC0A3D4`

```
while (frame >= 64):
    next = dir[chan][entry].next
    frame -= 64
    if (next == 0xFFFF) return -1
    entry = next
return entry * 64 + frame + 64
```

A linear walk of the chain `DIR-1` builds, once per chunk. Two things.

- **The terminator is tested after the subtraction**, so a request that lands exactly on
  the first frame past the last block returns `-1` rather than walking off.
- **Neither caller checks for `-1`.** The synchronous path passes the result straight to
  the frame loop, which passes it to `_card_read`, which range-checks it (`CARD-4b`) and
  refuses — so the failure is caught, one layer lower than it was produced, and reported
  as a short transfer rather than as a bad offset.

## 3. The broken-sector list is a remap table — `0xBFC09540`

```
brokenSlot(chan, sector):
    sector = (int16_t)sector
    for i in 0..19:
        if (broken[chan][i] == sector) return i + 0x24
    return -1
```

`DIR-2` recorded that twenty words are cached from frames `16`-`35` and that nothing read
them back. This is the reader, and it settles what they are: **the frame number a
replacement stands in for**. Slot `i` names a broken frame; its replacement is frame
`0x24 + i`, which is `36 + i`.

Every frame the two loops transfer goes through this first, so a card that has retired a
frame keeps working transparently. `0xFFFFFFFF` in a slot matches no sector, which is why
`DIR-5b`'s invalidation fills the cache with it.

The sign extension to sixteen bits is the reference's, and is harmless: sectors are
`0`-`0x3FF`.

## 4. The two frame loops

`0xBFC091CC` for reading:

```
transferFrames(unit, sector, count, buffer):     # returns bytes moved
    for i in 0..count-1:
        s = brokenSlot(unit / 16, sector)
        if (s == -1) s = sector
        if (_card_read(unit, s, buffer) != 1) return 0
        ev = waitWhichFlag()
        if (ev != 0):
            lastError[unit / 16] = ev            # 0xA0009F80 + chan*4
            return bytesMoved
        ++sector; buffer += 0x80; bytesMoved += 0x80
    return bytesMoved
```

- **A refused request returns `0`, a failed one returns what it had moved.** The two are
  distinguishable only by `lastError`, which the refusal does not set — so a refusal
  reports whatever the previous failure was.
- `DIR-4b`'s untimed wait is here too, once per frame.

### The write's loop reallocates a bad frame

`0xBFC092EC` is the same shape until the outcome is checked, and then it is not: an
outcome of **`4`** — the fifth flag, `A0(AEh)`, `PROTO-9`'s spec `0x0200` — sends it into
a reallocation path. It re-maps the frame it has just failed to write, and calls
`0xBFC09598` with the buffer rewound by `0x80`.

`PROTO-9` recorded `0x0200` as "delivered by nothing in the entire subsystem" and left it
undelivered. This is its consumer: **the card reporting a frame it could not write**, and
the driver retiring that frame into the broken-sector list and rewriting the data into a
spare. That is what frames `36`-`55` are for.

### `0xBFC09598` — retiring a frame

```
reallocate(unit, badSector, buffer):
    broken = brokenList[unit / 16]
    for (;;):
        i = the first slot with broken[i] == -1
        if (i >= 20) return 0                        # no spare left
        broken[i] = -2                               # claimed, provisionally
        if (_card_write(unit, 0x24 + i, buffer) != 1) return 0
        if (waitOk() != 0) break
        # the spare would not take the data either -- leave it at -2 and try the next
    broken[i] = badSector
    frame = the channel's frame buffer
    bzero(frame, 0x80); memcpy(frame, &broken[i], 4); stampChecksum(frame)
    if (_card_write(unit, 0x10 + i, frame) != 1) return 0
    return waitOk()
```

So the twenty words have **three** kinds of value, not two:

| Value | Meaning |
| --- | --- |
| `-1` | the spare is unused |
| `-2` | the spare was tried and would not take data; permanently retired |
| anything else | the frame number this spare stands in for |

`-2` is written **before** the data goes to the spare and overwritten with the real frame
number only once it has. A spare that fails is therefore skipped by every later scan and
by `brokenSlot`, which matches neither `-1` nor `-2` against a real sector. The rescan
restarts from slot `0` each time, so the search is quadratic in the number of dead
spares — twenty at worst, which is why nobody cared.

Only the four bytes that changed are written back: the list frame is zeroed, given the one
word, stamped and sent. The other 124 bytes of frame `0x10 + i` are destroyed, which is
consistent with nothing ever reading them (§3).

## 5. What `read` and `write` do

```
read(fcb, buffer, length):
    fcb->error = 0x10
    chan = fcb->unit / 16
    if (operation[chan] != 0) return -1
    resetState()
    if ((fcb->position & 0x7F) != 0) { fcb->error = 0x16; return -1 }
    if (fcb->position >= fcb->size)  { fcb->error = 0x16; return -1 }

    first  = fcb->position >> 7            # the file's frame index
    frames = ceil(length / 0x80)
    if (fcb->flags & 0x8000) -> asynchronous
    else                     -> synchronous
```

- **The position must be frame-aligned.** `0x16` is `EINVAL` by convention, and it is the
  only new error value in this group.
- **The end-of-file test is `>=`, on `fcb->size`** — the byte size `DIR-9d` wrote at
  `open`. A read that starts inside the file and runs past its end is not rejected; only
  one that *starts* past it is.
- **The length is rounded up to whole frames**, so a `1`-byte read transfers `0x80` bytes
  into the caller's buffer. There is no partial-frame path anywhere.
- **`mode` bit `0x8000` selects asynchronous.** That is the same bit `DIR-9` reads as
  "skip the directory read" at `open`. One bit, two unrelated meanings, on the same word.

### The synchronous path

```
    while (frames > 0):
        room  = 64 - (first % 64)          # frames left in this block
        chunk = min(room, frames)
        moved = transferFrames(fcb->unit, sectorOf(chan, fcb->entry, first), chunk, buffer)
        if (moved != chunk * 0x80) break
        first += chunk; buffer += moved; done += chunk; frames -= chunk
    fcb->position += done * 0x80
    fcb->error = 0
    operation[chan] = 0
    if (length == done * 0x80) return length
    return -lastError[chan]
```

Chunked by block, because a chunk is contiguous on the card only within one block and the
chain decides where the next one is.

- **The return value is the byte count on success and the negated outcome index on
  failure**, so `read` answers `-1` for a refused request, `-2` for a timeout and `-3` for
  a card not seen before. Those collide with the `-1` every early check returns.
- **`fcb->position` advances by what moved**, so a short transfer leaves the descriptor
  usable and pointing at the frame that failed.

### The asynchronous path

Records the request in five per-channel words and starts only the **first** frame:

| Word | Contents |
| --- | --- |
| `0xA0009F20 + chan*4` | the operation code, `2` or `3` |
| `0xA0009F50 + chan*4` | the file frame index reached so far |
| `0xA0009F58 + chan*4` | the frames still to do |
| `0xA0009F78 + chan*4` | the buffer |
| `0xA0009F70 + chan*4` | the control block |

Then it returns `0` immediately. The rest of the transfer is driven by the completion
slots of `DIR-4e` — this is what the seven operation codes `DIR-4f` deferred are for, and
codes `2` and `3` are two of them.

Code `2`, at `0xBFC0B6BC`, is the read's:

```
if (--remaining[chan] == 0) { finishOperation(chan, 0x0004); return }
buffer[chan] += 0x80
ctlblock[chan]->position += 0x80
frameIndex[chan] += 1
sector = sectorOf(chan, ctlblock[chan]->entry, frameIndex[chan])
if (_card_read(unit, brokenSlot(sector), buffer[chan]) != 1):
    flag[0] = 0; flag[1] = 1                 # the driver forges an outcome
    finishOperation(chan, 0x8000)
```

One frame per completion, so the asynchronous path is the synchronous one turned inside
out — and it advances `fcb->position` a frame at a time, where the synchronous path
advances it once at the end. A caller polling the descriptor mid-transfer sees different
things depending on which path it asked for.

**The forged outcome is worth naming.** When the next request is refused there is no
transfer to report one, so the driver clears the Done flag and sets the Failed flag by
hand before finishing. It is the only place anything writes the flags other than the five
slots.

Code `3`, at `0xBFC0B7F4`, is the write's counterpart and is not read here.

**A zero-frame asynchronous request completes itself**: it clears the error, sets the Done
flag by hand and calls the shared completion, so a caller waiting on the event still gets
one.

The channel-busy test is made twice, once at entry and once after the mode split, with
nothing between that could change it.

## 6. What this leaves

Settled: the frame map, the chain walk, the broken-sector remap and what frames `36`-`55`
are, both frame loops, the alignment and end-of-file rules, the chunking, the return
convention, and the shape of the asynchronous request.

Not settled:

- Operation code `3`'s completion at `0xBFC0B7F4` — the write's, and the other place the
  reallocation of §4 is reached from.
- The remaining five operation codes (`DIR-4f`), which belong to the asynchronous
  A0-level API rather than to this group.
- What **delivers** spec `0x0200`. Its consumer is settled; its producer is not, and
  nothing in the transport (`docs/spec/32`) sends it.
- Whether anything ever sets `mode` bit `0x8000` on a `"bu"` descriptor, given `open`
  reads the same bit for something else.
- Group 4: the seven directory-API entry points, and `0xBFC0B170`, format.
