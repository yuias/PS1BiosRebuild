# Analysis: The Console Ring Buffer

`C0(15h)`, `C0(17h)` and `C0(18h)` — the kernel's circular character buffer, and the
XON/XOFF and Ctrl-C handling that sits on top of it. Nothing in the kernel uses these.
The only caller in the reference image is the serial console driver in ROM, which is why
they come first: `A0(98h)`'s `read` is a ring pop and its interrupt-free input path is a
ring push.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x34b4 0x352c   # C0(17h) _circgetc
tools/romdis.py assets/SCPH-7000.bin $K --range 0x352c 0x3570   # C0(18h) _circputc
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3f04 0x3ff0   # C0(15h) _cdevinput
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2fc8 0x3000   # ioabort, for the underflow
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0dbb0 0xbfc0dbe0   # the ROM's thunks
```

## Identification

| Slot | Address | Function |
| --- | --- | --- |
| `C0(15h)` | `0x3F04` | `_cdevinput(circ, c)` |
| `C0(17h)` | `0x34B4` | `_circgetc(circ)` |
| `C0(18h)` | `0x352C` | `_circputc(c, circ)` |
| `C0(19h)` | `0x2FC8` | `_ioabort(a, b)` — already read in `docs/analysis/26` |

The names come from the reference's own string table: `0x6E94` is `"_circgetc"`, which
`C0(17h)` passes to `ioabort`.

The ROM reaches all three through the `C0` vector, not by name — `0xBFC0DBB0`,
`0xBFC0DBC0` and `0xBFC0DBD0` are three-instruction thunks loading `$9` with `0x15`,
`0x16` and `0x17` and jumping to `0xC0`. `SYS-11` again, and the same shape as
`AddDummyTtyDevice`'s (`docs/analysis/26`).

## The ring is an interface, not a kernel table

All three take a caller-supplied pointer. The buffer lives in the *driver*, not in the
kernel: the serial console's two rings are at `0xA000BF48` and `0xA000C054`, a stride of
`0x10C` apart, and the kernel never learns where they are.

| Offset | Contents |
| --- | --- |
| `+0x00` | flags |
| `+0x04` | write pointer |
| `+0x08` | read pointer |
| `+0x0C` | `0x100` bytes of data |

`0x10C` total. Both ends are **pointers into the buffer**, not indices — `_circgetc`
compares the read pointer against `circ + 0x10C` and reloads it with `circ + 0x0C`.
Storing absolute addresses is what makes the struct relocatable without the kernel
knowing its address, and it is also why a ring the driver has zeroed is not yet usable:
see below.

### The flag bits

| Bit | Meaning | Written by |
| --- | --- | --- |
| `0x01` | take the input verbatim — no XON/XOFF, no Ctrl-C | the driver's `ioctl 0x7401` |
| `0x02` | stopped by XOFF | `_cdevinput` itself |
| `0x04` | Ctrl-C aborts | **nothing found** |

Bit `0x04` is read by `_cdevinput` and set by nothing in either the kernel or the ROM.
Recorded as unestablished rather than guessed at.

## `C0(18h)` `_circputc(c, circ)`

```
next = circ->write + 1
if (next >= circ + 0x10C) next = circ + 0x0C
if (next == circ->read) return          # full -- the character is DROPPED
*(char*)circ->write = c
circ->write = next
```

Three things:

- **A full ring silently drops the character.** No return value says so — `$v0` is left
  holding the old write pointer, and the one caller ignores it.
- **The capacity is 255, not 256.** "Full" is one slot short of the buffer, because
  `write == read` has to mean empty.
- **The wrap is computed on `write + 1`, before the fullness test**, so the byte is
  always stored at the pre-increment pointer. `_circgetc` wraps in the opposite order —
  after the read. The two are consistent, but not symmetric to look at.

## `C0(17h)` `_circgetc(circ)`

```
if (circ->read == circ->write) ioabort("_circgetc", <undefined>)
c = *(uint8_t*)circ->read
circ->read += 1
if (circ->read >= circ + 0x10C) circ->read = circ + 0x0C
return c                                 # 0..255, masked
```

- **Underflow is diagnosed and then ignored.** `ioabort` prints and returns
  (`docs/spec/23`, `CON-8`), so the pop happens anyway: it returns a stale byte and
  advances the read pointer *past* the write pointer, leaving the ring 255 characters
  full instead of empty. The caller is expected not to do this — the driver tests
  `read != write` first — and nothing recovers if it does.
- **`ioabort`'s second argument is whatever `$a1` happened to hold.** `_circgetc` takes
  one argument and never writes `$a1`, so the `%s` formats the caller's second argument
  as a string. For the driver, that is a register left over from `transfer`.
- **The byte is masked to `0..255`**, unlike `getc` (`docs/analysis/27`), which
  sign-extends. A ring holding `0xFF` is not mistakable for a failure here.

## `C0(15h)` `_cdevinput(circ, c)`

The line discipline. One character in, at most one character stored.

```
c = (int8_t)c                            # sign-extended from the low byte
if (c == 0) goto store
if (circ->flags & 0x01) goto store       # verbatim mode
if ((c & 0xFF) == 0x03 && (circ->flags & 0x04)) A0(B2h)(1)
if ((c & 0x7F) == 0x13) {                # XOFF
    if (*(0x890C) != 0) return           # ... and the character is NOT stored
    circ->flags |= 0x02
    return
}
if ((c & 0x7F) == 0x11) {                # XON
    circ->flags &= ~0x02
    return
}
store:
if (circ->flags & 0x02) return           # stopped -- the character is DROPPED
_circputc(c, circ)
```

- **XON and XOFF are matched on seven bits**, so `0x93` stops the console and `0x91`
  starts it, exactly as `0x13` and `0x11` do. The Ctrl-C test is on all eight.
- **While stopped, input is discarded.** Bit `0x02` is named for output flow control —
  the driver's transmit path spins on it — but the same bit gates the store here, so an
  XOFF loses everything typed until the XON. The XON itself is matched before the test,
  which is the only reason the console can ever be restarted.
- **Ctrl-C does not consume the character.** The abort call falls through into the
  XON/XOFF tests and then into the store, so a Ctrl-C that does not abort is delivered to
  the reader like any other byte.
- **`0x0000890C` is the flow-control kill switch** — and it accounts for the variable
  `docs/analysis/26` and `docs/analysis/27` both left open. `C0(1Bh)` clears it and
  `findDevice`'s not-found path clears it; nothing found sets it. So on a booted machine
  XOFF is always honoured, and the branch that would ignore it is unreachable.
- **`A0(B2h)` again.** The Ctrl-C abort is the same entry point `ioabort` ends in, still
  unread (`docs/analysis/26`). Both call it with `1`.

## What this leaves

Settled: the ring layout, both ends' wrap rules, the drop-on-full and diagnose-on-empty
behaviour, the line discipline, and what `0x890C` is for.

Not settled:

- Flag bit `0x04`, above.
- `A0(B2h)`, still.
- Whether anything other than a console driver was meant to use these. The interface is
  general, the two reference instances are both serial channels.
