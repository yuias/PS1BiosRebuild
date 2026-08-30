#pragma once

#include <stdint.h>

// The boot screen: docs/spec/49-boot-screen.md.
//
// Three lines drawn once into VRAM before the shell's wait begins (SHELL-1), so that a
// machine holding at POST 7 for a disc is distinguishable from one that has died.
//
// Nothing here reproduces anything: the reference's screen is a program and its artwork,
// which docs/clean-room-policy.md rule 3 forbids. What is borrowed is a display init and
// a framebuffer clear, both out of code the reference never executes (docs/analysis/64).

extern "C" {

// SCR-8. Called by psxBootShell before it starts polling the drive.
void psxBootScreen();

// -- SCR-1a, SCR-5, SCR-6: the pure parts, which tests/ builds ------------------------

// SCR-6a: the cell this screen draws, in pixels -- half FONT-1's 16 by 15 in each
// direction. The source cell stays FONT-1's; only what reaches the GPU is reduced.
inline constexpr int32_t kPsxScreenCellWidth = 8;
inline constexpr int32_t kPsxScreenCellHeight = 8;

// SCR-1a: 256 pixels wide over an 8-pixel cell.
inline constexpr int32_t kPsxScreenColumns = 32;

// SCR-6: RGB555, and both are ours.
inline constexpr uint16_t kPsxScreenInk = 0x7FFF;
inline constexpr uint16_t kPsxScreenPaper = 0x1000;

// SCR-5: an ASCII character to the Shift-JIS code of its full-width twin, or -1 when the
// map has no glyph for it. Lower case is uppercased on the way.
int32_t psxScreenWideCode(int32_t c);

// SCR-6, SCR-6a: 30 bytes of 1bpp cell into 32 words of RGB555 pixel pairs. `cell` is
// fifteen rows of two bytes, most significant bit leftmost; each 2x2 block of it becomes
// one pixel, ink if any of the four bits is set. `out` receives
// kPsxScreenCellWidth * kPsxScreenCellHeight / 2 words, low half-word first.
void psxScreenExpandGlyph(const uint8_t* cell, uint32_t* out);

// SCR-4's seam: B0(51h) through the vector. A Shift-JIS code to the address of its glyph,
// or -1 when the map has none. Declared here rather than in <psx/font.hpp> because it is
// this group's crossing, not the font's.
int32_t psxRomSjisGlyphAddress(int32_t code);

// SCR-1a: how many characters of `text` fit on one line. Never more than
// kPsxScreenColumns, and it does not look for a word boundary -- it truncates.
int32_t psxScreenLineLength(const char* text);

}  // extern "C"
