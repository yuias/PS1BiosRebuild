# Specification: The File Control Block Table

Derived from `docs/analysis/23-file-descriptor-table.md` and
`docs/analysis/22-errno-and-file-table.md`. The table `open` allocates from and every
other file function validates against, plus the error state they all share.

This group is the table's own management and nothing else. `open`, `read`, `write`,
`close`, `lseek` and `ioctl` are **not** specified here: each of them dispatches into a
device-supplied entry point whose signature is not established, so specifying them would
mean guessing. What they do settle — the control block's layout and the exact shape of
descriptor validation — is specified here, because the rest of the group cannot be right
without it.

## FD-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `B0(54h)` | `_get_errno` | `int32_t ()` |
| `B0(55h)` | `_get_error` | `int32_t (int32_t fd)` |

`B0(32h)`-`B0(37h)` and `B0(39h)` stay on the unimplemented stub, as `B0(49h)` does
(`DEV-1`). They are the next group.

## FD-2: The table

Sixteen entries of `0x2C` bytes.

Both numbers are properties of the design, not of a particular build: all three reference
images use the same limit and the same stride, and only the base address moves between
them. So the count and the entry size are fixed here and the address is not.

The table starts zeroed — `C0(12h)` `bzero`s it, rather than relying on BSS.

### FD-2b: The base and size are published at `0x140`/`0x144`

This paragraph originally said the base was an ordinary kernel variable "unlike the event
and thread tables, whose bases are published in low memory". Wrong on the same premise
`DEV-2a` corrects: `C0(12h)` publishes the base at `0x00000140` and the size **in bytes**
(`0x2C0`) at `0x00000144`, in the same convention as `0x110`/`0x114` and `0x120`/`0x124`.

The address stays ours, because software reads the published pointer. The publication is
what was missing.

The kernel never reads it back — `fileControlBlock` and `allocFileControlBlock` both use
immediates — so this is a write at init and nothing else.

### FD-2a: Free means the flags word is zero

Not a separate in-use bit, and not the absence of `0x1000`. The whole word at `+0x00`
being `0` is the only definition of a free slot, and it is the definition both the
allocator and every validating caller use.

`open` assigns its `mode` argument into that word verbatim, so `open(name, 0)` yields a
block that is simultaneously "returned to the caller" and "free". Nothing guards against
it. The behaviour is preserved rather than fixed: it is an observable result, not
undefined behaviour, so `HEAP-0` applies.

## FD-3: The control block

`0x2C` bytes, eleven words:

| Offset | Field | Meaning |
| --- | --- | --- |
| `0x00` | `flags` | `0` = free; otherwise `open`'s `mode` argument |
| `0x04` | `unit` | the unit number `open`'s resolver parsed out of the filename |
| `0x08` | `buffer` | the caller's buffer, stored by `read`/`write` |
| `0x0C` | `length` | the caller's length, rewritten in device blocks |
| `0x10` | `position` | file position |
| `0x14` | `device_flags` | a **copy** of the owning device's flag word, taken at `open` |
| `0x18` | `error` | this file's error code, what `_get_error` returns |
| `0x1C` | `device` | the owning device descriptor |
| `0x20`, `0x24` | reserved | not accounted for |
| `0x28` | `descriptor` | the block's own descriptor number, written by `open` |

The layout is **observable**, for the same reason `DEV-3`'s is and in the opposite
direction: the kernel owns the table, but it hands a control block to a device-supplied
entry point as an argument, so a third-party driver reads these offsets. The struct must
be `0x2C` bytes and every named field must land where the table says.

`0x04` was recorded as reserved here, because nothing in this group or the next reads it.
`SIO-5a` is its first reader: it is which of a multi-unit device's units the descriptor
names, and the serial console indexes its two channels with it.

### FD-3a: `device_flags` is the device's word, not the file's

`open` copies device `+0x04` into control block `+0x14`, and `read`/`write` test bit
`0x10` of the copy rather than chasing the device pointer. The bit therefore describes
the device; the copy is a cache taken once.

Stated as a requirement because the natural reading — that it is more file flags — is
wrong, and `docs/analysis/22` made exactly that mistake.

## FD-4: `fileControlBlock(fd)`

```
if (fd < 0 || fd >= 16) return null
return &table[fd]
```

A bounds check and an index. Nothing else.

**It must not check the flags word.** An in-range descriptor that was never opened comes
back as a valid pointer to a zeroed block, and deciding whether that block is live is the
caller's job. Tightening this would change six callers at once and is exactly the kind of
"fix" `HEAP-0` exists to forbid.

Out of range is a **null pointer**, not `-1`. Every caller's rejection test begins by
comparing against null.

## FD-5: `allocFileControlBlock()`

```
for each slot, lowest index first:
    if (slot->flags == 0) return slot
return null
```

First fit. `FD-2a`'s definition of free, no other condition, and no initialisation — the
caller gets the slot exactly as the previous owner left it, and `open` is what overwrites
the fields it cares about. Same convention as `CloseEvent` (`EVT-6`) and `RemoveDevice`
(`DEV-5`): releasing clears one word, and a stale slot must never be treated as
meaningful.

### FD-5a: The full-table diagnostic is deferred

The reference prints a two-string message before returning `0`. Ours does not, because
`printf` does not exist yet (`DEV-1`, `STR-9`).

This is a **deviation**, recorded rather than silently dropped: the message is
observable, so `HEAP-0` would normally require it. It is deferred, not rejected — when
the diagnostic path exists, this requirement is where the message goes. The return value
is unaffected either way, which is why deferring it is safe.

## FD-6: `errno`

A single word, and an ordinary kernel variable for the same reason the table base is
(`FD-2`). Four values are written:

| Value | Written when | Conventional name |
| --- | --- | --- |
| `9` | a descriptor is rejected | `EBADF` |
| `0x13` | `open`'s name resolver fails | `ENODEV` |
| `0x16` | `lseek` gets an unrecognised `whence` | `EINVAL` |
| `0x18` | `open` finds the table full | `EMFILE` |

All four are defined here even though only `EBADF` is written by this group's two
functions; the numbers are established and the next group needs them.

The names are an **inference** — the values match conventional `errno` numbering, but
nothing in the image names them. The numbers are what is normative.

### FD-6a: `errno` is never cleared

No path resets it on success. It holds the last error from any descriptor, indefinitely.
A caller cannot use it to test whether the most recent call failed; it must test the
return value and read `errno` only afterwards.

## FD-7: `_get_errno`

Returns the word. No validation, no clearing, no side effect.

## FD-8: `_get_error(fd)`

```
f = fileControlBlock(fd)
if (f == null || f->flags == 0) { errno = EBADF; return -1 }
return f->error
```

Two rejections and one test. Note it is `flags == 0` and not `flags & 0x1000`: a block
whose `mode` never contained the open bit still passes.

### FD-8a: A failed `_get_error` destroys `errno`

The rejection path writes `EBADF` into the global. So asking for the error of a bad
descriptor overwrites the very state a caller may have been about to read with
`_get_errno`, and the two functions cannot be used in the obvious order.

Preserved deliberately. It is an observable result.

## FD-9: Portable apart from the publication

No hardware register, no indirect call through a target address. The table is an array,
the helpers are a bounds check and a search, and `errno` is a variable — all of it builds
and runs under `tests/`.

The one exception is `FD-2b`'s publication, which stores to absolute low-memory
addresses. It goes in its own translation unit for the usual reason
(`CHAIN-7`/`EVT-8`/`DLV-7`), and because the device table needs the identical treatment
(`DEV-2a`) the two share one.

> This requirement originally claimed the group had **no** target-only part at all. That
> was true of everything `docs/analysis/23` had read, and false of the group, because the
> routine that publishes the table had not been read yet. See
> `docs/analysis/24-table-publication.md`.

More changes with the next group: `read` and `write` call an entry point out of a device
descriptor, which is `DLV-7`'s problem again.

### FD-9a: The self-test step is about the wiring, not the logic

Step 8 of the boot self-test (`SELF-1`, `SELF-7`) calls `B0(54h)` and `B0(55h)` through
the syscall vector. Since `FD-9` puts all the behaviour under `tests/`, the step exists
for what `tests/` cannot see: that the two slots hold these functions, that the
dispatcher reaches them, and that a return value survives the round trip.

It checks both the rejection and the success path, so an implementation that returned
`-1` unconditionally would not pass it.

## FD-10: What is deliberately absent

- The six other `fd`-taking slots, per `FD-1`.
- Any interpretation of `mode`'s bits beyond "zero means free".
- Control block words `0x20` and `0x24`. `0x04` is the unit (`SIO-5a`).
- The full-table diagnostic, per `FD-5a`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| FD-1 | `B0(54h)` and `B0(55h)`; the other file slots stay unimplemented. |
| FD-2 | 16 entries of `0x2C` bytes; base is an ordinary kernel variable. |
| FD-2a | Free means the flags word is `0` — nothing narrower. |
| FD-2b | The base and byte size are published at `0x140`/`0x144`, write-only. |
| FD-3 | `0x2C`-byte control block; the named offsets are an interface. |
| FD-3a | `+0x14` is a copy of the *device's* flag word, not more file flags. |
| FD-4 | `fileControlBlock` bounds-checks only, and returns null out of range. |
| FD-5 | `allocFileControlBlock` is first fit on `FD-2a`, with no initialisation. |
| FD-5a | The full-table diagnostic is deferred until `printf` exists. |
| FD-6 | One `errno` word; four established values, conventional names inferred. |
| FD-6a | `errno` is never cleared, so it is only meaningful after a failed return. |
| FD-7 | `_get_errno` returns the word and does nothing else. |
| FD-8 | `_get_error` validates with `flags == 0`, not `flags & 0x1000`. |
| FD-8a | A failed `_get_error` overwrites `errno` with `EBADF`. |
| FD-9 | Portable apart from `FD-2b`'s publication, which needs a shim. |
| FD-9a | The self-test step proves the vector wiring, not the behaviour. |
| FD-10 | The six other file slots and three unknown words are out of scope. |
