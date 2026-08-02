#pragma once

// The Shift-JIS font: B0(51h), B0(53h).
//
// Implements docs/spec/45-shift-jis-font.md.
//
// The glyphs are NOT the reference's. Its font is 104 KB of bitmap artwork and
// docs/clean-room-policy.md rule 3 forbids reproducing artwork, so the interface is
// reproduced over a font built at build time from freely-licensed material -- see
// tools/makefont.py and licenses/README.md.
//
// Two things catch callers out:
//
//   * The block addresses are the linker's, not the reference's 0xBFC66000/0xBFC69D68
//     (FONT-4). Ask rather than hardcode.
//   * Where the reference reads uninitialised stack or runs off its table, ours answers
//     -1 (FONT-2b).

#include <stdint.h>

extern "C" {

// FONT-1: fifteen rows of two bytes, most significant bit leftmost.
inline constexpr int32_t kPsxGlyphRows = 15;
inline constexpr int32_t kPsxGlyphBytes = 30;

// FONT-2: the codes each block covers, inclusive.
inline constexpr int32_t kPsxSjisNonKanjiFirst = 0x8140;
inline constexpr int32_t kPsxSjisNonKanjiLast = 0x84BE;
inline constexpr int32_t kPsxSjisKanjiFirst = 0x889F;
inline constexpr int32_t kPsxSjisKanjiLast = 0x9872;

// FONT-2: how many glyphs each block holds. Both index spaces are dense, so these are
// also one past the largest index either can produce.
inline constexpr int32_t kPsxSjisNonKanjiGlyphs = 524;
inline constexpr int32_t kPsxSjisKanjiGlyphs = 2965;

enum PsxFontBlock : int32_t {
  kPsxFontNonKanji = 0,
  kPsxFontKanji = 1,
};

// B0(51h). -1 when the code is outside both ranges, or when FONT-2b would have sent the
// reference somewhere undefined.
int32_t psxSjisGlyphAddress(int32_t code);

// B0(53h). -1 for the same cases; the reference has no such answer and reads on.
int32_t psxSjisGlyphIndex(int32_t code);

// FONT-5: the two block addresses, which are the only target-only part. The target's are
// symbols in ROM (src/kernel/font_shim.cpp); tests/ substitutes an array.
int32_t psxFontBlockBase(int32_t block);

}  // extern "C"
