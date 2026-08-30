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

// -- SCR-6, SCR-6a: the expansion -----------------------------------------------------

constexpr int32_t kWordsPerRow = kPsxScreenCellWidth / 2;
constexpr int32_t kCellWords = kPsxScreenCellWidth * kPsxScreenCellHeight / 2;

// The pixel at (x, y) of an expanded cell, out of its half of its word.
uint32_t pixelAt(const uint32_t* pixels, int32_t x, int32_t y) {
  const uint32_t word = pixels[y * kWordsPerRow + x / 2];
  return (x % 2 == 0) ? (word & 0xFFFF) : (word >> 16);
}

int32_t inkCount(const uint32_t* pixels) {
  int32_t ink = 0;
  for (int32_t i = 0; i < kCellWords; ++i) {
    ink += ((pixels[i] & 0xFFFF) == kPsxScreenInk) ? 1 : 0;
    ink += ((pixels[i] >> 16) == kPsxScreenInk) ? 1 : 0;
  }
  return ink;
}

// Set one source pixel of a FONT-1 cell: fifteen rows of two bytes, MSB leftmost.
void setBit(uint8_t* cell, int32_t column, int32_t row) {
  cell[row * 2 + column / 8] |= static_cast<uint8_t>(0x80u >> (column % 8));
}

void testTheBitOrderAndThePacking() {
  // The ink box's top-left, and the top-right of the row below it.
  uint8_t cell[30] = {};
  setBit(cell, kPsxGlyphInkLeft, kPsxGlyphInkTop);
  setBit(cell, kPsxGlyphInkLeft + kPsxScreenCellWidth - 1, kPsxGlyphInkTop + 1);

  uint32_t pixels[kCellWords] = {};
  psxScreenExpandGlyph(cell, pixels);

  // The low half-word is the LEFT pixel, which is the order GP0(A0) reads them -- swap it
  // and every glyph draws one pixel over.
  expectEq(pixelAt(pixels, 0, 0), kPsxScreenInk, "SCR-6: the ink box's first column");
  expectEq(pixelAt(pixels, 1, 0), kPsxScreenPaper, "SCR-6: and the pixel beside it");
  expectEq(pixelAt(pixels, kPsxScreenCellWidth - 1, 1), kPsxScreenInk,
           "SCR-6: the box's last column, on the next row");
  expectEq(inkCount(pixels), 2, "SCR-6: two bits in, two ink pixels out");
}

void testTheMarginIsNotDrawn() {
  // SCR-6a: FONT-3a leaves a blank margin around the glyph, and the screen skips it. A
  // cell with ink ONLY in the margin must come out empty -- an expansion that read the
  // whole cell would draw all of this.
  uint8_t cell[30] = {};
  for (int32_t column = 0; column < kPsxGlyphColumns; ++column) {
    setBit(cell, column, 0);
    setBit(cell, column, kPsxGlyphRows - 1);
  }
  for (int32_t row = 0; row < kPsxGlyphRows; ++row) {
    setBit(cell, kPsxGlyphInkLeft - 1, row);
    setBit(cell, kPsxGlyphInkLeft + kPsxScreenCellWidth, row);
  }

  uint32_t pixels[kCellWords] = {};
  psxScreenExpandGlyph(cell, pixels);

  expectEq(inkCount(pixels), 0, "SCR-6a: nothing outside the ink box reaches the screen");
}

void testTheLastInkRowIsWritten() {
  // The bottom row of the ink box is real data, and the row below it is FONT-3a's margin.
  // An expansion that stopped one row early would leave the cell's last words holding
  // whatever the stack had.
  uint8_t cell[30] = {};
  for (int32_t column = 0; column < kPsxScreenCellWidth; ++column) {
    setBit(cell, kPsxGlyphInkLeft + column, kPsxGlyphInkTop + kPsxScreenCellHeight - 1);
  }

  uint32_t pixels[kCellWords] = {};
  psxScreenExpandGlyph(cell, pixels);

  for (int32_t x = 0; x < kPsxScreenCellWidth; ++x) {
    expectEq(pixelAt(pixels, x, kPsxScreenCellHeight - 1), kPsxScreenInk,
             "SCR-6a: the ink box's last row reaches the last output row");
  }
  expectEq(inkCount(pixels), kPsxScreenCellWidth, "SCR-6a: and reaches no other row");
}

// -- SCR-1a: the line measure ---------------------------------------------------------

void testTheLineTruncatesRatherThanWraps() {
  expectEq(psxScreenLineLength(""), 0, "SCR-1a: an empty line");
  expectEq(psxScreenLineLength("VER 0.1"), 7, "SCR-1a: a short line is its own length");
  expectEq(psxScreenLineLength("PS1BIOSREBUILD"), 14, "SCR-1a: and this one fits");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOPQRSTU"), kPsxScreenColumns,
           "SCR-1a: exactly twenty-one is not truncated");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOPQRSTUVWXYZ"), kPsxScreenColumns,
           "SCR-1a: and anything longer stops at the column count");
}

}  // namespace

int main() {
  testTheMappedRuns();
  testLowerCaseIsUppercased();
  testUnmappedCharactersHaveNoGlyph();
  testTheBitOrderAndThePacking();
  testTheMarginIsNotDrawn();
  testTheLastInkRowIsWritten();
  testTheLineTruncatesRatherThanWraps();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("boot screen: all checks passed\n");
  return 0;
}
