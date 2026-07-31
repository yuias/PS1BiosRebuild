# Specification: The File Functions

Derived from `docs/analysis/25-file-functions.md`. `B0(32h)`-`B0(37h)`, `B0(39h)` and the
`C0(16h)` broadcast two of them make, plus the device entry points they dispatch through
and the filename resolver `open` uses.

This completes the file abstraction as far as the kernel goes. What it does **not** do is
make a file openable: every one of these functions ends in a device-supplied entry point,
and no device exists yet. That is the next group.

## FILE-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `B0(32h)` | `open` | `int32_t (const char* name, int32_t mode)` |
| `B0(33h)` | `lseek` | `int32_t (int32_t fd, int32_t offset, int32_t whence)` |
| `B0(34h)` | `read` | `int32_t (int32_t fd, void* buf, int32_t len)` |
| `B0(35h)` | `write` | `int32_t (int32_t fd, const void* buf, int32_t len)` |
| `B0(36h)` | `close` | `int32_t (int32_t fd)` |
| `B0(37h)` | `ioctl` | `int32_t (int32_t fd, int32_t cmd, int32_t arg)` |
| `B0(39h)` | `isatty` | `int32_t (int32_t fd)` |
| `C0(16h)` | the sync broadcast | `void ()` |

`B0(38h)` `exit` is **not** here. It closes all sixteen descriptors and then leaves
through a routine that is unread, so it belongs with whatever settles process teardown.

## FILE-2: The device descriptor is an operation table

`DEV-3` described a `0x50`-byte descriptor with three known fields and everything else
reserved. It is now fully mapped and the reserved words go away:

| Offset | Field |
| --- | --- |
| `0x00` | `name` — free when `0` |
| `0x04` | flags — see `FILE-3` |
| `0x08` | block size |
| `0x0C` | description string |
| `0x10` | `init()` |
| `0x14` | `open(fcb, name)` |
| `0x18` | `transfer(fcb, dir)` — `1` read, `2` write |
| `0x1C` | `close(fcb)` |
| `0x20` | `ioctl(fcb, cmd, arg)` |
| `0x24` | `read(fcb, buf, len)` |
| `0x28` | `write(fcb, buf, len)` |
| `0x2C`-`0x44` | seven more, **still reserved** — the directory API |
| `0x48` | `deinit()` |
| `0x4C` | one more, **still reserved** |

The size stays `0x50` and every previously known offset stays where it was, so this
widens `DEV-3` rather than contradicting it.

### FILE-2a: `open` takes the rest of the filename, and `mode`

`device->open` is called with the control block, the pointer `resolveName` returned — the
filename past the device prefix — and `open`'s own `mode`. The control block carries the
device and the unit; the remainder is what names the file.

The third argument was recorded here as a leftover register, on the strength of nothing
reading it. `$a2` is reloaded with `mode` two instructions before the dispatch, for the
store into the control block's flags, and is still live at it — and `DIR-9` is a device
that reads it, where the high half is the file's size. Corrected.

That makes it the fourth thing `DEV-2a`, `ABORT-3` and `DIR-4a` have in common: a
conclusion of "nothing reads it" drawn before the readers were written.

### FILE-2b: Unused entry points are a stub, never null

Every reference device points its unimplemented entries at one shared do-nothing routine,
so a descriptor is always fully populated and no dispatch checks for null. Our devices
must do the same, and the file functions must **not** add a null check the reference does
not have — a device with a null entry point is the device author's bug, and the resulting
fault is the reference's behaviour.

## FILE-3: The device flag word

| Bit | Meaning |
| --- | --- |
| `0x01` | unestablished; set on both tty descriptors, clear on `cdrom` and `bu` |
| `0x02` | `isatty` reports true |
| `0x04` | block device — the block size at `+0x08` is meaningful |
| `0x10` | dispatch through `+0x24`/`+0x28`, not through `+0x18` |

`0x01` is not implemented as anything. It is defined so a device author can set it to
match the reference and so nothing else claims the bit.

## FILE-4: `resolveName(name, &device, &unit)`

```
skip leading spaces
unit = 0
copy up to ':' or NUL into a buffer
if a ':' was found:
    walk back over the trailing run of digit|hexdigit characters
    parse that run as HEXADECIMAL into unit
    truncate the buffer at the run's start
device = findDevice(buffer)
if (device == 0) return -1
return the pointer just past the ':'
```

### FILE-4a: The unit is hexadecimal

Classified with `kCtypeDigit | kCtypeHexDigit` and accumulated base 16, with `toupper`
applied per digit. `"bu1f:"` is unit `31`, not an error and not `1`.

### FILE-4b: The split point comes from the characters, not a fixed length

The digit run is taken from the **end** of the device name, and it has no lower bound. So
a device name must not end in a hex digit, and a name made **entirely** of them is
consumed whole — `"cd"` is the number `0xCD`, and `"cd0:"` resolves to an empty device
name and the unit `0xCD0`. A device called `"cd"` could not be opened by any filename.

`"cdrom"` and `"bu"` are safe because `'m'` and `'u'` are not hex digits, which is
presumably why the reference's own devices are named as they are.

### FILE-4e: The backwards walk is bounded

The reference's walk has no lower bound at all: given a name of nothing but hex digits it
reads off the front of its own stack buffer and stops at whatever non-hex byte it finds
there. Undefined behaviour, and the mirror image of `FILE-4d`'s overrun, so `HEAP-0` says
do not reproduce it.

Ours stops at the start of the name. The difference is visible only for a name that is
entirely hex digits, where the reference's unit value depends on stack contents and ours
is the whole name — and where **both** then fail to match any device, because the name
left over is empty.

### FILE-4c: A name without `':'` still resolves

The whole string is the device name, the unit is `0`, and the returned remainder points at
the terminating NUL. Only an unknown device name fails.

### FILE-4d: The buffer is fixed-size

The reference copies into a `0x24`-byte stack buffer with no bound. A device name longer
than that overruns its own frame. This is **undefined behaviour**, not an observable
result, so `HEAP-0` says do not reproduce it: ours truncates at the buffer size and
resolves whatever fits, which fails the lookup for any name long enough to matter.

## FILE-5: `open(name, mode)`

```
f = allocFileControlBlock()
if (f == null) { errno = EMFILE; return -1 }
rest = resolveName(name, &device, &unit)
if (rest == -1) { errno = ENODEV; f->flags = 0; return -1 }
f->flags = mode; f->unit = unit; f->device = device
f->device_flags = device->flags
if (device->open(f, rest) != 0) { errno = f->error; f->flags = 0; return -1 }
f->position = 0
f->descriptor = index of f
return f->descriptor
```

`mode` goes into `flags` verbatim, which is what makes `FD-2a`'s `open(name, 0)` quirk
possible. The position is zeroed **after** the device's `open`, so a device that seeks
during open has that discarded.

Both post-allocation failures clear `flags`, which is the whole of releasing a slot.

## FILE-6: `close(fd)`

```
f = fcb(fd); reject with EBADF
r = f->device->close(f)
f->flags = 0
if (r != 0) { errno = f->error; return -1 }
return fd
```

### FILE-6a: The descriptor is freed even when the device fails

The clear sits in the result test's branch delay slot, so it happens either way. A failed
close still loses the handle and there is nothing left to retry with. Observable, and
preserved.

## FILE-7: `lseek(fd, offset, whence)`

```
f = fcb(fd); reject with EBADF
whence 0: f->position  = offset
whence 1: f->position += offset
whence 2: nothing
otherwise: diagnostic; errno = EINVAL; f->error = EINVAL; return -1
return f->position
```

### FILE-7a: `whence == 2` is accepted and does nothing

It falls through the range test into the common return, so it reports the current position
rather than the end of the file and rather than an error. Only a fourth value is rejected.

Nothing consults the device and no bound is checked; `lseek` is arithmetic on the control
block alone.

## FILE-8: `read` and `write`

One shape, three differences:

```
f = fcb(fd); reject with EBADF
syncAllOpenFiles()                            # FILE-9
if (f->device_flags & 0x10):
    r = f->device->[read | write](f, buf, len)
else:
    f->buffer = buf
    f->length = len
    d = f->device
    if (d->flags & 0x04):
        if (f->position % d->blocksize != 0) return -1     # no errno
        f->length = f->length / d->blocksize
    r = d->transfer(f, [1 | 2])
    if (r > 0) f->position += r
if (r < 0) errno = f->error
return r
```

### FILE-8a: The direct path owns buffer, length and position

A device on the `0x10` path is passed all three as arguments and the kernel touches none
of them — including the position, which the device must advance itself.

### FILE-8b: `length` is rewritten in blocks

On the buffered path a block device sees a **block count** in `+0x0C`, not a byte count.
The division truncates, so a partial trailing block is dropped and a length below one
block becomes zero. The caller's byte count is not retained anywhere.

### FILE-8c: A zero block size traps

The reference's `divu` is guarded by the compiler's `break 0x7`, so a device that sets
`0x04` with a zero block size takes a breakpoint exception. That is a **trap**, not a
result — but it is also not undefined: the machine does something specific and
attributable. We reproduce the trap rather than dividing, because silently treating it as
one byte would hide the device author's error at the point where it is cheapest to find.

### FILE-8d: The misaligned rejection sets no `errno` of its own

It is the only failure path in either function that returns `-1` without writing the
global. Preserved.

**"Of its own" is load-bearing.** The path also prints (`FILE-12`), and printing is a
`write` to descriptor 1 — which sets `errno` itself if descriptor 1 is not open, and
which runs `FILE-9`'s broadcast on the way. So a caller can still observe `errno`
changing across a misaligned `read`. The requirement is about what this path writes, not
about what the whole call leaves behind, and the reference has exactly the same
interaction.

## FILE-9: `C0(16h)`, the broadcast

```
for each control block:
    if (flags & 0x1000) ioctl(index, 0x6602, 0)
```

`read` and `write` each call this **first**, before touching their own descriptor. So a
read on one descriptor sends command `0x6602` to the device of every *other* open
descriptor too.

What `0x6602` means is not established, and `ioctl` does not special-case it, so it
reaches `device->ioctl` unchanged.

### FILE-9a: This is the only user of `flags & 0x1000`

Every other function tests `flags == 0` (`FD-8`). So the open bit does mean something —
it is simply not what anything else checks. The two tests must not be unified.

## FILE-10: `ioctl(fd, cmd, arg)`

```
f = fcb(fd); reject with EBADF, returning -1
if (cmd == 0x6601): f->flags = arg ? (f->flags | 4) : (f->flags & ~4); return 1
r = f->device->ioctl(f, cmd, arg)
if (r >= 0) return 1
errno = f->error
return 0
```

### FILE-10a: Three return values that do not nest

`-1` for a bad descriptor, `1` for success, `0` for a device failure. A caller testing
`< 0` misses the device failure; a caller testing `== 0` misses the bad descriptor. Both
are reachable and both are preserved.

`0x6601` sets or clears bit `0x04` of the **control block's** flags — a different word
from the device flag `0x04` in `FILE-3`. Nothing established reads it.

## FILE-11: `isatty(fd)`

```
f = fcb(fd)
if (f == null) return 0
return (f->device->flags & 0x02) != 0
```

### FILE-11a: No flags test, deliberately

Unlike the other six. On an in-range descriptor that was never opened, `device` is `0` and
the reference loads from address `0x04` — inside the exception vector area, which on this
machine does not fault.

Reading address `0x04` is defined on the target and undefined in C++, so `HEAP-0` splits
the two halves: the **missing flags test** is an observable result and is reproduced; the
**null dereference** is undefined behaviour and is not. Ours returns `0` when `device` is
null, and skips the flags test exactly as the reference does. The difference is visible
only for a descriptor that was never opened, where the reference's answer is a bit out of
an instruction word — a value no caller can rely on.

## FILE-12: Diagnostics are deferred

`lseek`'s bad `whence`, `read`/`write`'s misaligned position and `findDevice`'s
device-not-found all print before returning. None does here, for the same reason as
`FD-5a`: `printf` does not exist. Return values and `errno` are unaffected.

## FILE-13: The dispatch is the only target-only part

Seven entry points reached from a bare address in a caller-supplied struct — `DLV-7`'s
problem, and the same answer. The calls go in their own translation unit and `tests/`
substitutes recording stubs. Everything else — the resolver, the block arithmetic, the
flag tests, the `errno` writes — is portable and host-tested.

`FILE-8c`'s trap is target-only too: the host cannot take a breakpoint exception, so the
stub reports the condition instead.

## FILE-14: What is deliberately absent

- Device entry points `+0x2C`-`+0x44` and `+0x4C`, and flag bit `0x01`.
- `B0(38h)` `exit`, per `FILE-1`.
- Any actual device. These seven functions dispatch; nothing yet answers.
- The meaning of `0x6601`'s control block bit and of `0x6602`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| FILE-1 | Seven `B0` slots plus `C0(16h)`; `B0(38h)` is out of scope. |
| FILE-2 | The device descriptor is a table of sixteen entry points after four data words. |
| FILE-2a | `device->open` takes the control block, the filename remainder **and** `mode`. |
| FILE-2b | Unused entry points are a shared stub; no dispatch checks for null. |
| FILE-3 | Device flags `0x02` tty, `0x04` block, `0x10` direct; `0x01` unestablished. |
| FILE-4 | `resolveName` splits `device` `unit` `:` `rest`. |
| FILE-4a | The unit is parsed in hexadecimal. |
| FILE-4b | The split point is the trailing hex-digit run; an all-hex name is consumed whole. |
| FILE-4e | That walk is bounded here; the reference's underruns its buffer. |
| FILE-4c | A name without `':'` resolves with unit `0`. |
| FILE-4d | The name buffer is bounded; the reference's overrun is UB and is not reproduced. |
| FILE-5 | `open` allocates, resolves, fills the block, dispatches, then zeroes the position. |
| FILE-6 | `close` dispatches, then frees. |
| FILE-6a | The descriptor is freed even when the device's close fails. |
| FILE-7 | `lseek` is arithmetic on the control block; the device is never consulted. |
| FILE-7a | `whence == 2` is accepted and does nothing. |
| FILE-8 | `read`/`write` sync, then take the direct or the buffered path. |
| FILE-8a | The direct path owns buffer, length and position. |
| FILE-8b | The buffered path rewrites `length` into blocks, truncating. |
| FILE-8c | A zero block size traps rather than dividing. |
| FILE-8d | The misaligned rejection sets no `errno` of its own; its diagnostic may. |
| FILE-9 | `read`/`write` first broadcast `ioctl(_, 0x6602, 0)` to every open descriptor. |
| FILE-9a | That broadcast is the only user of `flags & 0x1000`. |
| FILE-10 | `ioctl` handles `0x6601` itself and dispatches everything else. |
| FILE-10a | `-1`/`1`/`0` do not nest; all three are reachable. |
| FILE-11 | `isatty` reports the device's `0x02`. |
| FILE-11a | It skips the flags test but not the null check — `HEAP-0` splits the two. |
| FILE-12 | Diagnostics deferred until `printf` exists. |
| FILE-13 | Only the seven dispatches are target-only. |
| FILE-14 | The directory API, `exit` and any real device are out of scope. |
