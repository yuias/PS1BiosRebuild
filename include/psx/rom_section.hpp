#pragma once

// Placement attribute for ROM-resident code.
//
// A-functions execute in place from the BIOS ROM at 0xBFCxxxxx rather than from
// the relocated kernel image, which is why the A0 table needs installing at all.
// The link script gathers .text.rom into the ROM-resident output section.
//
// Expands to nothing off-target so that the same translation units compile
// natively for tests/.

#if defined(PSX_TARGET)
#define PSX_ROM_TEXT __attribute__((section(".text.rom")))
#else
#define PSX_ROM_TEXT
#endif
