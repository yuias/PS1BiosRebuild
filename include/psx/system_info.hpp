#pragma once

#include <psx/event.hpp>  // PsxTargetAddr

#include <stdint.h>

// A0(B4h) and the block it reports from.
//
// Implements docs/spec/51-system-info.md.

extern "C" {

// SINF-2: the identification block at 0xBFC00100, which BOOT-4 requires to exist and
// A0(B4h) turns into an interface. The offsets are the reference's, so a caller that
// knows the layout reads the same fields off ours.
//
// `url` is not part of that layout -- it is past the reference's 0x50 bytes and belongs
// to this project, which is why A0(B4h) does not report it.
struct PsxRomId {
  uint32_t date;       // +0x00 -- packed decimal YYYYMMDD (SINF-2b)
  uint32_t kind;       // +0x04 -- 3, reproduced without a reading (SINF-2c)
  char project[0x24];  // +0x08
  char board[0x24];    // +0x2C -- what index 2 hands out
  char url[0x34];      // +0x50 -- ours
};

extern const PsxRomId kPsxRomId;

// SINF-1. Fifteen indices; anything else answers 0, and so does every negative index,
// because the reference's bound check is unsigned.
uint32_t psxGetSystemInfo(uint32_t index);

// SINF-3, index 5. The RAM size in megabytes, which the boot writes to [0x60] on the cold
// path (SINF-4) and TAIL-14's SetMem rewrites. Behind an accessor because reading an
// absolute low-memory address is the one thing in this group a host cannot do.
uint32_t psxRamMegabytes();

// SINF-3, index 2. The target address of the board string, for the same reason.
PsxTargetAddr psxRomIdAddr(const void* field);

}  // extern "C"
