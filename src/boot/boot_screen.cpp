// The boot screen: what the machine shows while the shell waits for a disc.
//
// Implements docs/spec/49-boot-screen.md, from docs/analysis/64-display-init-and-the-rect-fill.md.
//
// SYS-11a: ROM-resident. psxBootShell calls it and it calls the GPU's nine A-functions,
// so the whole path is on one side of the region boundary. The one crossing is the glyph
// lookup, which is a B-function and goes through the vector (SCR-4).
//
// Everything portable -- the character map, the glyph expansion, the line measure -- is in
// src/lib/boot_screen_text.cpp so that tests/ can build it.

#include <psx/boot_screen.hpp>

#include <psx/font.hpp>
#include <psx/gpu.hpp>
#include <psx/rom_section.hpp>
#include <psx_build_stamp.h>

PSX_ROM_UNIT

namespace {

// SCR-2: 56 §8's display init, which docs/analysis/64 §3 establishes is one of the two the
// reference's dead region holds rather than "the" reference setup. GP1(08) is sent once
// (SCR-2) and the settle stores are not reproduced.
constexpr uint32_t kGp1Init[] = {
    0x00000000,  // GP1(00) reset
    0x03000000,  // GP1(03) display enable
    0x06C60260,  // GP1(06) horizontal display range -- 256 wide
    0x07040010,  // GP1(07) vertical display range -- 240 lines
};

constexpr uint32_t kGp0Init[] = {
    0xE1000400,  // GP0(E1) draw mode
    0xE3000000,  // GP0(E3) drawing area top-left
    0xE407FFFF,  // GP0(E4) drawing area bottom-right -- the whole framebuffer
    0xE5000000,  // GP0(E5) drawing offset
};

constexpr uint32_t kGp1DisplayMode = 0x08000000;  // 256x240, NTSC, 15-bit, no interlace

// SCR-3: the framebuffer's four quadrants, in 64 §2's order.
constexpr int32_t kQuadOrigin[4][2] = {{0, 0}, {0, 0x100}, {0x200, 0}, {0x200, 0x100}};

// One more than the quadrant in each direction. The rasteriser excludes the far edges, so
// exact-size quads leave a one-pixel seam between them (64 §2).
constexpr int32_t kQuadWidth = 0x201;
constexpr int32_t kQuadHeight = 0x101;

// GP0(28): opaque flat-shaded four-point polygon. The colour is BGR in the low 24 bits,
// and this one is SCR-6's paper so the field and the glyph background match.
constexpr uint32_t kClearCommand = 0x28000000u | 0x00200000u;

// Where the text starts, in pixels. Left of centre and a little down from the top; there
// is nothing else on the screen to align to.
constexpr int32_t kTextLeft = 16;
constexpr int32_t kTextTop = 48;
constexpr int32_t kLineStep = kPsxScreenCellHeight + 3;

void sendQuad(int32_t x, int32_t y) {
  const uint32_t packet[5] = {
      kClearCommand,
      static_cast<uint32_t>((y << 16) | x),
      static_cast<uint32_t>((y << 16) | (x + kQuadWidth)),
      static_cast<uint32_t>(((y + kQuadHeight) << 16) | x),
      static_cast<uint32_t>(((y + kQuadHeight) << 16) | (x + kQuadWidth)),
  };
  (void)psxGpuCommandWords(packet, 5);
}

void drawLine(int32_t y, const char* text) {
  // SCR-8: on the stack. This file is ROM-resident but its .bss is not -- it lands in the
  // kernel's, under the boundary bios.ld asserts -- and a static pixel buffer breaks the
  // link.
  uint32_t pixels[kPsxScreenCellWidth * kPsxScreenCellHeight / 2];

  const int32_t length = psxScreenLineLength(text);
  int32_t x = kTextLeft;
  for (int32_t i = 0; i < length; ++i) {
    const int32_t code = psxScreenWideCode(static_cast<uint8_t>(text[i]));
    if (code >= 0) {
      const int32_t address = psxRomSjisGlyphAddress(code);
      if (address != -1) {
        psxScreenExpandGlyph(reinterpret_cast<const uint8_t*>(address), pixels);
        (void)psxGpuWriteRect(x, y, kPsxScreenCellWidth, kPsxScreenCellHeight, pixels);
      }
    }
    // An unmapped character still spends its cell, so text stays in its columns.
    x += kPsxScreenCellWidth;
  }
}

}  // namespace

extern "C" {

void psxBootScreen() {
  for (uint32_t cmd : kGp1Init) {
    psxGpuControl(cmd);
  }
  for (uint32_t cmd : kGp0Init) {
    (void)psxGpuCommand(cmd);
  }
  psxGpuControl(kGp1DisplayMode);

  // SCR-3: after the init, and it has to be. GP0(28) is a drawing command, so it is
  // clipped to the drawing area GP0(E4) just set; GP0(A0), which the glyphs go through, is
  // a transfer and honours neither area nor offset (64 §1).
  for (const auto& origin : kQuadOrigin) {
    sendQuad(origin[0], origin[1]);
  }

  drawLine(kTextTop, "PS1BIOSREBUILD");
  drawLine(kTextTop + kLineStep, "VER 0.1");
  drawLine(kTextTop + 2 * kLineStep, "BUILD " PSX_BUILD_STAMP);
}

}  // extern "C"
