// Tests for docs/spec/49-boot-screen.md, SCR-9.
//
// The screen's GPU half cannot be checked here -- what it produces is pixels in an
// emulator's framebuffer, and `psxctl vram` is the gate for that. What CAN be checked is
// everything between a character and the words handed to GP0, which is where a mistake
// would be silent: a wrong bit order draws mirrored glyphs, and a wrong half-word order
// draws them in the wrong column, and both look like "the font is broken".

#include <psx/boot_screen.hpp>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n", static_cast<int>(what.size()),
                what.data(), actual, expected);
    ++failures;
  }
}

// -- SCR-5: the character map -------------------------------------------------------

void testTheMappedRuns() {
  expectEq(psxScreenWideCode(' '), 0x8140, "SCR-5: space");
  expectEq(psxScreenWideCode('.'), 0x8144, "SCR-5: full stop");
  expectEq(psxScreenWideCode('+'), 0x817B, "SCR-5: the dirty marker has a glyph");
  expectEq(psxScreenWideCode('-'), 0x817C, "SCR-5: hyphen");

  expectEq(psxScreenWideCode('0'), 0x824F, "SCR-5: the digits start at 0x824F");
  expectEq(psxScreenWideCode('9'), 0x8258, "SCR-5: and run to nine");
  expectEq(psxScreenWideCode('A'), 0x8260, "SCR-5: the capitals start at 0x8260");
  expectEq(psxScreenWideCode('Z'), 0x8279, "SCR-5: and run to Z");
}

void testLowerCaseIsUppercased() {
  expectEq(psxScreenWideCode('a'), psxScreenWideCode('A'), "SCR-5: a becomes A");
  expectEq(psxScreenWideCode('f'), psxScreenWideCode('F'),
           "SCR-5: which is what a lower-case hash digit depends on");
  expectEq(psxScreenWideCode('z'), psxScreenWideCode('Z'), "SCR-5: to the end of the run");
}

void testUnmappedCharactersHaveNoGlyph() {
  // Everything outside the runs above, including the ones a stamp might carry.
  expectEq(psxScreenWideCode('/'), -1, "SCR-5: unmapped punctuation");
  expectEq(psxScreenWideCode('_'), -1, "SCR-5: unmapped punctuation");
  expectEq(psxScreenWideCode('\0'), -1, "SCR-5: and a NUL is not a space");
  expectEq(psxScreenWideCode(0xE9), -1, "SCR-5: nor is a high byte");
}

// -- SCR-6: the expansion ------------------------------------------------------------

// Fifteen rows of two bytes, most significant bit leftmost (FONT-1). This one lights the
// leftmost pixel of row 0, the rightmost of row 1, and nothing else.
const uint8_t kCell[30] = {
    0x80, 0x00,
    0x00, 0x01,
};

void testTheBitOrderAndThePacking() {
  uint32_t pixels[kPsxScreenCellWidth * kPsxScreenCellHeight / 2] = {};
  psxScreenExpandGlyph(kCell, pixels);

  // Row 0's first word holds pixels 0 and 1. The low half-word is the LEFT one, which is
  // the order GP0(A0) reads them -- swap it and every glyph draws one pixel over.
  expectEq(pixels[0] & 0xFFFF, kPsxScreenInk, "SCR-6: bit 7 of the first byte is pixel 0");
  expectEq(pixels[0] >> 16, kPsxScreenPaper, "SCR-6: and pixel 1 is clear");

  // Row 1's last word holds pixels 14 and 15; the set bit is bit 0 of the second byte.
  const int32_t wordsPerRow = kPsxScreenCellWidth / 2;
  const uint32_t last = pixels[wordsPerRow * 2 - 1];
  expectEq(last & 0xFFFF, kPsxScreenPaper, "SCR-6: pixel 14 is clear");
  expectEq(last >> 16, kPsxScreenInk, "SCR-6: and bit 0 of the second byte is pixel 15");
}

void testEveryOtherPixelIsPaper() {
  uint32_t pixels[kPsxScreenCellWidth * kPsxScreenCellHeight / 2] = {};
  psxScreenExpandGlyph(kCell, pixels);

  int32_t ink = 0;
  for (uint32_t word : pixels) {
    ink += ((word & 0xFFFF) == kPsxScreenInk) ? 1 : 0;
    ink += ((word >> 16) == kPsxScreenInk) ? 1 : 0;
  }
  expectEq(ink, 2, "SCR-6: two set bits in, two ink pixels out");
}

void testTheFifteenthRowIsWritten() {
  // FONT-3a squeezes a 16-row font into fifteen rows, so the last row is real data and
  // not padding -- an expansion that stopped at fourteen would leave the cell's last
  // words holding whatever the stack had.
  uint8_t cell[30] = {};
  cell[28] = 0xFF;
  cell[29] = 0xFF;

  uint32_t pixels[kPsxScreenCellWidth * kPsxScreenCellHeight / 2] = {};
  psxScreenExpandGlyph(cell, pixels);

  const int32_t wordsPerRow = kPsxScreenCellWidth / 2;
  for (int32_t i = 0; i < wordsPerRow; ++i) {
    const uint32_t word = pixels[(kPsxScreenCellHeight - 1) * wordsPerRow + i];
    expectEq(word & 0xFFFF, kPsxScreenInk, "SCR-6: the last row's left pixels");
    expectEq(word >> 16, kPsxScreenInk, "SCR-6: and its right ones");
  }
}

// -- SCR-1a: the line measure ---------------------------------------------------------

void testTheLineTruncatesRatherThanWraps() {
  expectEq(psxScreenLineLength(""), 0, "SCR-1a: an empty line");
  expectEq(psxScreenLineLength("VER 0.1"), 7, "SCR-1a: a short line is its own length");
  expectEq(psxScreenLineLength("PS1BIOSREBUILD"), 14, "SCR-1a: and this one fits");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOP"), kPsxScreenColumns,
           "SCR-1a: exactly sixteen is not truncated");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOPQRSTUVWXYZ"), kPsxScreenColumns,
           "SCR-1a: and anything longer stops at the column count");
}

}  // namespace

int main() {
  testTheMappedRuns();
  testLowerCaseIsUppercased();
  testUnmappedCharactersHaveNoGlyph();
  testTheBitOrderAndThePacking();
  testEveryOtherPixelIsPaper();
  testTheFifteenthRowIsWritten();
  testTheLineTruncatesRatherThanWraps();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("boot screen: all checks passed\n");
  return 0;
}
