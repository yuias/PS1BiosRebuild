# Specification: `A0(B4h)` GetSystemInfo, and the Identification Block

Derived from [`docs/analysis/66-get-system-info.md`](../analysis/66-get-system-info.md),
with [`01`](../analysis/01-rom-layout.md) and [`02`](../analysis/02-boot-sequence.md) for
the two memory regions it reads.

This is the last real function in the A0 table, and it is mostly a specification about
**data**: the function is a bounded jump table over four one-line arms, and what makes it
work is that the identification block at `0xBFC00100` and the RAM word at `0x60` hold
what it expects.

## SINF-1: The function

```
getSystemInfo(index) -> uint32_t
```

- `index >= 0x0F`: return `0`. The compare is unsigned, so every negative index takes
  this arm too.
- otherwise dispatch on `index`, per `SINF-3`.

It touches no kernel state, takes no lock and has no failure mode other than the bound.
It is ROM-resident (`SYS-11a`), like every other A-function.

## SINF-2: The identification block is an interface

`BOOT-4` requires an identification block at `0xBFC00100` and says nothing about its
contents, because at the time nothing read it. `A0(B4h)` reads it, so the layout is
fixed:

| Offset | Address | Contents |
| --- | --- | --- |
| `+0x00` | `0xBFC00100` | build date, packed decimal `YYYYMMDD` |
| `+0x04` | `0xBFC00104` | `3` |
| `+0x08` | `0xBFC00108` | project string, NUL-terminated |
| `+0x2C` | `0xBFC0012C` | board identification string, NUL-terminated |

The link script pins the block's start; the two words and the second string's offset are
this requirement's.

### SINF-2a: The strings are ours

The reference's are its vendor's and its board's, and reproducing either would put a
manufacturer's name in an image that is not theirs. `docs/clean-room-policy.md` forbids
it and so does honesty about what the image is.

So `+0x08` names this project and `+0x2C` names the target it is built for. The *layout*
is reproduced because it is an interface a caller reads by offset; the contents are not,
because they are identification.

### SINF-2b: The date word is a constant, not a build clock

`0x19970529` in `SCPH-7000` is the ROM's release date. The obvious analogue is the day
the image was built, and that is the wrong choice: it would make two builds of the same
commit differ, which `SCR-7` deliberately avoided for the boot screen's stamp by taking
the commit rather than the clock.

So it is a constant in `src/lib/system_info.cpp`, beside the strings it heads, bumped by
hand when the version string in `src/boot/rom_version.S` is. It says when this ROM was
released, which is what the reference's says.

### SINF-2c: `+0x04` is `3` because the reference's is

`3` in all three reference images, including `SCPH-1000`, which does not publish
`A0(B4h)` at all. So it does not encode a version and what it identifies is
unestablished (`docs/analysis/66` §3). Reproduced as the constant it is, and a reader
that means "which BIOS is this" is served by `+0x2C` and by the version banner.

## SINF-3: The fifteen indices

| Index | Returns |
| --- | --- |
| `0` | `[0xBFC00100]` — the date word |
| `1` | `[0xBFC00104]` |
| `2` | `0xBFC0012C` — a pointer to the board string |
| `5` | `[0x00000060] << 10` — the RAM size in kilobytes |
| `3`, `4`, `6`-`0Eh` | a constant, per `SINF-3a` |
| `>= 0x0F` | `0` |

Indices `0` and `1` are a word read at `0xBFC00100 + index * 4`, and `2` is the address
`0xBFC0012C` — that is, the reference computes them from the index rather than listing
them, and so does this. Keeping the arithmetic keeps the block's layout and the
function's answers from drifting apart.

### SINF-3a: The eleven constants

| Index | `3` | `4` | `6` | `7` | `8` | `9` | `0Ah` | `0Bh` | `0Ch` | `0Dh` | `0Eh` |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Value | `0` | `0` | `0` | `0x400` | `0` | `0x200` | `0` | `0` | `1` | `1` | `1` |

Identical in every reference image that has the function, and read by nothing in any of
them, so **what they mean is unestablished**. Reproduced as data: a value a caller may
read has to be the value it would have read, and there is no reading of the meaning to
be faithful to instead.

Sign-extended halfwords in the reference. Every value is positive, so nothing observes
the extension; ours are halfwords for the same reason the layout is reproduced.

## SINF-4: The boot writes `[0x60]`, `[0x64]` and `[0x68]`

The reference writes `2`, `0` and `0xFF` to those three words at `0xBFC003E0`
(`docs/analysis/02`). This project writes none of them: `TAIL-14`'s `SetMem` is the only
writer of `[0x60]`, so before software calls it the word holds whatever the boot left in
RAM.

That is a gap in the boot independent of this slot — `TAIL-14` already records that
shipped software reads `[0x60]` directly — and `SINF-3`'s index `5` is what makes it
visible. The boot must write all three.

### SINF-4a: Cold path only

The write belongs on the cold path, before the kernel relocation, where the reference has
it. `A0(A0h)`'s warm boot re-enters at stage 5 (`TAIL-15`), which is past that point, so
`SetMem(8)` followed by a warm boot keeps its `8`. Putting the write anywhere stage 5
re-runs would silently undo it.

`[0x64]` and `[0x68]` are read by nothing analysed. They are written because the
reference writes them and because a word that shipped software may read should not hold
whatever survived power-on.

## SINF-5: Verification

The function is pure and the block is data, so `tests/` covers the dispatch and the bound
against a host copy of the tables. What `tests/` cannot see is that the image's block is
where the function thinks it is — a link script change could move it — so
`tools/checkimage.py` decodes the block out of the built image: the two words at their
offsets, both strings NUL-terminated, and the second one at `+0x2C`.

`SINF-4`'s three writes are a target-side boot step, which is `SELF-9`'s shape: the boot
self-test reads `[0x60]` back and requires `2`. It reads the word directly rather than
calling `A0(B4h)` index 5, and it shares `ALIAS-6`'s step rather than taking one of its
own — `TAIL-9` leaves the kernel about fifty bytes short of the heap at `0xE000`, and a
step of its own does not fit in them. The dispatch is host-tested and the slot is pinned,
so what the step adds is the store and nothing else.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SINF-1 | `A0(B4h)` is a bounded fifteen-way dispatch returning `0` out of range. |
| SINF-2 | The identification block's layout: two words, two strings, fixed offsets. |
| SINF-2a | The strings are this project's, not the reference's. |
| SINF-2b | The date is a source constant, not the build clock. |
| SINF-2c | `+0x04` is `3`, reproduced without a reading. |
| SINF-3 | The fifteen indices and what each answers. |
| SINF-3a | The eleven constants, reproduced as data with their meaning unestablished. |
| SINF-4 | The boot writes `[0x60]` = `2`, `[0x64]` = `0`, `[0x68]` = `0xFF`. |
| SINF-4a | On the cold path only, so a warm boot cannot undo `SetMem`. |
| SINF-5 | `tests/` for the dispatch, `checkimage` for the block, `ALIAS-6`'s step for `[0x60]`. |
