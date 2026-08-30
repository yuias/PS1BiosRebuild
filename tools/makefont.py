#!/usr/bin/env python3
"""Build the Shift-JIS glyph tables from a BDF font.

Implements docs/spec/45-shift-jis-font.md, FONT-3 and FONT-4.

The reference ROM carries 104 KB of bitmap glyphs -- artwork, which
docs/clean-room-policy.md rule 3 forbids reproducing. This generates an
equivalent table from a freely-licensed font instead; see licenses/README.md.

Two things make it more than a format conversion:

  * The source glyph is 12x13 and FONT-1's cell is 16x15, so place() centres it
    and leaves the margin blank. Nothing is scaled and no row is merged: a
    smaller glyph that fits is placed, where a 16-row font would have had to
    lose a row to the cell.
  * The index order is the reference's, not the font's (FONT-2). It is a
    piecewise-linear map with two anchors per Shift-JIS row, and expanding the
    buckets the obvious way is wrong for 31 of every 94 kanji --
    docs/analysis/60-shift-jis-font.md §3b.
"""

from __future__ import annotations

import argparse
import pathlib
import sys

# FONT-1: the cell. Fifteen rows of two bytes, most significant bit leftmost.
GLYPH_ROWS = 15
GLYPH_COLUMNS = 16
GLYPH_BYTES = 30

# FONT-3a: the source glyph and where it sits in the cell. The margin is split evenly,
# which is what makes a run of cells read as evenly spaced text. These four numbers are
# also in include/psx/font.hpp, because the boot screen draws the ink box rather than the
# whole cell (SCR-6a) -- the check in buildBlock() is what keeps the two in step.
INK_WIDTH = 12
INK_HEIGHT = 13
INK_LEFT = (GLYPH_COLUMNS - INK_WIDTH) // 2
INK_TOP = (GLYPH_ROWS - INK_HEIGHT) // 2

# FONT-2: the two blocks and the codes each covers, from B0(51h)'s range checks.
NON_KANJI_FIRST, NON_KANJI_LAST = 0x8140, 0x84BE
KANJI_FIRST, KANJI_LAST = 0x889F, 0x9872

# docs/analysis/60 §4. Nineteen anchors for the non-kanji block and thirty-two for the
# kanji one, each `(first Shift-JIS code, index of that code)`. Transcribed from the
# reference's table rather than recomputed: the non-kanji half is not a formula.
NON_KANJI_ANCHORS = [
    (0x8140, 0), (0x8180, 63), (0x81B8, 108), (0x81C8, 116), (0x81DA, 123),
    (0x81F0, 138), (0x81FC, 146), (0x824F, 147), (0x8260, 157), (0x8281, 183),
    (0x829F, 209), (0x8340, 292), (0x8380, 355), (0x839F, 378), (0x83BF, 402),
    (0x8440, 426), (0x8470, 459), (0x8480, 474), (0x849F, 492),
]


def kanjiIndex(code: int) -> int:
    """FONT-2: the kanji map, as the reference computes it.

    Two anchors per row -- the second one at 0x..9F, which is *above* the codes
    0x80-0x9E that it serves, so their offset from it is negative. That is the
    part a forward expansion gets wrong.
    """
    lead, trail = code >> 8, code & 0xFF
    half = 0 if trail < 0x7F else 1
    bucket = ((lead * 2 + half) - 0x111) & 0xFF
    # The reference stores an anchor per bucket; they are a plain 94-per-row
    # progression from 亜, so this computes what it would have looked up.
    first = (lead << 8) | (0x40 if half == 0 else 0x9F)
    return code - first + bucket * 94


def nonKanjiIndex(code: int) -> int | None:
    """FONT-2: the non-kanji map. Piecewise, and the pieces are not uniform."""
    for i, (first, index) in enumerate(NON_KANJI_ANCHORS):
        length = (NON_KANJI_ANCHORS[i + 1][1] - index
                  if i + 1 < len(NON_KANJI_ANCHORS)
                  else NON_KANJI_LAST + 1 - first)
        if first <= code < first + length:
            return index + (code - first)
    return None


def sjisToJis(code: int) -> int:
    """Shift-JIS to the JIS code a BDF's ENCODING uses."""
    lead, trail = code >> 8, code & 0xFF
    base = 0x81 if lead <= 0x9F else 0xC1
    lead = (lead - base) * 2 + (0x21 if trail < 0x9F else 0x22)
    trail = trail - 0x1F if trail < 0x7F else (trail - 0x20 if trail < 0x9F
                                               else trail - 0x7E)
    return (lead << 8) | trail


def readBdf(path: pathlib.Path) -> dict[int, list[int]]:
    """Return {JIS code: [row bitmaps]}, each row left-aligned in sixteen bits.

    A BDF row is padded to whole bytes, so a 12-wide glyph arrives as four hex digits
    with the leftmost pixel already in bit 15 -- the same convention FONT-1 wants. A
    narrower font would arrive in two digits and is shifted up to match.
    """
    glyphs: dict[int, list[int]] = {}
    encoding: int | None = None
    rows: list[int] = []
    inBitmap = False
    for raw in path.read_text(encoding="latin-1").splitlines():
        line = raw.strip()
        if line.startswith("ENCODING"):
            encoding = int(line.split()[1])
        elif line == "BITMAP":
            inBitmap, rows = True, []
        elif line == "ENDCHAR":
            inBitmap = False
            if encoding is not None and rows:
                glyphs[encoding] = rows
            encoding = None
        elif inBitmap:
            rows.append(int(line, 16) << (16 - 4 * len(line)))
    return glyphs


def place(rows: list[int]) -> list[int]:
    """FONT-3a: the source glyph, centred in FONT-1's cell.

    Lossless by construction -- the glyph is smaller than the cell in both directions,
    so this only shifts and pads. Anything that does not fit is a font this generator
    was not written for, and fails the check in buildBlock() rather than being cropped
    here.
    """
    placed = [0] * GLYPH_ROWS
    for i, row in enumerate(rows):
        placed[INK_TOP + i] = (row >> INK_LEFT) & 0xFFFF
    return placed


def buildBlock(glyphs: dict[int, list[int]], codes: list[tuple[int, int]],
               count: int) -> tuple[bytearray, dict[str, int]]:
    """One block: `count` cells of GLYPH_BYTES, in the reference's index order."""
    out = bytearray(count * GLYPH_BYTES)
    stats = {"present": 0, "missing": 0}
    for code, index in codes:
        rows = glyphs.get(sjisToJis(code))
        if rows is None:
            # FONT-4a: an unassigned JIS position. Left blank, which is a glyph the
            # caller can draw rather than an address it cannot use.
            stats["missing"] += 1
            continue
        # FONT-3a: the ink box is a published number -- the boot screen crops to it --
        # so a font that does not match it is refused rather than quietly cropped.
        # A row arrives left-aligned in GLYPH_COLUMNS bits, so anything below the ink
        # box's width is ink this generator would have to put in the margin.
        spill = (1 << (GLYPH_COLUMNS - INK_WIDTH)) - 1
        if len(rows) > INK_HEIGHT or any(row & spill for row in rows):
            raise ValueError(
                f"glyph {code:#06x} does not fit the {INK_WIDTH}x{INK_HEIGHT} ink box")
        stats["present"] += 1
        placed = place(rows)
        for r in range(GLYPH_ROWS):
            out[index * GLYPH_BYTES + r * 2] = (placed[r] >> 8) & 0xFF
            out[index * GLYPH_BYTES + r * 2 + 1] = placed[r] & 0xFF
    return out, stats


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bdf", type=pathlib.Path)
    parser.add_argument("out", type=pathlib.Path)
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    glyphs = readBdf(args.bdf)

    nonKanji = []
    for code in range(NON_KANJI_FIRST, NON_KANJI_LAST + 1):
        index = nonKanjiIndex(code)
        if index is not None:
            nonKanji.append((code, index))
    kanji = [(code, kanjiIndex(code))
             for code in range(KANJI_FIRST, KANJI_LAST + 1)
             if 0x40 <= (code & 0xFF) <= 0xFC and (code & 0xFF) != 0x7F]

    # FONT-2: both index spaces must come out dense, or the map is wrong. The
    # reference's blocks are exactly this size, so a gap or a collision here would
    # be a bug in this file rather than a property of the font.
    for name, mapped in (("non-kanji", nonKanji), ("kanji", kanji)):
        indices = sorted(i for _, i in mapped)
        if indices != list(range(len(mapped))):
            print(f"makefont: the {name} index map is not dense", file=sys.stderr)
            return 1

    blocks = []
    for name, mapped in (("non-kanji", nonKanji), ("kanji", kanji)):
        data, stats = buildBlock(glyphs, mapped, len(mapped))
        blocks.append(data)
        if not args.quiet:
            print(f"makefont: {name}: {len(mapped)} cells, "
                  f"{stats['present']} from the font, {stats['missing']} blank, "
                  f"placed {INK_WIDTH}x{INK_HEIGHT} at ({INK_LEFT}, {INK_TOP})")

    args.out.write_bytes(blocks[0] + blocks[1])
    if not args.quiet:
        print(f"makefont: wrote {args.out} ({args.out.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
