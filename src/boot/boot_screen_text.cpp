// The boot screen's portable half: the character map, the glyph expansion and the line
// measure.
//
// Implements docs/spec/49-boot-screen.md, SCR-1a, SCR-5 and SCR-6.
//
// Split out of src/boot/boot_screen.cpp for the reason CHAIN-7's family always gives:
// everything here is arithmetic over bytes, so tests/ can build it and check it against
// hand-written cells, while the GPU calls stay on the other side of the seam.
//
// SYS-11a: ROM-resident all the same, and it is not optional -- boot_screen.cpp `jal`s
// into this file, and a `jal` cannot cross between ROM and the relocated kernel. Putting
// it in src/lib/ builds and links and then fails checkimage, which is how this was found.
// src/boot/loader.cpp and src/boot/cdrom_fs.cpp are the same arrangement: ROM-resident,
// and named in tests/CMakeLists.txt so the host builds them too.

#include <psx/boot_screen.hpp>

#include <psx/font.hpp>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// FONT-2's non-kanji block holds the full-width forms. Only the runs this screen needs are
// named; SCR-5 says the rest is skipped rather than approximated.
constexpr int32_t kWideSpace = 0x8140;
constexpr int32_t kWideFullStop = 0x8144;
// SCR-7's dirty marker. Without it the one character that says "this image is not that
// commit" would be silently skipped, which is the failure the marker exists to prevent.
constexpr int32_t kWidePlus = 0x817B;
constexpr int32_t kWideHyphen = 0x817C;
constexpr int32_t kWideZero = 0x824F;
constexpr int32_t kWideCapitalA = 0x8260;

// FONT-1: two bytes to a row, the first holding the left eight pixels.
uint32_t rowBits(const uint8_t* cell, int32_t row) {
  return (static_cast<uint32_t>(cell[row * 2]) << 8) | static_cast<uint32_t>(cell[row * 2 + 1]);
}

// SCR-6a: one output row's 2x2 unions, as source bits -- each column's bit ORed with its
// right-hand neighbour's, so a reader still takes column c from bit 15 - c.
uint32_t foldedRow(const uint8_t* cell, int32_t row) {
  const int32_t upper = row * 2;
  const int32_t lower = upper + 1;
  // Fifteen rows is odd, so the last pair is a single row rather than one off the end.
  const uint32_t bits =
      rowBits(cell, upper) | (lower < kPsxGlyphRows ? rowBits(cell, lower) : 0u);
  return bits | (bits << 1);
}

}  // namespace

extern "C" {

int32_t psxScreenWideCode(int32_t c) {
  if (c >= 'a' && c <= 'z') {
    c = c - 'a' + 'A';
  }
  if (c == ' ') {
    return kWideSpace;
  }
  if (c == '.') {
    return kWideFullStop;
  }
  if (c == '+') {
    return kWidePlus;
  }
  if (c == '-') {
    return kWideHyphen;
  }
  if (c >= '0' && c <= '9') {
    return kWideZero + (c - '0');
  }
  if (c >= 'A' && c <= 'Z') {
    return kWideCapitalA + (c - 'A');
  }
  return -1;
}

void psxScreenExpandGlyph(const uint8_t* cell, uint32_t* out) {
  int32_t word = 0;
  for (int32_t row = 0; row < kPsxScreenCellHeight; ++row) {
    const uint32_t bits = foldedRow(cell, row);
    for (int32_t x = 0; x < kPsxScreenCellWidth; x += 2) {
      // The low half-word is the left pixel of the pair -- GP0(A0) takes them in that
      // order (GPU-5). Source column 2x is bit 15 - 2x, and foldedRow has already pulled
      // its right-hand neighbour into it.
      const uint16_t left =
          ((bits >> (15 - 2 * x)) & 1u) != 0 ? kPsxScreenInk : kPsxScreenPaper;
      const uint16_t right =
          ((bits >> (15 - 2 * (x + 1))) & 1u) != 0 ? kPsxScreenInk : kPsxScreenPaper;
      out[word] = (static_cast<uint32_t>(right) << 16) | static_cast<uint32_t>(left);
      ++word;
    }
  }
}

int32_t psxScreenLineLength(const char* text) {
  int32_t n = 0;
  while (text[n] != '\0' && n < kPsxScreenColumns) {
    ++n;
  }
  return n;
}

}  // extern "C"
