# Analysis: The File Control Block Table

The table every file function funnels through, and the two helpers that manage it.
[`22-errno-and-file-table.md`](22-errno-and-file-table.md) established the geometry from
the outside; this reads the helpers themselves and the seven call sites that use them.

`open`, `read`, `write`, `close`, `lseek` and `ioctl` are read here only far enough to
establish the control block's layout and the shared validation shape. Their behaviour is
deliberately **not** settled — that is the next group, and it needs the device
descriptor's operation table, which is still unread.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3060 0x3108   # both helpers
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2958 0x2a64   # open, for the layout
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2a64 0x2b28   # lseek
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2b28 0x2c94   # read
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2efc 0x2fc8   # ioctl
tools/romdis.py assets/SCPH-7000.bin $K --range 0x346c 0x34b4   # isatty
tools/romdis.py assets/SCPH-1000.bin $K --range 0x2ff8 0x30a0   # the same two helpers
```

## Identification

| Kernel address | Size | Function |
| --- | --- | --- |
| `0x3060` | `0x68` | `allocFileControlBlock()` — first slot with a zeroed flags word |
| `0x30C8` | `0x40` | `fileControlBlock(fd)` — descriptor number to control block |

Neither is a syscall. Both are internal, and between them they are the whole of the
table's management: one hands out a block, the other translates a number back.

## `0x30C8` `fileControlBlock(fd)`

```
if (fd < 0 || fd >= 0x10) return 0
return 0x8648 + fd * 0x2C
```

Sixteen instructions, no memory access, no side effect. Three things are worth stating
because every file function inherits them.

**It is a bounds check and nothing else.** It does not look at the flags word, so an
in-range descriptor that was never opened comes back as a non-null pointer to a zeroed
block. Deciding whether a block is *live* is left to the caller, and six of the seven
callers do it with the same two lines (see below).

**The stride is computed, not multiplied.** `((fd*4 - fd)*4 - fd)*4` is `fd * 44`. The
R3000A's `mult` writes `hi`/`lo` and costs a stall to read back, so a constant multiply by
a small odd number is cheaper as shifts and subtracts. It is worth recognising on sight —
the same shape appears wherever a table stride is not a power of two, and `open`'s
reverse direction uses a real `div` for exactly the same reason it cannot be avoided.

**Out of range is `0`, not `-1`.** The sentinel is a null pointer, which is why every
caller's rejection test starts with `f == 0`.

### Identical in all three images

Instruction for instruction, only the table base differs:

| Image | Table base | Table end | `errno` |
| --- | --- | --- | --- |
| SCPH-1000 | `0x8670` | `0x8930` | `0x8630` |
| SCPH-7000 | `0x8648` | `0x8908` | `0x8640` |
| SCPH-7502 | `0x8648` | `0x8908` | `0x8640` |

The limit `0x10` and the stride `0x2C` are the same in all three; `(end - base) / 0x2C` is
16 in all three. So the count and the entry size are properties of the design and the
addresses are not — they move with whatever else the build placed before them. Same
conclusion as `DEV-2` reached for the device table, and for the same reason: nothing
outside the kernel is shown reading either address.

## `0x3060` `allocFileControlBlock()`

```
for (f = 0x8648; f < 0x8908; f += 0x2C)
    if (f->flags == 0) return f
printError("...", "...")        # 0x2FC8
return 0
```

First fit, lowest index first, and **`flags == 0` is the only definition of free**. Not a
separate in-use bit, not the open bit `0x1000` — the whole word being zero.

That matters more than it looks, because `open` assigns its `mode` argument straight into
that word (below). `open(name, 0)` therefore produces a block the allocator will
immediately hand out again, and which every validating caller rejects. Nothing in the
image guards against it.

The failure path calls `0x2FC8`, which formats two strings through `0x6AE0` and then calls
`0x6AF0` with `1`. `0x6AE0` is the same routine `lseek` and `read` use for their
diagnostics; neither it nor `0x6AF0` is read here. The point that is established is that
the table being full is **reported and then returned from** — `0` comes back to the
caller either way.

## The control block

`0x2C` bytes, eleven words. Eight are now accounted for, up from five:

| Offset | Field | Established by |
| --- | --- | --- |
| `0x00` | flags — `0` means free; also `open`'s `mode` argument verbatim | allocator, `open`, `ioctl` |
| `0x04` | second output of `open`'s name resolver (`0x31E8`) | `open` |
| `0x08` | the caller's buffer, stored by `read`/`write` | `read`, `write` |
| `0x0C` | the caller's length, stored and then rewritten in blocks | `read`, `write` |
| `0x10` | file position; advanced by `read`/`write`, set by `lseek`, zeroed by `open` | `lseek`, `read`, `write`, `open` |
| `0x14` | a **copy of the owning device's flag word** (device `+0x04`) | `open`, `read`, `write` |
| `0x18` | this file's error code | `_get_error`, `close`, `read`, `ioctl` |
| `0x1C` | pointer to the owning device descriptor | all of them |
| `0x28` | the block's own descriptor number, written by `open` | `open` |

`0x20` and `0x24` are still unaccounted for.

### `+0x14` is not `+0x00`

[`22-errno-and-file-table.md`](22-errno-and-file-table.md) recorded that "bit `0x10` of
the flags selects a different path in `read`". The bit is real and the path is real, but
it is tested on `+0x14`, not on the flags word — and `+0x14` is a copy of the device's
flags, taken once at `open`:

```
f->[0x14] = device->[0x04]          # open, 0x29E8
...
if (f->[0x14] & 0x10) ...           # read, 0x2B78
```

So the bit describes the *device*, not the file, and it is cached in the block so the
hot path does not chase the device pointer. `isatty` reads the same word straight from
the device (`device->[0x04] & 2`), which is what makes the two readings comparable and
the correction certain. That document is amended.

### The layout is an interface

The kernel owns the table, but not the struct. `open`, `read`, `write`, `close` and
`ioctl` all pass the control block as the first argument to a device-supplied entry
point, so a third-party device driver sees these offsets. The same argument `DEV-3` makes
for the device descriptor applies here in the opposite direction: the address of the
table is ours, the shape of an entry is not.

## The validation every caller repeats

Seven functions call `0x30C8`. Six of them follow it with the identical two-line test:

```
f = fileControlBlock(fd)
if (f == 0 || f->flags == 0) { errno = 9; return -1 }
```

| Slot | Address | Rejection test |
| --- | --- | --- |
| `B0(33h)` `lseek` | `0x2A64` | `f == 0 \|\| f->flags == 0` |
| `B0(34h)` `read` | `0x2B28` | `f == 0 \|\| f->flags == 0` |
| `B0(35h)` `write` | `0x2C94` | `f == 0 \|\| f->flags == 0` |
| `B0(36h)` `close` | `0x2E00` | `f == 0 \|\| f->flags == 0` |
| `B0(37h)` `ioctl` | `0x2EFC` | `f == 0 \|\| f->flags == 0` |
| `B0(55h)` `_get_error` | `0x2E98` | `f == 0 \|\| f->flags == 0` |
| `B0(39h)` `isatty` | `0x346C` | `f == 0` **only** |

`B0(32h)` `open` does not call it at all — it allocates instead.

Two consequences.

**The test is `flags == 0`, not `flags & 0x1000`.** A block with any bit set passes,
including one whose `mode` never contained the open bit. Already noted for `_get_error`
in the previous document; it holds for all six.

**`isatty` omits the test.** On an in-range descriptor that was never opened it reads
`f->[0x1C]` — zero — and then loads from address `0x4`. The R3000A here has no MMU and
`0x4` is inside the exception vector area, so this does not fault: it reads whatever
instruction word is there and returns a bit out of it. Defined on the machine, garbage as
an answer. That is a decision for the group that implements `isatty`, not this one, but
it is the reason the validator's contract has to be written down precisely rather than
tightened.

## `errno` values

Four are written, all as literals, all to the single word:

| Value | Written by | Conventional name |
| --- | --- | --- |
| `9` | every rejection above | `EBADF` |
| `0x13` | `open`, when the name resolver fails | `ENODEV` |
| `0x16` | `lseek`, on an unrecognised `whence` | `EINVAL` |
| `0x18` | `open`, when the table is full | `EMFILE` |

The four numbers match the conventional `errno` numbering, which is evidence that the
reference was built against a C library whose header used it. Nothing in the image names
them, so the names are an inference and the numbers are not.

`errno` is only ever written, never cleared — no path resets it on success. `_get_errno`
(`B0(54h)`) returns it without clearing, so a caller reads the last error from any
descriptor, at any time in the past.

## What this leaves

Settled: the table, both helpers, eight of the eleven control-block words, the four
`errno` values, and the exact validation contract.

Not settled, and needed before `open`/`read`/`write`/`close` can be specified:

- The **device descriptor's operation table**. Six offsets are now known to be entry
  points — device `+0x14` (`open`), `+0x18` (`read`/`write` buffered), `+0x1C` (`close`),
  `+0x20` (`ioctl`), `+0x24` (`read`/`write` direct) — but their signatures are only
  partly visible and `DEV-3` still calls all of them reserved.
- The **name resolver** at `0x31E8`, which turns `"cdrom:\FOO"` into a device and the two
  values `open` stores at `+0x00`'s sibling `+0x04`.
- Device flag bits `0x02`, `0x04` and `0x10`, and control block words `0x20` and `0x24`.
- `0x6AE0`, `0x6AF0` and `0x2FC8` — the diagnostic path.
- The word at `0x8908`, immediately after the table, which `B0(38h)` loads. It is not
  part of the table; the allocator uses `0x8908` purely as the loop's limit.
