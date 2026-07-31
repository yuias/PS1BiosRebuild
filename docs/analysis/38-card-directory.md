# Analysis: The Memory Card's Directory, and `open`

Group 3 of `docs/analysis/32-memory-card-survey.md`, first half. The `"bu"` device's
`open`, `close` and `deinit`, and the on-card directory they work through.

This is the first thing in the project to describe a **format on media** rather than a
register or a table in RAM.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0994c 0xbfc0996c   # deinit
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0996c 0xbfc09cdc   # open
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09cdc 0xbfc09d3c   # close
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0884c 0xbfc088a0   # the state reset
```

## The directory cache

A per-channel array in kernel RAM at `0xA000BA88`, `15` entries of `0x20` bytes —
`480` bytes per channel, indexed by `chan * 15 * 32`.

| Offset | Contents |
| --- | --- |
| `+0x00` | the entry's state, a word |
| `+0x04` | the file's size in bytes |
| `+0x08` | the next block, a **halfword**; `0xFFFF` ends the chain |
| `+0x0A` | the name, `0x14` bytes |

The state is tested as `state & 0xF0`, and four values are written:

| Value | Meaning |
| --- | --- |
| `0xA0` | free |
| `0x51` | the first block of a file |
| `0x52` | a middle block |
| `0x53` | the last block, or the only one |

`0x51`-`0x53` are `'Q'`, `'R'` and `'S'`, which is unlikely to be a coincidence and is
not evidence of anything either.

### Fifteen blocks, of `0x2000` bytes each

The count comes from `open`'s loop bound and the size from its arithmetic: it multiplies
a block count by `1 << 13`, so a block is **8 KiB**. Fifteen of them is `120` KiB, which
is a memory card less its first block — the directory's own.

## `open(fcb, name, mode)`

Three arguments, not `FILE-2a`'s two. `psxOpen` passes the control block and the
filename; the third is the **mode**, and this device is the first thing that reads it.

```
fcb->error = 0x10                       # set first, cleared by success
chan = fcb->unit / 16
if (busy[chan] != 0) return 1           # a transfer is already in flight
resetState()
if ((mode & 0x8000) != 0x8000):
    if (readDirectory(fcb->unit) == 0) return 1
if ((mode & 0x0200) == 0x0200):  -> create
else:                            -> open an existing file
```

- **`mode & 0x8000` skips the directory read.** With it set, `open` trusts the cache it
  already has.
- **`mode & 0x0200` is create.** Without it, control goes to the lookup at `0xBFC09C58`,
  which is not read here.
- **`fcb->error` is `0x10` on entry** and is overwritten by every failure below, so the
  value a caller sees names the last thing that went wrong rather than the first.

### Creating

```
requested = (mode >> 16) << 13          # the high half of mode is a block count
fcb->size = requested                   # control block +0x20
free = count of entries whose state & 0xF0 == 0xA0
if (free << 13 < requested) { fcb->error = 0x1C; return 1 }

blocks = requested / 0x2000, rounded up
for each of the 15 entries, taking the first `blocks` free ones:
    the first:      state = 0x51, size = requested, name = the filename (0x14 bytes)
    each next:      the previous entry's next = this index
                    state = 0x52
    the last:       next = 0xFFFF
                    state = 0x53, but only if two or more blocks were claimed
writeDirectory(fcb->unit, marks)        # 0xBFC098A8
if (writeDirectory failed):
    walk the chain back, marking every entry free again
    fcb->error = 0x10
    return 1
```

`marks` is a local array of fifteen words, one per directory entry: `0x51` on the head,
`0x52` on each continuation block, `0` on everything untouched. It is how the write is told
which frames changed — see [`39-card-directory-io.md`](39-card-directory-io.md) §7.

Five things.

- **A one-block file's entry stays `0x51`.** `0x53` is written over the *last* entry only
  when two or more blocks were claimed. Corrected in `39` §5; the earlier reading here was
  the other way round, and the directory load's reachability pass depends on it.

- **The size lives in `open`'s `mode`.** The high sixteen bits are a block count, so
  `open("bu00:name", 0x00020200 | ...)` asks for two blocks. This is the first meaning
  ever established for any of `mode`'s bits beyond `SIO-7c`'s `0x02` and `0x04`, and it is
  not a bit — it is a field.
- **Control block `+0x20` is the file's size in bytes.** `docs/spec/21`'s `FD-10` listed
  `+0x20` and `+0x24` as "not accounted for"; `+0x20` is accounted for now.
- **The blocks need not be contiguous.** The chain is built through `+0x08` as free
  entries are found, so a fragmented card still allocates.
- **A failed directory write is rolled back.** The chain is walked and every entry
  returned to `0xA0`. That is the only rollback anywhere in this subsystem — and as
  written it does not terminate, because the walk stores `0xFFFF` into the link it is
  about to follow and then reads it back. `39` §7 has the instruction sequence and the
  `HEAP-0` judgement.

### The three errno values

| Value | Set when |
| --- | --- |
| `0x10` | on entry, and after a failed directory write |
| `0x11` | creating a file whose name a live entry already has |
| `0x1C` | not enough free blocks |

`0x1C` is `ENOSPC` by convention. `0x10` and `0x11` do not match the conventional
numbering the four in `FD-6` do, so no name is assigned to them. The open-an-existing-file
path has a fourth, `2`, for "not found" (`39` §8).

## `close(fcb)` and `deinit()`

```
close(fcb):
    if (busy[fcb->unit / 16] != 0) return 1
    resetState()
    return 0

deinit():
    resetState()
```

- **`close` can fail**, and returns `1` when the channel is busy. `FILE-6a` frees the
  descriptor anyway, so a `close` during a transfer loses the handle and leaves the
  transfer running.
- **Neither writes anything back.** A file's directory entry is written when it is
  created, not when it is closed, so nothing is lost by not closing — and nothing is
  flushed by closing either.
- `resetState` (`0xBFC0884C`) clears five words of driver state and calls `0xBFC0C354`,
  neither of which is read here.

## What this leaves

Settled: the directory's layout, the four entry states, the block geometry, `open`'s
create path, `mode`'s size field, control block `+0x20`, `close` and `deinit`.

Not settled here, all four closed in [`39-card-directory-io.md`](39-card-directory-io.md):

- `0xBFC09C58`, the open-an-existing-file path, and `0xBFC0A754`, the name lookup.
- `0xBFC089C0`, the directory read, and `0xBFC098A8`, the directory write. Both go through
  the card layer this project already has.
- What the directory's own block holds, and where the checksum a real card keeps in each
  frame is verified.
- `0xBFC0C354`, and the five words `resetState` clears.

Still open:

- `read` (`0xBFC09D3C`) and `write` (`0xBFC0A080`) — group 3b.
