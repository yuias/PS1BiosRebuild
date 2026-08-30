# Third-Party Material

Everything this project ships that it did not write. There is one entry.

`docs/clean-room-policy.md` rule 3 forbids reproducing the reference ROM's strings,
artwork or branding. The Shift-JIS font in the reference is **artwork** — 104 KB of bitmap
glyphs, a fifth of that image — so `B0(51h)` and `B0(53h)` cannot be implemented by copying
what they point at. They are implemented over a font built from freely-licensed material
instead.

## The font

| | |
| --- | --- |
| Vendored at | `third_party/fonts/mplus_j12r.bdf` |
| Upstream | M+ BITMAP FONTS 2.2.4, `fonts_j/mplus_j12r.bdf` |
| Coverage | JIS X 0208:1990, 12×13, 6963 glyphs |
| Used by | `tools/makefont.py`, at build time |

**The provenance is a single link.** M+ BITMAP FONTS are COZ's own work — the README
reproduced at `licenses/mplus/README_E` describes the foundry as one the author started
and drew, including the kanji, rather than an assembly of other people's sets. Nothing
else's licence reaches this font.

Its terms, reproduced verbatim at `licenses/mplus/LICENSE_E` and `licenses/mplus/LICENSE_J`
— the Japanese one is EUC-JP, as shipped, and is the same text:

> These fonts are free softwares. Unlimited permission is granted to use, copy, and
> distribute it, with or without modification, either commercially and noncommercially.
> THESE FONTS ARE PROVIDED "AS IS" WITHOUT WARRANTY.

That covers exactly what is done here — converting the format, placing each 12×13 glyph in
`FONT-1`'s 16×15 cell, embedding the result in a binary, and redistributing it.

### What was here before

The font was `milkjf_k16.bdf` until 2026-08-30, a 16×16 set whose kanji came from
**Shinonome**, so the chain was two links and the load-bearing one was a declaration not to
exercise copyright rather than a grant. M+ replaces it with a single unlimited grant, and
the 12×13 glyph also removes the row merge the 16-row font needed to fit the cell
(`FONT-3a`). The milkjf and Shinonome licence files are removed with the font they covered.

## Why it is vendored rather than fetched

The build has to be reproducible from a checkout, and a generated font table that differs
between two builds would make `tools/checkimage.py`'s image checks meaningless. One BDF is
1.1 MB; a submodule of a whole font package for one file is worse.

`.gitignore` used to exclude `licenses/`; that line was removed when this directory was
created.
