// Tests for docs/spec/45-shift-jis-font.md.
//
// FONT-6: the glyphs themselves are tools/makefont.py's, and its own density check is what
// covers them. This covers the map.

#include <psx/font.hpp>

#include <cstdint>
#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

bool validTrail(int32_t code) {
  const int32_t t = code & 0xFF;
  return t >= 0x40 && t <= 0xFC && t != 0x7F;
}

// -- FONT-2: the two index spaces -------------------------------------------------------

void testTheEndsOfBothRanges() {
  expectEq(psxSjisGlyphIndex(0x8140), 0, "FONT-2: the non-kanji block starts at 0");
  expectEq(psxSjisGlyphIndex(0x84BE), kPsxSjisNonKanjiGlyphs - 1,
           "FONT-2: and ends at 523");
  expectEq(psxSjisGlyphIndex(0x889F), 0, "FONT-2: the kanji block starts at 0");
  expectEq(psxSjisGlyphIndex(0x9872), kPsxSjisKanjiGlyphs - 1,
           "FONT-2: and ends at 2964");
}

void testBothSpacesAreDense() {
  // FONT-2: every index produced exactly once. This is the property that makes a block
  // exactly as large as its glyph count, and tools/makefont.py checks the same thing.
  for (int32_t block = 0; block < 2; ++block) {
    const int32_t first = block == 0 ? kPsxSjisNonKanjiFirst : kPsxSjisKanjiFirst;
    const int32_t last = block == 0 ? kPsxSjisNonKanjiLast : kPsxSjisKanjiLast;
    const int32_t count = block == 0 ? kPsxSjisNonKanjiGlyphs : kPsxSjisKanjiGlyphs;
    static bool seen[3000];
    for (int32_t i = 0; i < count; ++i) {
      seen[i] = false;
    }
    int32_t mapped = 0;
    for (int32_t code = first; code <= last; ++code) {
      if (!validTrail(code)) {
        continue;
      }
      const int32_t index = psxSjisGlyphIndex(code);
      if (index < 0) {
        continue;
      }
      if (index >= count || seen[index]) {
        expect(false, "FONT-2: an index is out of range or repeated");
        return;
      }
      seen[index] = true;
      ++mapped;
    }
    expectEq(mapped, count, "FONT-2: every index is produced");
  }
}

void testTheKanjiAnchorsAreAboveTheirCodes() {
  // FONT-2a: 0x8940..0x897E is the first half of its row and 0x8980..0x899E the second,
  // and the second's anchor is 0x899F -- above the codes it serves.
  expectEq(psxSjisGlyphIndex(0x8940), 94, "FONT-2a: the row's first code");
  expectEq(psxSjisGlyphIndex(0x897E), 94 + 62, "FONT-2a: the last of the first half");
  // The obvious forward expansion would answer 158 here, because it would count 0x7F.
  expectEq(psxSjisGlyphIndex(0x8980), 94 + 63, "FONT-2a: and the first of the second");
  expectEq(psxSjisGlyphIndex(0x899E), 94 + 93, "FONT-2a: through to the row's last");
  expectEq(psxSjisGlyphIndex(0x899F), 188, "FONT-2a: and the next row starts clean");
}

void testTheNonKanjiRunsAreNotUniform() {
  // FONT-2: the anchors are a table because the runs are different lengths.
  expectEq(psxSjisGlyphIndex(0x817E), 62, "FONT-2: the first run ends at 0x817E");
  expectEq(psxSjisGlyphIndex(0x8180), 63, "FONT-2: and the second starts at 0x8180");
  expectEq(psxSjisGlyphIndex(0x81AC), 107, "FONT-2: which is 45 codes long");
  expectEq(psxSjisGlyphIndex(0x81B8), 108, "FONT-2: then a gap, and the third run");
}

// -- FONT-2b, FONT-2c: what the reference does not guard --------------------------------

void testAGapBetweenTheNonKanjiRunsIsRefused() {
  // FONT-2b: the reference reads an uninitialised stack byte as the bucket number here.
  expectEq(psxSjisGlyphIndex(0x81AD), -1, "FONT-2b: a code between two runs");
  expectEq(psxSjisGlyphAddress(0x81AD), -1, "FONT-2b: and the address answers -1 too");
}

void testALeadByteOffTheEndIsRefused() {
  // FONT-2b: psxSjisGlyphIndex is published, so nothing else range-checks it.
  expectEq(psxSjisGlyphIndex(0x9940), -1, "FONT-2b: past the last kanji row");
  expectEq(psxSjisGlyphIndex(0xE040), -1, "FONT-2b: and well past it");
}

void testAnInvalidTrailByteIsRefused() {
  // FONT-2c: the reference range-checks the sixteen-bit code and nothing else.
  expectEq(psxSjisGlyphIndex(0x8100), -1, "FONT-2c: a trail byte below 0x40");
  expectEq(psxSjisGlyphIndex(0x817F), -1, "FONT-2c: 0x7F is not a trail byte");
  expectEq(psxSjisGlyphIndex(0x88FD), -1, "FONT-2c: nor is 0xFD");
  expectEq(psxSjisGlyphAddress(0x8100), -1, "FONT-2c: the address refuses as well");
}

// -- FONT-2, FONT-4: the address ----------------------------------------------------------

void testTheGapBetweenTheRangesAnswersMinusOne() {
  // FONT-2: JIS rows 9 to 15, which this font does not have.
  expectEq(psxSjisGlyphAddress(0x84BF), -1, "FONT-2: one past the non-kanji block");
  expectEq(psxSjisGlyphAddress(0x8540), -1, "FONT-2: in the middle of the gap");
  expectEq(psxSjisGlyphAddress(0x889E), -1, "FONT-2: one before the kanji block");
  expectEq(psxSjisGlyphAddress(0x9873), -1, "FONT-2: and one past the kanji block");
  expectEq(psxSjisGlyphAddress(0x0041), -1, "FONT-2: an ASCII byte is not a code");
}

void testTheAddressIsTheBlockPlusThirtyPerGlyph() {
  // FONT-1, FONT-4: the caller asks rather than hardcoding, and the stride is 30.
  expectEq(psxSjisGlyphAddress(0x8140), psxFontBlockBase(kPsxFontNonKanji),
           "FONT-4: the first non-kanji glyph is at the block's base");
  expectEq(psxSjisGlyphAddress(0x8141),
           psxFontBlockBase(kPsxFontNonKanji) + kPsxGlyphBytes,
           "FONT-1: and the next is thirty bytes on");
  expectEq(psxSjisGlyphAddress(0x889F), psxFontBlockBase(kPsxFontKanji),
           "FONT-4: the kanji block is a different base");
  expectEq(psxSjisGlyphAddress(0x9872),
           psxFontBlockBase(kPsxFontKanji) + (kPsxSjisKanjiGlyphs - 1) * kPsxGlyphBytes,
           "FONT-1: through to the last glyph");
}

void testTheCodeIsMaskedToSixteenBits() {
  // The reference masks, so a caller passing a sign-extended halfword still works.
  expectEq(psxSjisGlyphIndex(0x00FF889F), 0, "FONT-2: the high half is ignored");
}

}  // namespace

int main() {
  testTheEndsOfBothRanges();
  testBothSpacesAreDense();
  testTheKanjiAnchorsAreAboveTheirCodes();
  testTheNonKanjiRunsAreNotUniform();

  testAGapBetweenTheNonKanjiRunsIsRefused();
  testALeadByteOffTheEndIsRefused();
  testAnInvalidTrailByteIsRefused();

  testTheGapBetweenTheRangesAnswersMinusOne();
  testTheAddressIsTheBlockPlusThirtyPerGlyph();
  testTheCodeIsMaskedToSixteenBits();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all font tests passed\n");
  return 0;
}
