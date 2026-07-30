# Analysis: The File Functions and the Device Operation Table

`B0(32h)`-`B0(37h)` and `B0(39h)`, the device entry points they dispatch through, and the
filename resolver `open` uses. Everything the file abstraction still needed after
[`23-file-descriptor-table.md`](23-file-descriptor-table.md) settled the table.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2958 0x2a64   # open
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2a64 0x2b28   # lseek
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2b28 0x2c94   # read
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2c94 0x2e00   # write
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2e00 0x2e98   # close
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2efc 0x2fc8   # ioctl
tools/romdis.py assets/SCPH-7000.bin $K --range 0x346c 0x34b4   # isatty
tools/romdis.py assets/SCPH-7000.bin $K --range 0x31e8 0x33a4   # the name resolver
tools/romdis.py assets/SCPH-7000.bin $K --range 0x33a4 0x346c   # the same-unit predicate
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3e80 0x3f04   # C0(16h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc086b0 0xbfc086d0   # A0(99h)
```

## Identification

| Slot | Address | Function |
| --- | --- | --- |
| `B0(32h)` | `0x2958` | `open(name, mode)` |
| `B0(33h)` | `0x2A64` | `lseek(fd, offset, whence)` |
| `B0(34h)` | `0x2B28` | `read(fd, buf, len)` |
| `B0(35h)` | `0x2C94` | `write(fd, buf, len)` |
| `B0(36h)` | `0x2E00` | `close(fd)` |
| `B0(37h)` | `0x2EFC` | `ioctl(fd, cmd, arg)` |
| `B0(39h)` | `0x346C` | `isatty(fd)` |
| `C0(16h)` | `0x3E80` | the sync broadcast `read`/`write` open with |
| — | `0x31E8` | `resolveName(name, &device, &unit)` |
| — | `0x33A4` | `sameUnit(fd1, fd2)` — not reached from any table |

---

## The device operation table

`DEV-3` recorded a `0x50`-byte descriptor with `name` at `0x00`, `init` at `0x10` and
`deinit` at `0x48`, and called everything else reserved. It is not reserved: `+0x10`
through `+0x4C` is a table of **sixteen** entry points, and the four words before it are
data.

The call sites give the offsets; four real descriptors in the reference ROM give the
whole shape at once. `A0(99h)`, `A0(98h)`, `A0(96h)` and `A0(97h)` each pass one address
to the ROM's `AddDevice` thunk:

| Device | Descriptor | `name` | `+0x04` flags | `+0x08` | `+0x0C` |
| --- | --- | --- | --- | --- | --- |
| dummy tty | `0xBFC0E350` | `"tty"` | `0x01` | `1` | `"CONSOLE"` |
| serial tty | `0xBFC0E59C` | `"tty"` | `0x03` | `1` | `"CONSOLE"` |
| CD-ROM | `0xBFC0E2F0` | `"cdrom"` | `0x14` | `0x800` | `"CD-ROM"` |
| memory card | `0xBFC0E3E4` | `"bu"` | `0x14` | `0x80` | `"MEMORY CARD"` |

`0x800` is a CD sector and `0x80` a memory card frame, which is what identifies `+0x08`
as a block size. `+0x0C` is a human-readable description, a field `DEV-3` did not know
about at all.

### The entry points

| Offset | Signature | Established by |
| --- | --- | --- |
| `+0x10` | `init()` | `AddDevice` (`DEV-4`) |
| `+0x14` | `open(fcb, name)` | `open`, `0x2A04` |
| `+0x18` | `transfer(fcb, dir)` — `1` read, `2` write | `read` `0x2C48`, `write` `0x2DB4` |
| `+0x1C` | `close(fcb)` | `close`, `0x2E58` |
| `+0x20` | `ioctl(fcb, cmd, arg)` | `ioctl`, `0x2F8C` |
| `+0x24` | `read(fcb, buf, len)` | `read`, `0x2BA0` |
| `+0x28` | `write(fcb, buf, len)` | `write`, `0x2D0C` |
| `+0x2C`-`+0x44` | seven more | none of these seven functions |
| `+0x48` | `deinit()` | `RemoveDevice` (`DEV-5`) |
| `+0x4C` | one more | — |

`+0x2C` through `+0x44` and `+0x4C` are populated on the memory card and partly on the
CD-ROM, and none of the functions read here calls them. They are the directory API —
`firstfile`/`nextfile`/`erase`/`rename`/`format` and whatever else — and stay unread.

Unused slots are not null. Every device points its unimplemented entries at one shared
stub, `0xBFC06FDC`, so a descriptor is always fully populated and a dispatch never has to
check for null. `AddDummyTtyDevice`'s descriptor is sixteen copies of that stub, which is
what makes it a *dummy* rather than a partial device.

**`open` takes two arguments.** `resolveName` returns a pointer to the filename past the
device prefix, and `open` leaves it in `$a1` across the whole of its field setup — nothing
between `0x29A8` and the `jalr` at `0x2A04` writes `$a1`. It is deliberate argument
passing, not a leftover: the control block carries the device and the unit, and the name
remainder is what tells the device *which file*.

### The flag word at `+0x04`

| Bit | Meaning | Evidence |
| --- | --- | --- |
| `0x01` | **unestablished** | set on both tty descriptors, clear on `cdrom` and `bu` |
| `0x02` | `isatty` reports true | `isatty` tests exactly this |
| `0x04` | block device — `+0x08` is meaningful | `read`/`write` divide by `+0x08` under it |
| `0x10` | use the direct entry points, not `transfer` | `read`/`write` select on it |

The four descriptors are consistent with every use:

- Serial tty is `0x03` — a tty, not a block device, buffered. Its `+0x18` is real and its
  `+0x24`/`+0x28` are the stub.
- CD-ROM and memory card are `0x14` — block devices on the direct path. Their `+0x18` is
  the stub and their `+0x24` is real.
- CD-ROM's `+0x28` is the stub while `bu`'s is real, which is a read-only device falling
  out of the same table rather than out of a permission check.
- The dummy tty is `0x01`, so **`isatty` on the dummy console returns 0** while on the
  serial one it returns 1.

Bit `0x01` is set on exactly the two devices that are not block devices, so "character
device" is the obvious guess. Nothing reads it, so it stays a guess.

---

## `0x31E8` `resolveName(name, &device, &unit)`

```
skip leading ' '
*unit = 0
copy characters up to ':' or NUL into a stack buffer
if there was no ':':  device = findDevice(whole string); unit stays 0
else:
    walk back over the trailing run of characters classed digit|hexdigit (0x44)
    parse that run as HEXADECIMAL into *unit
    truncate the buffer at the run's start
    device = findDevice(buffer)
if (device == 0) return -1
return the pointer just past the ':'
```

So `"bu00:\FOO"` yields device `"bu"`, unit `0`, remainder `"\FOO"`.

**The unit is parsed in hexadecimal.** The character class mask is `0x44` — `kCtypeDigit |
kCtypeHexDigit` — and the per-digit base is chosen by re-testing `0x04` alone: a decimal
digit subtracts `'0'`, anything else subtracts `0x37`, which is correct for `'A'`-`'F'`
after the `toupper` at `0x6A90`. `"bu1f:"` is unit 31.

Consequences worth stating because they are surprising:

- The digit run is taken from the **end** of the device name, so the split point depends
  on the characters, not on a fixed prefix length. A device registered as `"cd0"` could
  never be opened — the `0` would always be parsed as a unit.
- **The backwards walk has no lower bound.** The loop at `0x32BC` decrements its index
  and re-tests without comparing against the start of the buffer, so a name of nothing
  but hex digits walks off the front of the stack frame and stops at whatever non-hex
  byte is there. `"cd"` is such a name — it is the number `0xCD` — which is why the
  reference's own devices are called `"cdrom"` and `"bu"` and not `"cd"` and `"bu0"`.
  The mirror image of the copy loop's overrun, and undefined for the same reason.
- Lower case works, because of the `toupper`.
- A name with no `':'` still resolves, with unit `0` and the whole string as the device
  name, and then returns a pointer to the terminating NUL.

`findDevice` (`0x3108`) walks the device table comparing with `strcmp` through the A0
vector, and on failure prints the name, prints a fixed message, and calls `0x3DAC`.

## `0x33A4` `sameUnit(fd1, fd2)`

Not in any table, and not called by anything read here. It bounds-checks both descriptors
against `0x10`, resolves both control blocks, and returns `1` when their `+0x1C` device
pointers **and** their `+0x04` words are both equal.

That closes `+0x04`: it is the **unit number** the filename carried. Nothing else would be
compared alongside the device to decide two descriptors are the same target.

---

## The seven functions

### `B0(32h)` `open(name, mode)`

```
f = allocFileControlBlock()
if (f == 0) { errno = EMFILE(0x18); return -1 }
rest = resolveName(name, &device, &unit)
if (rest == -1) { errno = ENODEV(0x13); f->flags = 0; return -1 }
f->flags   = mode                 # verbatim
f->unit    = unit
f->device  = device
f->device_flags = device->flags   # the copy, FD-3a
r = device->open(f, rest)
if (r != 0) { errno = f->error; f->flags = 0; return -1 }
f->position = 0
f->descriptor = (f - base) / 0x2C
return f->descriptor
```

Both failure paths after the allocation clear `flags`, which is what returns the slot.
The position is zeroed **after** the device's `open`, so a device that seeks during open
has its work discarded.

### `B0(36h)` `close(fd)`

```
f = fcb(fd); reject if (f == 0 || f->flags == 0) with EBADF
r = f->device->close(f)
f->flags = 0                      # unconditional
if (r != 0) { errno = f->error; return -1 }
return fd
```

The `flags = 0` sits in the branch delay slot of the result test, so **the descriptor is
freed whether or not the device's close succeeded**. A failed close still loses the
handle; there is nothing to retry with.

### `B0(33h)` `lseek(fd, offset, whence)`

```
f = fcb(fd); reject with EBADF
switch (whence):
  0: f->position  = offset
  1: f->position += offset
  2: (nothing)
  default: printf(...); errno = EINVAL(0x16); f->error = EINVAL; return -1
return f->position
```

**`whence == 2` is accepted and does nothing.** It falls through the range test into the
common return, so `SEEK_END` reports the current position instead of the end of the file
and instead of an error. Only a fourth value is rejected.

The position is never checked against a device size, and nothing consults the device at
all — `lseek` is pure arithmetic on the control block.

### `B0(34h)` `read(fd, buf, len)` and `B0(35h)` `write(fd, buf, len)`

The same shape, differing in three places:

```
f = fcb(fd); reject with EBADF
C0(16h)()                                    # see below
if (f->device_flags & 0x10):
    r = f->device->[+0x24 read | +0x28 write](f, buf, len)
    goto finish
f->buffer = buf
f->length = len
d = f->device
if (d->flags & 0x04):
    if (f->position % d->blocksize != 0) { printf(...); return -1 }
    f->length = f->length / d->blocksize      # length is now in BLOCKS
r = d->transfer(f, [1 read | 2 write])
if (r > 0) f->position += r
finish:
if (r < 0) errno = f->error
return r
```

Four things:

- **The direct path does not touch `buffer`, `length` or `position`.** A device on the
  `0x10` path owns all three, and the kernel does not advance the position for it.
- **`length` is rewritten in place, in blocks.** On the buffered path a block device sees
  a count of blocks in `+0x0C`, not a count of bytes. The caller's byte count is gone.
- **Division, not rounding.** A partial trailing block is silently dropped, and a length
  below one block becomes zero.
- **A block size of `0` traps.** The `divu` is followed by the compiler's `break 0x7`
  guard, so a device advertising `0x04` with `+0x08` zero takes a breakpoint exception
  rather than failing.

The misaligned-position rejection returns `-1` **without setting `errno`** — it is the
only failure path in either function that does not.

### `C0(16h)`, the broadcast

```
for (f = base; f < end; f += 0x2C)
    if (f->flags & 0x1000)
        ioctl((f - base) / 0x2C, 0x6602, 0)
```

`read` and `write` each call this **before doing anything else**, so every read and every
write sends command `0x6602` to the device of *every* open descriptor, not just its own.
What `0x6602` means is not established; `ioctl` does not special-case it, so it reaches
`device->ioctl` unchanged.

Note the test is `flags & 0x1000` — the only place in the whole group that looks at that
bit rather than at `flags == 0`. So `0x1000` does mean "open", and every other function
simply does not use it (`FD-8`).

### `B0(37h)` `ioctl(fd, cmd, arg)`

```
f = fcb(fd); reject with EBADF, return -1
if (cmd == 0x6601):
    if (arg != 0) f->flags |= 0x04 else f->flags &= ~0x04
    return 1
r = f->device->ioctl(f, cmd, arg)
if (r >= 0) return 1
errno = f->error
return 0
```

Command `0x6601` is handled entirely in the kernel and sets or clears bit `0x04` of the
**control block's** flags — a different word from the device flag `0x04` that `read` tests.
What the bit does is not established; nothing read here consults it.

The return values do not line up with the rest of the group: `-1` for a bad descriptor,
`1` for success, `0` for a device failure. A caller testing `< 0` misses the device
failure and a caller testing `== 0` misses the bad descriptor.

### `B0(39h)` `isatty(fd)`

```
f = fcb(fd)
if (f == 0) return 0
return (f->device->flags & 0x02) != 0
```

**No flags test**, unlike the other six (`docs/analysis/23`). On an in-range descriptor
that was never opened, `f->device` is `0` and the load reads address `0x04` — inside the
exception vector area. There is no MMU, so it does not fault: it reads an instruction word
and returns a bit out of it.

---

## What this leaves

Settled: all seven functions, the operation table's seven used entry points, the flag
bits `0x02`/`0x04`/`0x10`, the resolver, and `+0x04` of the control block.

Not settled:

- Device flag bit `0x01`, and entry points `+0x2C`-`+0x44` and `+0x4C` — the directory API.
- Control block words `+0x20` and `+0x24`, and what the `flags` bit `0x04` that
  `ioctl(0x6601)` toggles is for.
- `0x6602`, and why a transfer on one descriptor has to notify every other one.
- `0x3DAC`, `findDevice`'s failure tail.
- Every device implementation. Nothing here needs one — the seven functions dispatch and
  do not care — but nothing can be *exercised* without one either.
