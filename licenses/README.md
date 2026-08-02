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
| Vendored at | `third_party/fonts/milkjf_k16.bdf` |
| Upstream | [yaft](https://github.com/uobikiemukot/yaft), `fonts/milkjf/milkjf_k16.bdf` |
| Coverage | JIS X 0208:1990, 16×16, 6971 glyphs |
| Used by | `tools/makefont.py`, at build time |

**Its provenance is a chain of two**, and both licences are reproduced here verbatim:

1. **milkjf** — `licenses/milkjf/README.1ST`. The original was made by 日本農園 for the
   X68000/X68030. 山内千里 converted it to BDF **with permission** and states the result
   is public domain; the BDF itself carries `COPYRIGHT "Public Domain"`.
2. **Shinonome (東雲フォント)** — `licenses/shinonome/LICENSE`. milkjf's README says the
   parts the original did not have — **the kanji**, Greek and Cyrillic — were filled in
   from Shinonome. This project needs almost nothing but kanji, so Shinonome's licence is
   the load-bearing one of the two.

   Its terms: everything in the archive is offered as public domain; because Japanese law
   does not permit abandoning copyright, the authors instead declare that they will not
   exercise it. Modification, format conversion, embedding and redistribution are all
   permitted, and all of it is entirely without warranty.

Both permit exactly what is done here — converting the format, modifying the glyphs
(`tools/makefont.py` has to squeeze 16 rows into 15), embedding the result in a binary, and
redistributing it.

## Why it is vendored rather than fetched

The build has to be reproducible from a checkout, and a generated font table that differs
between two builds would make `tools/checkimage.py`'s image checks meaningless. One BDF is
1.1 MB; a submodule of the whole of `yaft` for one file is worse.

`.gitignore` used to exclude `licenses/`; that line was removed when this directory was
created.
