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

// Fifteen rows of two bytes, most significant bit leftmost (FONT-1). This one lights the
// leftmost source pixel of row 0 and the rightmost of row 1 -- opposite corners of the
// cell, which SCR-6a keeps at opposite ends of output row 0.
const uint8_t kCell[30] = {
    0x80, 0x00,
    0x00, 0x01,
};

void testTheBitOrderAndThePacking() {
  uint32_t pixels[kCellWords] = {};
  psxScreenExpandGlyph(kCell, pixels);

  // The low half-word is the LEFT pixel, which is the order GP0(A0) reads them -- swap it
  // and every glyph draws one pixel over.
  expectEq(pixelAt(pixels, 0, 0), kPsxScreenInk, "SCR-6: bit 7 of the first byte is pixel 0");
  expectEq(pixelAt(pixels, 1, 0), kPsxScreenPaper, "SCR-6: and the next block is clear");

  // Source column 15 is bit 0 of the second byte, and it belongs to the last block.
  expectEq(pixelAt(pixels, kPsxScreenCellWidth - 1, 0), kPsxScreenInk,
           "SCR-6a: source column 15 reaches the last output column");
  expectEq(inkCount(pixels), 2, "SCR-6a: two bits in two blocks, two ink pixels out");
}

void testABlockIsTheUnionOfItsFourBits() {
  // SCR-6a: any one of the four lights the pixel. Each cell here sets exactly one bit of
  // the block at output (1, 1) -- source rows 2 and 3, columns 2 and 3.
  const uint8_t kCorners[4][2] = {{0x20, 0}, {0x10, 0}, {0x20, 1}, {0x10, 1}};
  for (const auto& corner : kCorners) {
    uint8_t cell[30] = {};
    cell[(2 + corner[1]) * 2] = corner[0];

    uint32_t pixels[kCellWords] = {};
    psxScreenExpandGlyph(cell, pixels);

    expectEq(pixelAt(pixels, 1, 1), kPsxScreenInk, "SCR-6a: one corner lights the block");
    expectEq(inkCount(pixels), 1, "SCR-6a: and lights nothing else");
  }
}

void testAWholeBlockIsStillOnePixel() {
  // The converse of the union, and the reason the count above is worth asserting: four
  // bits are one pixel, so the cell really does come out half the size in each direction.
  uint8_t cell[30] = {};
  cell[4] = 0x30;
  cell[6] = 0x30;

  uint32_t pixels[kCellWords] = {};
  psxScreenExpandGlyph(cell, pixels);

  expectEq(pixelAt(pixels, 1, 1), kPsxScreenInk, "SCR-6a: a full block is ink");
  expectEq(inkCount(pixels), 1, "SCR-6a: and it is one pixel, not four");
}

void testTheFifteenthRowIsWritten() {
  // FONT-3a squeezes a 16-row font into fifteen rows, so the last row is real data and
  // not padding. SCR-6a makes it the odd one out: it has no partner row, and pairing it
  // with a sixteenth would read off the end of the cell.
  uint8_t cell[30] = {};
  cell[28] = 0xFF;
  cell[29] = 0xFF;

  uint32_t pixels[kCellWords] = {};
  psxScreenExpandGlyph(cell, pixels);

  for (int32_t x = 0; x < kPsxScreenCellWidth; ++x) {
    expectEq(pixelAt(pixels, x, kPsxScreenCellHeight - 1), kPsxScreenInk,
             "SCR-6a: the unpaired fifteenth row fills the last output row");
  }
  expectEq(inkCount(pixels), kPsxScreenCellWidth, "SCR-6a: and reaches no other row");
}

// -- SCR-1a: the line measure ---------------------------------------------------------

void testTheLineTruncatesRatherThanWraps() {
  expectEq(psxScreenLineLength(""), 0, "SCR-1a: an empty line");
  expectEq(psxScreenLineLength("VER 0.1"), 7, "SCR-1a: a short line is its own length");
  expectEq(psxScreenLineLength("PS1BIOSREBUILD"), 14, "SCR-1a: and this one fits");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOPQRSTUVWXYZ"), 26,
           "SCR-1a: a line the old cell would have truncated now fits");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"), kPsxScreenColumns,
           "SCR-1a: exactly thirty-two is not truncated");
  expectEq(psxScreenLineLength("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"), kPsxScreenColumns,
           "SCR-1a: and anything longer stops at the column count");
}

}  // namespace

int main() {
  testTheMappedRuns();
  testLowerCaseIsUppercased();
  testUnmappedCharactersHaveNoGlyph();
  testTheBitOrderAndThePacking();
  testABlockIsTheUnionOfItsFourBits();
  testAWholeBlockIsStillOnePixel();
  testTheFifteenthRowIsWritten();
  testTheLineTruncatesRatherThanWraps();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("boot screen: all checks passed\n");
  return 0;
}
