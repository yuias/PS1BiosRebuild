# Specification: The Console Device and the File System's Init

Derived from `docs/analysis/26-console-and-init.md`. The first device, and the boot-time
sequence that installs it and opens `stdin` and `stdout`.

`docs/spec/22-file-functions.md` left seven functions dispatching into nothing. This is
what makes `open("tty00:")` succeed, and it is the point at which the file abstraction
stops being plumbing.

## CON-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(99h)` | `AddDummyTtyDevice` | `void ()` |
| `C0(12h)` | the file system's init | `void (int32_t console)` |
| `C0(1Bh)` | install the console | `void (int32_t console)` |

`A0(98h)`, the serial console, was **not** here when this was written, and now is:
`docs/spec/27-serial-console.md` supersedes that deferral and `SIO-12` gives `C0(1Bh)`'s
selector `1` its second case. (It drives an SCN2681 DUART at `0x1F802020`, not the SIO
port -- the guess this paragraph used to record was wrong.)

`A0(96h)` and `A0(97h)`, the CD-ROM and memory card installers, are not here either, for
the same reason and more of it.

## CON-2: The dummy console's descriptor

| Offset | Value |
| --- | --- |
| `name` | `"tty"` |
| `flags` | `0x01` |
| `block_size` | `1` |
| `description` | `"CONSOLE"` |
| every entry point | one shared do-nothing routine |

The routine is `return 0`: no arguments read, nothing done. So every operation "succeeds"
and none of them has an effect.

### CON-2a: It is a `tty` that `isatty` denies

Its flag word is `0x01` and `isatty` tests `0x02` (`FILE-3`), so `isatty(stdout)` on a
machine with the dummy console installed returns **0**. The serial console's flags are
`0x03` and it returns 1.

Two devices under the same name disagreeing about this is the reference's behaviour, not
an oversight to correct: `0x01` is set on both, and only the real one adds `0x02`.

### CON-2b: A write to it reports zero bytes

`FILE-8`'s buffered path adds a positive result to the position, so writing to the dummy
console advances nothing and reports nothing written. A caller that loops until its whole
buffer is written never terminates.

Preserved. It is an observable result of a device that deliberately does nothing.

### CON-2c: Every entry point is populated

`FILE-2b` requires it and this is the reference's own example: sixteen copies of one
routine rather than fifteen nulls and an `open`.

## CON-3: `AddDummyTtyDevice` reaches `AddDevice` through the vector

`A0(99h)` is ROM-resident (`SYS-10`) and `AddDevice` is `B0(47h)` in the relocated
kernel, so a direct `jal` cannot encode it (`SYS-11`). The reference uses a
`jr`-to-`0xB0` thunk with `$t1 = 0x47`; ours goes through the B0 vector the same way
`psxDeviceFlushCache` goes through the A0 one (`SYS-11b`).

Third independent confirmation of `SYS-11` in the reference, after `DEV-8`.

## CON-4: `C0(1Bh)`

```
clear the column and the flow-control switch       # CHR-2, RING-7
RemoveDevice("tty")
switch (console):
    0:  AddDummyTtyDevice()
    1:  the serial console
    default: return
openStandardDescriptors()
```

The `RemoveDevice` before the install is what makes this idempotent — both consoles
register under `"tty"`, so installing one implies deinitialising the other. It also means
the two are mutually exclusive by construction rather than by a check.

The two variables are cleared **before** the removal, which is not merely tidier:
`RemoveDevice` calls the outgoing device's `deinit`, and a `deinit` that printed would
leave the column it advanced behind. Clearing afterwards would erase that.

### CON-4a: An unknown selector leaves no console at all

Superseded in part by `SIO-12`: `1` is no longer unknown. Every value above `1` still is.

It returns before the opener, so there is no `"tty"` device, no `stdin` and no `stdout`,
and nothing reports it. Preserved.

Selector `1` used to behave this way here as well, because `A0(98h)` was out of scope.
That was the one case where our behaviour differed from the reference's, and `SIO-12`
closes it.

## CON-5: `stdin` and `stdout`

```
close(0)
close(1)
if (open("tty00:", 1) != 0) return
open("tty00:", 2)
```

### CON-5a: The descriptor numbers are inherited, not chosen

Nothing asks for `0` and `1`. The two `close`s free the lowest two slots and `FD-5`'s
first fit hands them straight back. The `!= 0` check after the first `open` is the only
guard: if `stdin` does not land on descriptor `0`, `stdout` is never opened.

This must not be "simplified" into assigning the numbers directly. The numbering is a
consequence, and the consequence is what the rest of the system reads.

**The guard cannot fire on descriptor drift.** `FILE-6a` makes `close` free the slot
whatever the device says, and a `close` of an already-free descriptor leaves it free, so
after the two closes slots `0` and `1` are free unconditionally and first fit always
returns `0`. What the guard actually catches is the **device's `open` failing** — then
`psxOpen` returns `-1`, and `stdout` is never attempted.

So with the dummy console the guard is unreachable, because its `open` always returns 0.
With a real console it is not. Worth recording because the obvious reading of the check —
that it guards the numbering — is wrong.

### CON-5b: `"tty00:"`, and the modes

`"tty00:"` resolves to device `"tty"`, unit `0` by `FILE-4a`'s hexadecimal rule, and an
empty remainder. A worked example of `FILE-4b`: the name ends in `y`, so only the `00` is
consumed.

The modes are `1` for `stdin` and `2` for `stdout`. This is the first evidence of what
`open`'s `mode` bits mean and it is **not** enough to establish them — nothing in the file
group tests either bit. The values are reproduced; no meaning is assigned.

## CON-6: `C0(12h)`

```
*(kept for B0(38h)) = console
publish the four table words        # FD-2b, DEV-2a
bzero(the file control block table)
C0(1Bh)(console)
add the CD-ROM device               # omitted, CON-1
add the memory card device          # omitted, CON-1
```

The publication and the clear move here from where `FD-2b` put them, so `kernelInit`
calls this one function instead of the publisher directly. The order is the reference's:
publish, clear, then install.

### CON-6a: The table is cleared, not assumed clear

The reference `bzero`s it rather than relying on BSS. Kept, because `C0(12h)` is callable
more than once and the second call must find an empty table.

**Not for the numbering.** `C0(1Bh)` closes descriptors `0` and `1` itself, so those two
would come back the same either way. What the clear does is dispose of *everything else*:
any file a caller had open before the call, and — the case that matters — `stdin` and
`stdout` when the selector is one `CON-4a` rejects. Without it, `C0(12h)` with an
unrecognised console removes the `"tty"` device and leaves two descriptors pointing at
the slot it used to occupy.

So `CON-4a`'s "no standard descriptors" is true *because* of this clear, not alongside
it. The two requirements are one mechanism.

### CON-6b: The stored argument

`B0(38h)` reads it, and `B0(38h)` is out of scope (`FILE-1`). Stored anyway: it is one
word, and leaving it out would make the eventual `B0(38h)` read something never written.

## CON-7: Init calls it

`kernelInit` calls `C0(12h)(0)` — the dummy console. After it, `open("tty00:", …)`
succeeds, `stdin` is descriptor `0` and `stdout` is descriptor `1`.

This is the first time the boot leaves the machine with an open file.

### CON-7a: The self-test's descriptor numbers move

Self-test step 10 opened the first two descriptors and asserted `0` and `1`. With
`stdin` and `stdout` taking those, it now gets `2` and `3`. The assertions are updated
rather than relaxed — a wrong number is exactly what they exist to catch, and `CON-5a`
makes the numbering meaningful rather than incidental.

## CON-8: Diagnostics stay deferred

`docs/analysis/26` recovers the text of all six messages `FD-5a` and `FILE-12` deferred.
They still are not printed, because `printf` still does not exist.

One correction to record: `FD-5a` called its message a print. It is `ioabort`, which
formats two strings and then calls `A0(B2h)`.

**And a correction to the correction (`ABORT-3`).** This said "the return value is
unaffected — `ioabort` returns and the allocator's `0` reaches its caller". It does not
return: `A0(B2h)` is a `longjmp`. The `jr $ra` at the end of `ioabort` is dead code, and
believing it was the same class of mistake `DEV-2a` is the convention for.

## CON-9: Target-only in one place

The descriptor's entry points are addresses of real routines, so building it needs the
same address round trip `FILE-13` already has, and `AddDummyTtyDevice` needs `CON-3`'s
vector call. Both go in the existing shims.

The do-nothing routine itself is portable: `tests/` can take its address like any other.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CON-1 | `A0(99h)`, `C0(12h)`, `C0(1Bh)`; the serial, CD-ROM and card installers are out of scope. |
| CON-2 | The dummy console: name `"tty"`, flags `0x01`, block size `1`, sixteen do-nothing entries. |
| CON-2a | `isatty` on it is false — it lacks bit `0x02`. |
| CON-2b | A write to it reports zero bytes and advances nothing. |
| CON-2c | Every entry point is populated, never null. |
| CON-3 | `A0(99h)` reaches `AddDevice` through the B0 vector, per `SYS-11b`. |
| CON-4 | `C0(1Bh)` removes `"tty"`, installs the selected console, then opens the standard descriptors. |
| CON-4a | An unknown selector leaves no console and no standard descriptors. |
| CON-5 | `stdin` is `open("tty00:", 1)` and `stdout` is `open("tty00:", 2)`. |
| CON-5a | Their numbers are inherited from first fit; the `!= 0` guard catches a failing device `open`, not drift. |
| CON-5b | The modes `1` and `2` are reproduced; no meaning is assigned to them. |
| CON-6 | `C0(12h)` publishes, clears, then installs the console. |
| CON-6a | The table is cleared explicitly — which is what makes `CON-4a` leave no descriptors. |
| CON-6b | The console selector is stored for `B0(38h)`. |
| CON-7 | `kernelInit` calls `C0(12h)(0)`. |
| CON-7a | Self-test step 10's descriptors become `2` and `3`. |
| CON-8 | Diagnostics stay deferred; `FD-5a`'s is an abort path, not a print. |
| CON-9 | Only the descriptor's addresses and `CON-3`'s vector call are target-only. |
