# Specification: The Boot Screen

Derived from [`docs/analysis/64-display-init-and-the-rect-fill.md`](../analysis/64-display-init-and-the-rect-fill.md)
and [`56`](../analysis/56-gpu-driver.md) §8, with [`42`](42-gpu.md) for the nine slots it
uses and [`45`](45-shift-jis-font.md) for the glyphs.

[`48`](48-boot-shell.md)'s Scope paragraph reserved this group: the shell slot exists and
holds a wait, and what is *shown* during that wait is specified here. Nothing in `48`
changes — `SHELL-2` already says the reference's menu and artwork stay unimplemented, and
that is still true of everything below.

## SCR-1: What is on the screen

Three lines of text on a plain field, drawn once, before the wait begins:

```
PS1BIOSREBUILD
VER 0.1
BUILD 1A2B3C4
```

The first is the project, the second the ROM version already pinned in
`src/boot/rom_version.S`, the third the commit the image was built from (`SCR-7`).

**This is not a reproduction of anything.** The reference's screen is a program and its
artwork; ours exists because a machine sitting at POST 7 with a blank display is
indistinguishable from a machine that has died, and the person in front of it is the one
being told apart. Recorded as an addition rather than a deviation: there is no reference
behaviour here to be faithful or unfaithful to.

### SCR-1a: Twenty-one columns, and why the text reads the way it does

`SCR-2`'s mode is 256 pixels wide and `SCR-6a`'s screen cell is 12, so a line is
**twenty-one glyphs** and no more, with four pixels left over at the right edge. The wording
above is chosen to fit rather than to read well, and a line that would overflow is truncated
rather than wrapped — a boot screen that reflows is a layout engine, and this is three
`printf`-less strings.

**The column count is the display's, not the text's**: it is the width divided by the cell,
and the text starts at x=16, so the twenty-first column would begin at x=256 and never
appear. A line is fully visible up to **twenty** characters. The truncation bound is left at
the display's own figure rather than tied to a margin `SCR-8` is free to move, and the three
strings are at most fourteen characters, so nothing reaches either number — this is written
down so that a fourth line does not have to rediscover it.

## SCR-2: The display init is `56` §8's, and the choice is recorded

`docs/analysis/64` §3 found that the reference's dead region holds **two** display inits
that disagree, so "the reference's setup" is not a single thing to copy. Ours takes `56`
§8's — 256x240, non-interlaced, 15-bit — for two reasons: the 640x240 alternative sets the
interlace bit, which doubles the cost of being wrong about a field, and 256 wide fits
`SCR-1a`'s line without a scroll.

| Call | Value | What |
| --- | --- | --- |
| `A0(48h)` | `0x00000000` | `GP1(00)` reset |
| `A0(48h)` | `0x03000000` | `GP1(03)` display enable |
| `A0(48h)` | `0x06C60260` | `GP1(06)` horizontal display range |
| `A0(48h)` | `0x07040010` | `GP1(07)` vertical display range |
| `A0(49h)` | `0xE1000400` | `GP0(E1)` draw mode |
| `A0(49h)` | `0xE3000000` | `GP0(E3)` drawing area top-left |
| `A0(49h)` | `0xE407FFFF` | `GP0(E4)` drawing area bottom-right |
| `A0(49h)` | `0xE5000000` | `GP0(E5)` drawing offset |
| `A0(48h)` | `0x08000000` | `GP1(08)` display mode |

Two departures from the sequence as `56` §8 recorded it, both deliberate:

- **`GP1(08)` is sent once, not three times.** The reference's other two are separated by
  the clear (`64` §2) and by `0xBFC00778`'s caller doing other work; nothing establishes
  that the repetition is required, and this project does not reproduce dead code's
  redundancy as if it were protocol.
- **The settle between every pair is not reproduced.** `56` §8's is four stores to a fixed
  RAM word. Ours calls the same published slots through the same vectors, which is far
  more work per command than four stores, so the delay it stands for is already there.

## SCR-3: The clear is the reference's, oversize and all

`64` §2's four `GP0(28)` quads, through `A0(4Ah)`, covering the framebuffer's four
quadrants at `0x201` by `0x101` each. **The one-pixel oversize is kept and is not a
mistake**: the rasteriser excludes the far edges, so exact-size quads leave one-pixel seams.

The colour is ours. Black is the reference's choice for its clear; ours is `SCR-6`'s
background, which is not black so that "the GPU is running and the screen is ours" is
visible before a single glyph is.

**`GP0(28)` is a drawing command and `GP0(A0)` is not**, so the clear is clipped to the
drawing area and shifted by the drawing offset while the glyph transfers ignore both
(`64` §1). **The init must therefore run before the clear.** Reordering them silently
produces an unclipped or unshifted fill, which is the kind of thing that looks like a GPU
bug for an afternoon.

## SCR-4: The text is glyphs, blitted one cell at a time

```
drawText(x, y, text):
    for each character:
        code    = wideCode(character)                # SCR-5
        address = B0(51h)(code)                      # through the vector
        if address < 0: skip the cell
        expand the ink box of the 30-byte cell into 12x13 pixels   # SCR-6, SCR-6a
        A0(46h)(x, y, 12, 13, pixels)                # psxGpuWriteRect
        x += 12
```

- **`B0(51h)` is kernel-resident and the screen is ROM-resident**, so the lookup goes
  through the B0 vector like every other crossing (`SYS-11`, and `SELF-9a` for why the
  inline assembly is not hand-rolled again here).
- **`A0(46h)`, not `A0(47h)`.** The DMA path's block count truncates (`GPU-6a`); the CPU
  path moves all of it, and a cell is 312 bytes.
- One cell per call. Batching whole lines into one rectangle would need a line-sized
  staging buffer, and `SCR-8`'s note on `.bss` is why there is not one.

This closes `FONT-6`'s open half for free: the font's logic is host-tested and its
**wiring through the vectors has never run on a CPU**. After this group it runs on every
boot, which is what `docs/project-state.md` §5.3 called "nearly free".

## SCR-5: ASCII reaches the glyphs through the full-width block

`FONT-2`'s map covers `0x8140`-`0x84BE` and `0x889F`-`0x9872`. There is **no half-width
ASCII in it**, so a character is mapped to its full-width Shift-JIS twin:

| Input | Code |
| --- | --- |
| `' '` | `0x8140` |
| `'0'`-`'9'` | `0x824F` + (c - `'0'`) |
| `'A'`-`'Z'` | `0x8260` + (c - `'A'`) |
| `'a'`-`'z'` | uppercased first, then as above |
| `'.'` | `0x8144` |
| `'+'` | `0x817B` |
| `'-'` | `0x817C` |
| anything else | no glyph; the cell is skipped |

`'+'` is in the table for one reason: it is `SCR-7`'s dirty marker, and a map without it
skips the single character that says the image is not the commit beside it. Found by
looking at the screen — the first build stamped `449729c+` and the screen said `449729C`.

Uppercasing rather than mapping the lower-case block is a choice, not a limitation: mixed
case is harder to read than capitals at this size, and `SCR-1`'s three lines have no reason
to need it.

**A half-width font is still not here, and its case is now narrower.**
`docs/analysis/60` §6's 1620 unread bytes after the kanji block look like one, and reading
them settles what the reference had. What one would buy this screen is columns — the M+
package ships a 6x13 half-width set under the same licence — and `SCR-1a`'s twenty-one are
enough for what `SCR-1` says. The strokes are no longer an argument for it: `SCR-6a` draws
the glyphs at their own size.

## SCR-6: Bits become pixels, in RGB555

`FONT-1`'s cell is fifteen rows of two bytes, most significant bit leftmost. Bits become
16-bit pixels — foreground where there is ink, background where there is none — and pixels
are packed two to a word, low half first, because that is the order `GP0(A0)` reads them
(`GPU-5`).

The two colours are ours and are constants, not configuration. They are `0x7FFF` and a dark
field; nothing reads them back and nothing else depends on them.

### SCR-6a: The screen draws the ink box, not the cell

The **screen cell is `FONT-3a`'s ink box — 12 by 13** — read out of the 16x15 cell at
column 2, row 1. The margin around it is blank in every glyph, so drawing it would only
spend pixels: the text would sit in 16-wide columns with four dead ones between the letters.

**Nothing is scaled.** One bit is one pixel, as `SCR-6` says; the cell is smaller because
the glyphs are, not because they were reduced. Three lines of 16-pixel capitals fill a
256x240 field like a warning banner, and this is how the screen avoids that without
touching a pixel of the font.

`FONT-3a`'s box is published in `include/psx/font.hpp` for exactly this reader, and
`tools/makefont.py` refuses a font that does not fit it — so a font swap cannot quietly
move the box this crops to.

**This is a property of the font, not of `B0(51h)`.** A caller that wants the whole cell
gets it; the screen is the one that knows the margin is blank.

## SCR-7: The build stamp

A generated header carries `git rev-parse --short HEAD`, regenerated **on every build**
rather than at configure time — a configure-time stamp goes stale the moment the tree moves
on, and a boot screen whose hash is a lie is worse than one with no hash.

- Written through CMake's copy-if-different, so an unchanged hash does not force a rebuild.
- **A dirty tree is stamped `<hash>+`.** The image is then not the commit, and saying so
  costs one character.
- **No git, or no repository: the string is `UNKNOWN`.** A tarball build must not fail.

`src/boot/rom_version.S` is **not touched**. Its string is pinned at `0xBFC7FF32` because
identification tools look for a version banner there — a placement this project matches by
convention rather than by requirement; no numbered requirement covers it, which is worth
knowing before anything is built on it. It is not a place to add fields to.

## SCR-8: Placement, and where the pixels live

`psxBootScreen()` is **ROM-resident** (`src/boot/boot_screen.cpp`), called by
`psxBootShell` before its wait loop.

The glyph staging buffer is **on the stack**, not in `.bss`. This file is ROM-resident but
its `.bss` is not — it lands in the kernel's, below `0xE000` — and the link script asserts
that boundary. A kilobyte of static pixel buffer breaks the build, which is how this was
found; 312 bytes on the tail's own frame does not.

The parts that are pure — `SCR-5`'s map, `SCR-6`'s expansion, `SCR-1a`'s truncation — live
in `src/boot/boot_screen_text.cpp` — **ROM-resident, and it has to be**, because
`boot_screen.cpp` calls into it and a `jal` cannot cross the region boundary (`SYS-11`).
It is named in `tests/CMakeLists.txt` so the host builds it too, which is
`src/boot/loader.cpp`'s arrangement exactly.

## SCR-9: What verifies it

- **`tests/`** covers `SCR-5`'s map for every branch including the unmapped one, `SCR-6`'s
  expansion bit for bit against hand-written cells — the half-word packing order, the ink
  box's last row reaching the last output row, and a cell with ink **only** in the margin
  coming out empty — and `SCR-1a`'s truncation at twenty-one.
- **`checkimage.py`** requires `psxBootScreen` to be ROM-resident and unpublished, as
  `SHELL-8` does for the shell, and requires the build-stamp string to be present and
  NUL-terminated in the image.
- **`tools/runimage.py`** is the hang gate. `GPU-3`'s wait has no bound, so a wrong guess
  about `GPUSTAT` stops the machine — and the trace stopping at POST `0x07` is exactly what
  that looks like. **Measured before this specification was written**: a throwaway build
  containing `SCR-2`'s init, `SCR-3`'s clear and one `A0(46h)` transfer boots Redux to POST
  `0xAA` unchanged. `docs/project-state.md` §5.3's "worth doing carefully, or not at all"
  was written before that could be checked cheaply.
- **`tools/runshell.py` and `psxctl vram`** are the pixel gate, and PS1e is the only place
  it can run. The same throwaway build put a 256x240 display up, filled the framebuffer and
  landed a white 16x16 block at (16,16) — verified in a VRAM dump, not inferred.

**This group is the first thing in the project to drive a GPU transfer path on a CPU**, so
half of `GPU-10`'s blind spot closes with it: `A0(46h)`'s whole sequence and `A0(4Ah)`'s
word loop now run on every boot. The DMA half is the self-test's step 20 (`SELF-10`), which
took the same recipe.

Note also that `SCR-4` chooses `A0(46h)` over `A0(47h)` for the glyphs, so nothing on the
boot path is affected by `GPU-7b`: only the list transfer clears `DICR`, and this screen
never sends one.

## Requirements summary

| ID | Requirement |
| --- | --- |
| `SCR-1` | Three lines: project, ROM version, build stamp — drawn once, before the wait |
| `SCR-1a` | Sixteen glyphs to a line; longer lines are truncated, not wrapped |
| `SCR-2` | `56` §8's display init, `GP1(08)` once and no settle stores |
| `SCR-3` | `64` §2's four oversize `GP0(28)` quads, in our colour, after the init |
| `SCR-4` | One `A0(46h)` transfer per cell, glyph addresses through the `B0` vector |
| `SCR-5` | ASCII maps to the full-width Shift-JIS block; unmapped characters are skipped |
| `SCR-6` | One bit to one RGB555 pixel, two to a word, low half first |
| `SCR-7` | The commit hash is regenerated every build, `+` when dirty, `UNKNOWN` without git |
| `SCR-8` | `psxBootScreen` is ROM-resident and unpublished; the staging buffer is on the stack |
| `SCR-9` | Host tests for the pure parts, `checkimage` for residency and the stamp, Redux for the hang, PS1e's VRAM dump for the pixels |
