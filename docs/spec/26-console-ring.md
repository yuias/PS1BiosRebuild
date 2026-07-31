# Specification: The Console Ring Buffer

Derived from `docs/analysis/29-console-ring.md`. `C0(15h)`, `C0(17h)` and `C0(18h)`, plus
`C0(19h)`, which this group needs and which `FD-5a` has been open-coding.

Nothing in the kernel uses these. They exist for a console driver to call, and the serial
console (`A0(98h)`) is the caller that makes them worth having — its `read` is a ring pop
and its input path is a ring push. Specified first because the driver cannot be written
without them.

## RING-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(15h)` | `_cdevinput` | `void (PsxConsoleRing* ring, int32_t c)` |
| `C0(17h)` | `_circgetc` | `int32_t (PsxConsoleRing* ring)` |
| `C0(18h)` | `_circputc` | `void (int32_t c, PsxConsoleRing* ring)` |
| `C0(19h)` | `_ioabort` | `void (const char* a, const char* b)` |

`C0(18h)`'s argument order is the character first, as `putc`'s is (`CHR-6`) and as
`_cdevinput`'s is not. Reproduced, because a caller that has the order wrong writes a
pointer's low byte into the ring rather than failing.

## RING-2: The ring is supplied by the caller

The kernel owns none of this state. All four entry points take a pointer to a structure
the driver allocates, and the kernel never learns where it is. The layout is therefore an
interface, in the same direction as `PsxDevice`'s (`DEV-3`).

| Offset | Field | Contents |
| --- | --- | --- |
| `+0x00` | `flags` | `RING-3` |
| `+0x04` | `write` | where the next stored character goes |
| `+0x08` | `read` | where the next popped character comes from |
| `+0x0C` | `data` | `0x100` bytes |

`0x10C` bytes in total.

### RING-2a: Both ends are pointers, not indices

The reference stores absolute addresses into the buffer and compares them against
`ring + 0x10C`. That is what lets the structure be relocatable without the kernel knowing
its address, and it is observable: a driver that inspects the ring — as `A0(98h)`'s
`ioctl 0x7402` does, by storing `ring + 0x0C` into both — sees addresses.

Reproduced. Unlike `PsxDevice::name` (`DEV-3`) these are **native pointers**, not
`PsxTargetAddr`: the ends are only ever written and read by this group and its driver, so
nothing has to round-trip one through 32 bits, and a host pointer costs only a wider
struct in `tests/`. The wrap bound is written as the end of `data`, not as the literal
`0x10C`, so the logic is the same on both.

### RING-2b: The capacity is 255

`write == read` means empty, so one slot is always unused. `0x100` bytes of buffer hold
`0xFF` characters.

## RING-3: The flag word

| Bit | Meaning |
| --- | --- |
| `0x01` | verbatim: no XON/XOFF, no Ctrl-C |
| `0x02` | stopped by XOFF |
| `0x04` | Ctrl-C aborts |

Bit `0x02` is written by `_cdevinput`; bit `0x01` by the driver's `ioctl`; bit `0x04` by
nothing in either image.

### RING-3a: Bit `0x04` is unestablished

It is read and never written. Defined so a driver can match the reference and so nothing
else claims the bit, and left unset everywhere, as the reference leaves it.

## RING-4: `_circputc(c, ring)`

```
next = ring->write + 1
if (next >= end of data) next = start of data
if (next == ring->read) return
*ring->write = c
ring->write = next
```

### RING-4a: A full ring drops the character silently

There is no return value and no error. A caller cannot tell a stored character from a
lost one, which is the reason `RING-2b`'s capacity matters.

## RING-5: `_circgetc(ring)`

```
if (ring->read == ring->write) ioabort("_circgetc", <the caller's second argument>)
c = (uint8_t)*ring->read
ring->read += 1
if (ring->read >= end of data) ring->read = start of data
return c
```

### RING-5a: Underflow is fatal

**Corrected by `ABORT-3a`.** This originally read "diagnosed and then performed anyway",
on the belief that `ioabort` returns. It does not, so the pop never happens and the
described end state -- a stale byte returned and the ring left 255 characters full -- does
not exist. `_circgetc` cannot underflow; it stops the machine instead.

The caller is still expected to test emptiness first, and the reference's own driver
does.

### RING-5b: The byte is unsigned

Masked to `0`-`255`, so a stored `0xFF` is not mistakable for a failure. `getc`
(`CHR-4a`) sign-extends and is; these two disagree.

### RING-5c: `ioabort`'s second argument is undefined

`_circgetc` takes one argument and never writes `$a1`, so the diagnostic formats whatever
the caller left there as a string. Ours passes `""`, which is the same deviation
`HEAP-0` licenses everywhere else: the reference's effect is undefined behaviour, not an
observable result.

## RING-6: `_cdevinput(ring, c)`

```
c = (int8_t)c
if (c == 0) goto store
if (ring->flags & 0x01) goto store
if ((c & 0xFF) == 0x03 && (ring->flags & 0x04)) abort()
if ((c & 0x7F) == 0x13) { if (flow control is disabled) return
                          ring->flags |= 0x02; return }
if ((c & 0x7F) == 0x11) { ring->flags &= ~0x02; return }
store:
if (ring->flags & 0x02) return
_circputc(c, ring)
```

### RING-6a: XON and XOFF are matched on seven bits

`0x93` stops the console and `0x91` restarts it, exactly as `0x13` and `0x11` do. The
Ctrl-C test is on all eight bits, so `0x83` is not it.

### RING-6b: While stopped, input is discarded

Bit `0x02` is named for output — the driver's transmit path spins on it — but it gates
the store here too, so everything typed between an XOFF and its XON is lost. The XON is
matched before the test, which is the only reason the console restarts at all.

### RING-6c: Ctrl-C is stored as well

The abort test falls through into the XON/XOFF tests and then into the store, so a
Ctrl-C that does not abort reaches the reader like any other byte.

### RING-6d: Neither XON nor XOFF is stored

Both return before the store, whether or not they changed anything.

## RING-7: The flow-control kill switch

`_cdevinput` reads a kernel variable before honouring an XOFF and ignores the character
entirely when it is non-zero. `C0(1Bh)` clears it (`CON-4`) and `findDevice`'s not-found
path clears it; nothing in either image sets it.

Reproduced as a variable cleared with the console, because `CON-4` already clears it and
because a driver could set it. Its only effect is to make `RING-6`'s XOFF branch
unreachable on a booted machine.

This closes the open question `docs/analysis/26` and `docs/analysis/27` both recorded
against `0x890C`.

## RING-8: `_ioabort(a, b)`

```
printf("ioabort exit:%s %s\n", a, b)
A0(B2h)(1)
```

Promoted from the open-coded copy `FD-5a` left in the file group's allocator, which now
calls this instead. Same text, same arguments — and, per `ABORT-3`, **no return**: every
caller's code after the call is unreachable.

### RING-8a: Withdrawn — the abort is not deferred

This deferred `A0(B2h)` as unread and left the slot on the stub. `docs/spec/28-io-abort.md`
reads it: it is a `longjmp`, the slot is claimed (`ABORT-1`), and `ioabort` does not return
(`ABORT-3`). `RING-6`'s Ctrl-C branch reaches the same entry point and does not return
either.

## RING-9: Nothing is target-only

Ring manipulation is pointer arithmetic and a flag word, and the diagnostic goes through
`psxKernelPrintf`, which `FILE-13` has already split. So `tests/` builds all of it and
the whole group is host-testable — including `RING-5a`'s underflow, which a test can
provoke and observe through `ABORT-5`'s host `longjmp`.

The one thing `tests/` cannot check is the slot wiring, which `checkimage.py` pins as
usual (`RING-1`).

## Requirements summary

| ID | Requirement |
| --- | --- |
| RING-1 | Four `C0` slots, with `_circputc`'s character argument first. |
| RING-2 | The ring is caller-supplied; the `0x10C` layout is an interface. |
| RING-2a | Both ends are pointers into the buffer, not indices. |
| RING-2b | The capacity is 255 of `0x100` bytes. |
| RING-3 | Three flag bits, one of them unestablished. |
| RING-3a | Bit `0x04` is defined, read, and set by nothing. |
| RING-4 | `_circputc` stores at the write end. |
| RING-4a | A full ring drops the character with no report. |
| RING-5 | `_circgetc` pops from the read end. |
| RING-5a | Underflow is fatal; the pop never happens (`ABORT-3a`). |
| RING-5b | The byte is unsigned, unlike `getc`'s. |
| RING-5c | The diagnostic's second argument is undefined; ours is `""`. |
| RING-6 | `_cdevinput` is the line discipline. |
| RING-6a | XON/XOFF match seven bits; Ctrl-C matches eight. |
| RING-6b | Input is discarded while stopped. |
| RING-6c | Ctrl-C is stored as well as acted on. |
| RING-6d | Neither XON nor XOFF is stored. |
| RING-7 | The flow-control kill switch is a variable cleared with the console. |
| RING-8 | `_ioabort` becomes a slot, and does not return (`ABORT-3`). |
| RING-8a | Withdrawn — `A0(B2h)` is read and claimed (`ABORT-1`). |
| RING-9 | No target-only part; `checkimage` pins the slots. |
