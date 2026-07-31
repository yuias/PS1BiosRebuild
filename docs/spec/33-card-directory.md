# Specification: The Memory Card's Directory

Derived from `docs/analysis/38-card-directory.md` and
`docs/analysis/39-card-directory-io.md`. Group 3a of the memory card: the on-card
directory, the transfers that load and store it, `open`, `close`, `deinit`, and the
`"bu"` device that carries them.

The transport (`docs/spec/29`-`32`) is finished. This is its first client, and the first
thing in the project to describe a **format on media**.

## DIR-1: The directory cache

Two channels, fifteen entries each, `0x20` bytes per entry.

| Offset | Field | Width |
| --- | --- | --- |
| `+0x00` | state | word |
| `+0x04` | size in bytes | word |
| `+0x08` | next entry's index; `0xFFFF` ends the chain | halfword |
| `+0x0A` | name | `0x14` bytes |

| State | Meaning |
| --- | --- |
| `0xA0` | free |
| `0xA1` | free, but was the first block of a deleted file |
| `0x51` | the first block of a file |
| `0x52` | a middle block |
| `0x53` | the last block of a file of two or more blocks |

The reference puts this at `0xA000BA88`, and the broken-sector cache of `DIR-2` at
`0xA000B9E8`. Neither is an ABI address — nothing outside the driver names them, and no
low-memory word advertises them — so both are ordinary statics here (`FD-2b` is the
counter-example, and the difference is that the file control block table *is* published).

### DIR-1a: A one-block file's entry is `0x51`, not `0x53`

`0x53` is written over the **last** entry only when two or more blocks were claimed. A
single-block file keeps `0x51` with `next = 0xFFFF`. `DIR-6`'s reachability pass depends
on this: it seeds only from `0x51` and `0xA1`, and would collect every one-block file if
`0x53` were used.

### DIR-1b: A block is `0x2000` bytes

Fifteen of them is `120` KiB — a card less its first block, which is the directory's own.
The count is `open`'s loop bound and the size is its `1 << 13`.

## DIR-2: The frame map

The card's unit of transfer is a **`0x80`-byte frame**, which is also the `"bu"` device's
block size (`DIR-12`).

| Frame | Contents |
| --- | --- |
| `0` | header; bytes `0` and `1` are `'M'` and `'C'` |
| `1`-`15` | the fifteen directory entries, one entry per frame |
| `16`-`35` | twenty words, cached as the broken-sector list |
| `63` | the write test (`DIR-6a`) |

Only the first four bytes of each frame in `16`-`35` are kept, and nothing in this group
reads the cache back. Both facts are reproduced. Group 3b explains them: slot `i` names a
frame that has been retired, its replacement is frame `36 + i`, and every transfer `read`
and `write` make is remapped through the cache (`docs/analysis/40` §3). Which is also why
`DIR-5b`'s invalidation fills it with `-1` rather than zero -- `-1` matches no frame.

## DIR-3: Every frame is checksummed

The XOR of bytes `0`-`126`, held in byte `127`. Every frame read is verified and a frame
that fails abandons the whole operation; every frame written is stamped before it is sent.
Two functions, one comparing and one storing.

The write test of `DIR-6a` is the single exception — it sends a frame back unstamped.

## DIR-4: The transport is made synchronous by five flags

`XFER-7` reports an outcome by calling one of five A0 slots and then delivering an event.
This group is the code that installs those five slots. Each sets a flag and tail-calls a
handler:

| Slot | Flag | Outcome |
| --- | --- | --- |
| `A0(A7h)` | `0` | done |
| `A0(A8h)` | `1` | failed |
| `A0(A9h)` | `2` | timed out |
| `A0(AAh)` | `3` | a card not talked to before |
| `A0(AEh)` | `4` | the fifth, `PROTO-9`'s `0x0200` |

The flag-to-outcome mapping above is the slot order in the A0 table read against
`XFER-7`'s spec column; only flag `0` (success) and flag `3` (`DIR-5a` reloads on it) are
load-bearing, and both are confirmed by their use.

### DIR-4a: `PROTO-8` and `XFER-7b` are superseded

Both requirements state that the five slots are user-installable and that nothing reads
them, and leave all five on the unimplemented stub. That was drawn from the driver alone.
The reference's own file system installs them, and nothing in group 3 can complete a
transfer while they are stubs. They are implemented here.

This is the third instance of the failure `DEV-2a` and `ABORT-3` record: concluding
"nothing reads it" from the half of the system that writes it.

### DIR-4b: Two waits

```
waitWhichFlag():                       waitOk():
    forever:                               forever:
        for i in 0..4:                         if (flag[0]) { reset(); return 1 }
            if (flag[i]):                      for i in 1..4:
                reset(); return i                  if (flag[i]) { reset(); return 0 }
```

`waitWhichFlag` exists only for `DIR-5a`. Everything else uses `waitOk`.

### DIR-4c: Neither wait has a timeout

Both spin forever. The only timeout in the subsystem is `SCHED-4b`'s one frame, and it
reports through flag `2`, so a wait terminates because the watchdog fired — not because
the wait gave up. A wait entered with no card started, or with `StopCard` in force, does
not return.

### DIR-4d: Observing a result resets the driver

Both waits call the state reset before returning, so the flags are consumed and the five
words of driver state are cleared by the act of reading the outcome. The reset also
undelivers four events on class **`0xF4000001`** — specs `0x0004`, `0x8000`, `0x2000` and
`0x0100`. Nothing read anywhere delivers on that class; `XFER-7` delivers on
`0xF0000011`. Reproduced as written, and recorded as an open question rather than
"corrected" to the class the driver uses.

### DIR-4e: A slot's second half releases the channel

Setting the flag is not all a slot does. Each one then reads the serviced port
(`B0(58h)`), looks up that channel's **operation code**, and — when one is running —
clears it and delivers on `kPsxCardBuEventClass`. That is what `DIR-4d`'s four
undeliveries answer, and it is the only thing that lets `open` be called twice: `DIR-8c`'s
handshake sets the code and nothing else clears it.

### DIR-4f: The operation dispatch is deferred

The reference's Done slot dispatches through a table of **eight** operation codes, and its
fifth slot dispatches too. Code `1` is the info request of `DIR-8c` and its case is
exactly `DIR-4e`'s release; the other seven belong to an asynchronous A0-level card API —
`A0(ACh)`, `A0(AFh)` and the rest — which is a group of its own and is not analysed. Only
code `1` is implemented, and the others take the same release, which is what a reader of
this group can justify.

## DIR-5: The read `open` performs

```
readDirectory(unit):
    if (_card_read(unit, 0, frame) != 1) goto invalidate
    ev = waitWhichFlag()
    if (ev != 0):
        if (ev == 3) return loadDirectory(unit)
        return 0
    if (frame[0] == 'M' && frame[1] == 'C') return 1
    if (autoFormat) return format(unit)
invalidate:
    clear the fifteen entries and the twenty words
    return 0
```

A good header returns success **without reading the directory**, so the cache is reused.

### DIR-5a: Flag `3` is the only thing that reloads

`DIR-6` runs when, and only when, the transport reports a card it has not talked to
before. There is no other invalidation: a card swapped while the driver is stopped, or
between two `open` calls that both see a good header, is read through the previous card's
directory.

### DIR-5b: The invalidation leaves state `0`, not `0xA0`

It zeroes each entry rather than freeing it, and `0 & 0xF0` is not `0xA0`. So `open`'s
free-entry scan counts none of them and a create on a card whose load failed reports
`0x1C`, "not enough free blocks", rather than anything about the card. Every success path
is careful to write `0xA0`; this one is not. Reproduced — the result is observable
(`HEAP-0`).

### DIR-5c: Auto-format is off

One word, swapped by `A0(ADh)`, which stores its argument and returns the previous value.
Zeroed at init. While it is zero an unformatted card is a failure, not a format.

## DIR-6: The directory load

Six passes, thirty-six transfers, each one a blocking round trip through `DIR-4b`.

1. Read frame `0`; require `'MC'`, or format if `DIR-5c` allows, or fail.
2. `DIR-6a`'s write test.
3. Empty the fifteen cache entries to state `0xA0`, size `0`.
4. Read frames `1`-`15`; verify each checksum; copy `0x20` bytes into the entry.
5. `DIR-7`'s repair, then `DIR-6b`'s reachability sweep.
6. Read frames `16`-`35`; verify each checksum; keep four bytes of each.

Any refused request, any failed wait and any bad checksum abandons the load and runs
`DIR-5b`'s invalidation.

### DIR-6a: It writes to the card before being asked to

Frame `0x3F` is sent the header's own `0x80` bytes back, unstamped, with the request's
result and the completion both ignored. Opening a file writes to the card. Reproduced.

### DIR-6b: Unreachable entries are freed

Count a reference for every entry named by a chain seeded at a `0x51` or `0xA1` head and
walked `ceil(size / 0x2000) - 1` times or until `0xFFFF`, then free every entry with no
references — size `0`, state `0xA0`, next `0xFFFF`. The name is left alone.

So a `0x52` or `0x53` block that no head reaches is reclaimed on the next load, and this
is the only garbage collection anywhere in the subsystem.

### DIR-6c: The load is slow, and that is not a defect to fix

Thirty-six transfers, one channel serviced per frame (`SCHED-3`), each with a spin. On
hardware that is on the order of half a second. Reproduced; `PROTO-7b`'s escape hatch is
about a different cost and does not apply.

## DIR-7: The chain repair is cache-only

For each entry: a `0x51` head whose chain passes through a free block, or a `0xA1` head
whose chain passes through a live one, is destroyed — the head's name is truncated and
every entry on the chain is freed. Anything else is left alone.

**Nothing writes the repaired directory back.** The repair survives until the next load
and the card keeps the inconsistency. Reproduced.

The reference stores the repair's result into a local array and zeroes that array before
reading it. The store is dead and is not reproduced; the call is made for its side effect,
which is what `HEAP-0` distinguishes.

## DIR-8: The directory write

```
writeDirectory(unit, marks):
    if (setjmp(jb) != 0) return 1
    writePass(unit, jb, marks, 0x52)
    writePass(unit, jb, marks, 0x51)
    return 0

writePass(unit, jb, marks, want):
    for i in 0..14:
        if (marks[i] != want) continue
        copy entry i into the frame, stamp its checksum
        if (_card_write(unit, i + 1, frame) == 1 && waitOk()) continue
        longjmp(jb, 1)
    if (cardInfo(unit) == 1 && waitOk()) return
    longjmp(jb, 1)
```

`marks` is fifteen words the caller fills: `0x51` on the head, `0x52` on each continuation
block, `0` on everything untouched. Untouched entries are written by neither pass, so
creating a file costs one frame per allocated block.

The reference expresses the two passes as one loop with a caller-supplied predicate and
two three-instruction filter functions. A predicate whose only two values are constants is
an indirection worth flattening; the observable behaviour is the same.

### DIR-8a: The continuation blocks go first

An interruption between the passes leaves the head saying whatever it said before, so a
half-written file does not exist rather than existing with a chain that goes nowhere. This
is the only ordering decision in the subsystem that looks deliberate, and reversing it
would be a silent corruption bug.

### DIR-8b: A failed frame write does not return, in the reference

It `longjmp`s to a buffer `writeDirectory` armed, exactly as `ioabort` does (`ABORT-3`),
and `writePass` has no failure return at all.

Implemented as an ordinary failure return instead. Nothing sits on the stack between the
`setjmp` and any of the three failure sites, and `JMP-2` means the jump restores no COP0
state either, so the two unwinds are indistinguishable — and the return keeps the whole
file host-buildable, which `DIR-13` is otherwise true of.

### DIR-8c: Each pass ends with an info handshake

`A0(ABh)`: set the channel busy, issue `_card_info`, and on a refused request clear busy
again and report failure. A card that has gone away between the last frame and the
handshake still fails the write. Two passes means two handshakes, even when the second
writes nothing.

## DIR-9: `open(fcb, name, mode)`

Three arguments, not `FILE-2a`'s two. The device is the first thing to read `mode`.

```
fcb->error = 0x10
if (channel busy) return 1
resetState()
if ((mode & 0x8000) == 0 && readDirectory(fcb->unit) == 0) return 1
if (mode & 0x0200) -> create
else               -> open an existing file
```

`mode & 0x8000` trusts the cache it already has; `mode & 0x0200` creates.

### DIR-9a: `mode`'s high half is a block count

`size = (mode >> 16) << 13`. So `mode` is not only bits — it carries a field, and it is
the only place a created file's size comes from. `open("bu00:name", 0x00020200)` asks for
two blocks.

The reference then divides that back down and rounds up. The low thirteen bits are zero by
construction, so the rounding can never act; it is not reproduced.

### DIR-9b: Creating

Count the free entries; if `free << 13 < size`, set error `0x1C` and fail. Otherwise claim
the first `size / 0x2000` free entries, chaining each to the previous through `+0x08`;
write the size and the name into the head; apply `DIR-1a` to the last; and call `DIR-8`
with the marks it filled in.

Creating fails with error `0x11` if the lookup of `DIR-10` already finds a live file of
that name.

### DIR-9c: The rollback is repaired, not reproduced

On a failed directory write the reference walks the chain freeing every entry — and the
walk stores `0xFFFF` into the link it is about to follow and then reads it back, so it
never terminates and writes two megabytes past the table from the second iteration on.

`HEAP-0` decides this: the effect is a hang plus out-of-range stores, which is undefined
behaviour rather than an observable result. Implemented as the reference plainly intended
— read the link, then free the entry, until the chain ends — and error `0x10` is set as it
is there.

### DIR-9d: Opening an existing file

```
setFindMode(0)
i = findEntry(fcb->unit, 0, name)
if (i < 0) { fcb->error = 2; return 1 }
fcb->entry = i          # control block +0x24
fcb->position = 0       # +0x10
fcb->error = 0
fcb->size = dir[i].size # +0x20
```

**Control block `+0x24` is the directory entry's index.** `FD-10` listed `+0x20` and
`+0x24` as unaccounted for; both are now accounted for, and `+0x24` is what group 3b's
`read` and `write` will resolve a file offset through.

The find mode is forced to `0` first, so `open` can never reach a deleted file however
`C0(1Ah)` was left.

### DIR-9e: Four error values, one of which is conventional

| Value | Set when |
| --- | --- |
| `0x02` | opening a file that is not there |
| `0x10` | on entry, and after a failed directory write |
| `0x11` | creating a file whose name a live entry already has |
| `0x1C` | not enough free blocks |

`0x02` is `ENOENT` and `0x1C` is `ENOSPC` under `FD-6`. `0x10` and `0x11` match nothing,
and are left unnamed.

Because `0x10` is set on entry and every failure overwrites it, the value a caller reads
names the **last** thing that went wrong, not the first.

## DIR-10: The lookup

```
findEntry(unit, start, pattern):
    if (start >= 15) return -1
    for i in start..14:
        want = getFindMode() ? 0xA1 : 0x51
        if (entry[i].state != want) continue
        if (entry[i].name is empty) continue
        if (!match(entry[i].name, pattern)) continue
        lastFound = i
        return i
    return -1
```

- The state test is an exact compare, not `& 0xF0`, so only heads are ever found.
- `C0(1Ah)` and `C0(1Dh)` swap the whole lookup between live files and deleted ones. That
  is the undelete path, and it is why `DIR-7` validates deleted chains at all.
- The mode is re-read **inside** the loop, through the syscall vector, so a callback that
  changed it mid-scan would change what the rest of the scan matches. Reproduced.
- `lastFound` is written on success and read by nothing so far.

### DIR-10a: `'?'` is a wildcard

The comparator matches `'?'` in the **pattern** against any one character; a `'?'` stored
in a name is ordinary. `open` passes the caller's filename through as the pattern, so
`open("bu00:?????")` opens whichever file matches first — filenames on this device are
patterns, and that is not optional behaviour a caller can turn off.

## DIR-11: `close` and `deinit`

```
close(fcb):  if (channel busy) return 1; resetState(); return 0
deinit():    resetState()
```

`close` can fail, and `FILE-6a` frees the descriptor anyway — so a close during a transfer
loses the handle and leaves the transfer running.

Neither writes anything back. A file's directory entry is written when it is created, so
nothing is lost by not closing and nothing is flushed by closing.

## DIR-12: The `"bu"` device

`A0(97h)` registers it, the same shape `A0(99h)` and `A0(98h)` already have.

| Field | Value |
| --- | --- |
| name | `"bu"` |
| flags | `0x14` |
| block size | `0x80` |
| description | `"MEMORY CARD"` |

- **The first non-zero block size in the project.** `FILE-8`'s block arithmetic, written
  in `docs/spec/22` and never yet exercised against anything, runs against this in group
  3b.
- **Flags `0x14`** sets neither `0x01` nor `0x02`, so `isatty` denies it — consistent with
  the two tty descriptors and with `cdrom`. `0x04` and `0x10` are new and unread; the
  project's existing question about bit `0x01` is unchanged.
- **The device's `init` entry point is the do-nothing stub.** The directory is loaded
  lazily by `open`, not at registration. `deinit` is `DIR-11`'s.

### DIR-12a: Publishing it now exposes stubs

`read`, `write` and the seven directory-API entry points belong to groups 3b and 4 and
stay on the unimplemented stub. Registering the device anyway is deliberate: it is what
makes `open("bu00:name")` resolve, and `C0(1Bh)`'s console is the precedent — a device
registered with sixteen entry points that all returned `0`.

## DIR-13: Almost none of this is target-only

The directory layer touches no hardware. It reaches the card through `_card_read`,
`_card_write` and `_card_info`, and the kernel-RAM addresses it uses are internal
(`DIR-1`), so they are statics rather than fixed locations.

What is left is the **region crossings**, and there are four kinds. `A0(97h)` and the five
slots are A-functions, so the layer is ROM-resident and the transport it drives is not:

| Crossing | Direction | Route |
| --- | --- | --- |
| `_card_read`, `_card_write`, `_card_info`, `_new_card`, `B0(58h)`, `DeliverEvent`, `UnDeliverEvent` | ROM to kernel | the `B0` vector |
| `C0(1Ah)`, `C0(1Dh)` — the find mode | ROM to kernel | the `C0` vector |
| the five outcome slots | kernel to ROM | the `A0` vector |
| `A0(97h)` from the self-test | kernel to ROM | the `A0` vector |

`SYS-11b` forbids a direct call in either direction and `SYS-11c` would catch one. The
find mode's two accessors therefore live with the transport, in the kernel, and the
lookup reads them back through the vector on every iteration (`DIR-10`).

Everything else — the six passes, the chain walks, the checksums, the wildcard match, the
whole of `open` — is portable, and `tests/` substitutes a fake card for the eleven calls
above.

## DIR-14: What the self-test cannot do

`PROTO-11` drives a transfer end to end on a CPU and it **fails at its first status
byte**, because the emulator has no controller port (`docs/emulator-harness.md` §5a).
Every path in this group past the first `_card_read` therefore ends in `DIR-4b` returning
a failure flag.

So the self-test's step 15 proves the reachable half: `A0(97h)` registers a device whose
name a filename resolves against, `FILE-8`'s dispatch reaches `open` through the
descriptor with `mode` in `$a2`, the header read is queued, and `SCHED-4b`'s watchdog is
what ends `DIR-4c`'s untimed wait rather than the machine hanging. `open` then reports
failure, which is the correct answer for a machine with no card.

Loading a directory, creating a file and writing one back are verified against `tests/`'s
fake card alone, and that gap belongs in project-state §4 next to `SIO-13a` and
`PROTO-10`.

`DIR-4c` makes this sharper than it looks: a wait entered without a started card never
returns. The self-test step must start the card, and must stop it again (`PROTO-11a`).

## Requirements summary

| ID | Requirement |
| --- | --- |
| DIR-1 | The directory cache: two channels, fifteen `0x20`-byte entries, five states. |
| DIR-1a | A one-block file's entry is `0x51`; `0x53` needs two or more blocks. |
| DIR-1b | A block is `0x2000` bytes; fifteen per card. |
| DIR-2 | The frame map: header, directory, broken-sector list, write test. |
| DIR-3 | Every frame carries an XOR checksum in byte `127`. |
| DIR-4 | Five A0 slots turn the transport's outcome into a flag. |
| DIR-4a | `PROTO-8` and `XFER-7b` are superseded; the five stubs are replaced. |
| DIR-4b | Two waits, one returning which flag and one whether it was flag `0`. |
| DIR-4c | Neither wait has a timeout. |
| DIR-4d | Observing a result resets driver state and undelivers four events. |
| DIR-4e | A slot's second half clears the channel's operation code and reports. |
| DIR-4f | The other seven operation codes belong to a group that is not analysed. |
| DIR-5 | `readDirectory` checks the header and reuses the cache. |
| DIR-5a | Only flag `3` reloads the directory. |
| DIR-5b | The invalidation leaves state `0`, so a create then reports `0x1C`. |
| DIR-5c | Auto-format is off, and `A0(ADh)` swaps it. |
| DIR-6 | The six-pass, thirty-six-transfer directory load. |
| DIR-6a | The load writes the write-test frame before being asked to. |
| DIR-6b | Unreachable entries are freed. |
| DIR-6c | The load's cost is reproduced, not optimised. |
| DIR-7 | The chain repair is cache-only and is never written back. |
| DIR-8 | The two-pass directory write. |
| DIR-8a | Continuation blocks are committed before the head. |
| DIR-8b | A failed frame write `longjmp`s; an equivalent return is implemented. |
| DIR-8c | Each pass ends with an `A0(ABh)` info handshake. |
| DIR-9 | `open` takes three arguments and reads `mode`. |
| DIR-9a | `mode`'s high half is a block count. |
| DIR-9b | The create path. |
| DIR-9c | The rollback is repaired under `HEAP-0`, not reproduced. |
| DIR-9d | The open-existing path; control block `+0x24` is the entry index. |
| DIR-9e | Four error values; the last failure wins. |
| DIR-10 | The lookup finds heads only, in the current find mode. |
| DIR-10a | `'?'` in a filename is a wildcard. |
| DIR-11 | `close` can fail; neither it nor `deinit` flushes. |
| DIR-12 | The `"bu"` device: block size `0x80`, flags `0x14`, stub `init`. |
| DIR-12a | It is registered now, with groups 3b and 4 still stubs. |
| DIR-13 | Eleven region crossings are target-only; the rest is portable. |
| DIR-14 | The self-test proves the reachable half and nothing past it. |
