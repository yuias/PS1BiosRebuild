// The Shift-JIS font's lookup.
//
// Implements docs/spec/45-shift-jis-font.md.
//
// B-functions, so kernel-resident -- no PSX_ROM_UNIT. Portable apart from the two block
// addresses (FONT-5), which are ROM symbols the shim supplies.

#include <psx/font.hpp>

namespace {

// FONT-2: the non-kanji block's nineteen anchors, transcribed from the reference's table
// (docs/analysis/60 §4). A run's length is the next anchor's index minus this one's,
// which is why the last one needs the block's glyph count to terminate it.
struct Anchor {
  int32_t code;
  int32_t index;
};

constexpr Anchor kNonKanjiAnchors[] = {
    {0x8140, 0},   {0x8180, 63},  {0x81B8, 108}, {0x81C8, 116}, {0x81DA, 123},
    {0x81F0, 138}, {0x81FC, 146}, {0x824F, 147}, {0x8260, 157}, {0x8281, 183},
    {0x829F, 209}, {0x8340, 292}, {0x8380, 355}, {0x839F, 378}, {0x83BF, 402},
    {0x8440, 426}, {0x8470, 459}, {0x8480, 474}, {0x849F, 492},
};
constexpr int32_t kNonKanjiAnchorCount =
    static_cast<int32_t>(sizeof(kNonKanjiAnchors) / sizeof(kNonKanjiAnchors[0]));

// FONT-2c: the reference range-checks the sixteen-bit code and nothing else, so 0x8100
// reaches its index function and lands in FONT-2b's undefined territory. Ours refuses.
bool validTrail(int32_t code) {
  const int32_t trail = code & 0xFF;
  return trail >= 0x40 && trail <= 0xFC && trail != 0x7F;
}

int32_t nonKanjiIndex(int32_t code) {
  for (int32_t i = 0; i < kNonKanjiAnchorCount; i += 1) {
    const int32_t index = kNonKanjiAnchors[i].index;
    const int32_t length = i + 1 < kNonKanjiAnchorCount
                               ? kNonKanjiAnchors[i + 1].index - index
                               : kPsxSjisNonKanjiGlyphs - index;
    const int32_t first = kNonKanjiAnchors[i].code;
    if (code >= first && code < first + length) {
      return index + (code - first);
    }
  }
  // FONT-2b: the reference falls into a branch its trees do not cover and reads an
  // uninitialised stack byte as the bucket number, in seven places.
  return -1;
}

int32_t kanjiIndex(int32_t code) {
  const int32_t lead = (code >> 8) & 0xFF;
  const int32_t trail = code & 0xFF;
  const int32_t half = trail < 0x7F ? 0 : 1;
  const int32_t bucket = (lead * 2 + half) - 0x111;
  // FONT-2b: the reference masks this to eight bits and indexes a fifty-one-entry table,
  // so a lead byte above 0x98 runs off the end. psxSjisGlyphAddress's range check stops
  // that, but psxSjisGlyphIndex is published in its own right.
  if (bucket < 0 || bucket >= (kPsxSjisKanjiGlyphs + 93) / 94) {
    return -1;
  }
  // FONT-2a: the second anchor of each row is above the codes it serves, so the
  // subtraction is negative for 0x80-0x9E and lands them below the anchor's index.
  const int32_t anchor = (lead << 8) | (half == 0 ? 0x40 : 0x9F);
  return code - anchor + bucket * 94;
}

}  // namespace

extern "C" {

int32_t psxSjisGlyphIndex(int32_t code) {
  code &= 0xFFFF;
  if (!validTrail(code)) {
    return -1;
  }
  if (code >= kPsxSjisNonKanjiFirst && code <= kPsxSjisNonKanjiLast) {
    return nonKanjiIndex(code);
  }
  if (code >= kPsxSjisKanjiFirst && code <= kPsxSjisKanjiLast) {
    return kanjiIndex(code);
  }
  return -1;
}

int32_t psxSjisGlyphAddress(int32_t code) {
  code &= 0xFFFF;
  int32_t block;
  if (code >= kPsxSjisNonKanjiFirst && code <= kPsxSjisNonKanjiLast) {
    block = kPsxFontNonKanji;
  } else if (code >= kPsxSjisKanjiFirst && code <= kPsxSjisKanjiLast) {
    // FONT-2: the gap between the two ranges -- JIS rows 9 to 15 -- answers -1, and so
    // does everything outside them.
    block = kPsxFontKanji;
  } else {
    return -1;
  }
  const int32_t index = psxSjisGlyphIndex(code);
  if (index < 0) {
    return -1;
  }
  return psxFontBlockBase(block) + index * kPsxGlyphBytes;
}

}  // extern "C"
