# Analysis: `errno` and the File Descriptor Table

Reconnaissance for the file abstraction, plus the two functions that expose its error
state. **Partial by design**: `open`, `read`, `write` and `close` are not read here, and
what is recorded is only what three small routines establish beyond doubt.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2eec 0x2efc   # B0(54h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2e98 0x2eec   # B0(55h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3e80 0x3f04   # C0(16h), for the table
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `B0(54h)` | `0x2EEC` | `0x10` | `_get_errno()` |
| `B0(55h)` | `0x2E98` | `0x54` | `_get_error(fd)` |

## The two variables

| Address | Contents |
| --- | --- |
| `0x8640` | `errno` |
| `0x8648` | file control block table base |

`errno` is a single word. The only value seen so far is `9` — `EBADF` — written on every
path that rejects a file descriptor.

## The table's geometry

From `C0(16h)` at `0x3E80`, which walks the whole table:

```
for (f = 0x8648; f < 0x8908; f += 0x2C)
    if (f->flags & 0x1000)
        ioctl((f - 0x8648) / 0x2C, 0x6602, 0)
```

So the table is **16 entries of `0x2C` bytes**: `(0x8908 - 0x8648) / 0x2C = 16`. The index
is recovered by dividing, which is also how a control block turns back into a descriptor
number.

`0x2C` is 44 bytes, eleven words.

## The control block, as far as three routines establish it

| Offset | Field | Established by |
| --- | --- | --- |
| `0x00` | flags — `0` means unused; bit `0x1000` means open | `_get_error`, `C0(16h)` |
| `0x08` | written from `read`'s buffer argument | `read` |
| `0x0C` | written from `read`'s length argument | `read` |
| `0x18` | this file's error code, what `_get_error` returns | `_get_error` |
| `0x1C` | pointer to the owning device descriptor | `read` |

The remaining six words are not accounted for. A bit `0x10` selects a different path in
`read` — a device-supplied entry point at device`+0x24` is called directly instead of the
buffered path — but what the bit *means* is not established, and neither is the device
descriptor's operation layout beyond that one offset.

> **Amended by [`23-file-descriptor-table.md`](23-file-descriptor-table.md).** That bit is
> tested on `+0x14`, not on the flags word at `+0x00`, and `+0x14` holds a copy of the
> owning device's flag word taken at `open`. So it describes the device, not the file.
> Three more words are accounted for there as well.

## `B0(54h)` `_get_errno`

```
return *(0x8640)
```

Four instructions, no validation, no clearing. A caller reads the last error and the
variable keeps its value.

## `B0(55h)` `_get_error(fd)`

```
f = fileControlBlock(fd)            # 0x30C8, not read
if (f == 0 || f->flags == 0) { *(0x8640) = 9; return -1 }
return f->error                     # +0x18
```

Two rejections, one test: a null control block **or** a zeroed flags word. Note the test
is `flags == 0`, not `!(flags & 0x1000)` — a block with any flag bit set passes here even
if the open bit is not among them.

Asking for the error of a bad descriptor is itself an error, and it overwrites `errno`
with `EBADF`. So `_get_error` is not a pure reader: a failed call destroys the global
error state the caller may have been about to read with `_get_errno`.

## What this leaves

`0x30C8` — the descriptor-to-control-block helper both `_get_error` and `read` go
through — is **not read**. It is the next thing to disassemble: it decides what a valid
descriptor is, and every file function funnels through it.

Nothing here is enough to implement `open`/`read`/`write`/`close`. What it does settle is
the table geometry, the error variable's address and value, and the shape of the
validation every file function repeats — which is what the next pass needs to build on.
