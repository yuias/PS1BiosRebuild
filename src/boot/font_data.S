/*
 * The Shift-JIS glyph blocks.
 *
 * Implements docs/spec/45-shift-jis-font.md, FONT-1 and FONT-3.
 *
 * ROM-resident: 104 KB cannot live in an image the boot copies into RAM, and the
 * reference puts its glyphs in ROM for the same reason.
 *
 * The data is NOT the reference's. tools/makefont.py builds it at build time from
 * third_party/fonts/milkjf_k16.bdf -- see licenses/README.md for why, and for the two
 * licences that apply.
 *
 * The file is found on the assembler's include path, which CMake points at the build
 * directory -- the generator writes it there.
 *
 * FONT-4: these symbols are what psxSjisGlyphAddress hands out. The reference's blocks are
 * at 0xBFC66000 and 0xBFC69D68; those are not ABI and are not reproduced.
 */

    .section .rodata.rom, "a", @progbits
    .align 2

    .globl kPsxFontNonKanjiBlock
kPsxFontNonKanjiBlock:
    .incbin "font.bin", 0, 524 * 30
    .size kPsxFontNonKanjiBlock, . - kPsxFontNonKanjiBlock

    .globl kPsxFontKanjiBlock
kPsxFontKanjiBlock:
    .incbin "font.bin", 524 * 30, 2965 * 30
    .size kPsxFontKanjiBlock, . - kPsxFontKanjiBlock
