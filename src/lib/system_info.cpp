// A0(B4h), and the identification block it reports from.
//
// Implements docs/spec/51-system-info.md, SINF-1 through SINF-3a.
//
// An A-function, so ROM-resident. The two things a host cannot do -- read [0x60] and take
// a target address -- are behind psxRamMegabytes and psxRomIdAddr, so everything here is
// host-tested.

#include <psx/system_info.hpp>

#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// SINF-3a. Eleven of the fifteen indices answer from here; indices 0, 1, 2 and 5 take
// their own arms and their entries are never read, exactly as in the reference.
//
// What the values mean is unestablished -- identical in every reference image that has
// the function, and read by nothing in any of them. Reproduced as data because a caller
// may read them and there is no reading of the intent to be faithful to instead.
//
// int16_t because the reference loads them with `lh`. Every value is positive, so the
// sign extension is not observable; the width is kept anyway.
constexpr int16_t kConstants[] = {
    0,      // 0 -- unused, index 0 reads the block
    0,      // 1 -- unused
    0,      // 2 -- unused
    0,      // 3
    0,      // 4
    0,      // 5 -- unused, index 5 reads [0x60]
    0,      // 6
    0x400,  // 7
    0,      // 8
    0x200,  // 9
    0,      // 0Ah
    0,      // 0Bh
    1,      // 0Ch
    1,      // 0Dh
    1,      // 0Eh
};

constexpr uint32_t kIndexCount = sizeof(kConstants) / sizeof(kConstants[0]);
static_assert(kIndexCount == 0x0F, "SINF-1: the reference's bound is fifteen");

}  // namespace

extern "C" {

// SINF-2. The date and the strings are this project's (SINF-2a, SINF-2b); the layout and
// `kind` are the reference's, because a caller reads them by offset.
PSX_ROM_ID const PsxRomId kPsxRomId = {
    0x20260828,
    3,
    "PS1BiosRebuild",
    "PSX (SCPH series) R3000A",
    "https://github.com/ru4nm31/PS1BiosRebuild",
};

uint32_t psxGetSystemInfo(uint32_t index) {
  // Unsigned, so a negative index arrives here as a very large one and is refused by the
  // same compare -- which is the reference's `sltiu` and not an accident of it.
  if (index >= kIndexCount) {
    return 0;
  }
  switch (index) {
    case 0:
    case 1:
      // The reference indexes the block rather than listing the two words, and so does
      // this: keeping the arithmetic is what stops the layout and the answers drifting
      // apart if a field is ever added before them.
      return reinterpret_cast<const uint32_t*>(&kPsxRomId)[index];
    case 2:
      return psxRomIdAddr(kPsxRomId.board);
    case 5:
      // Megabytes to kilobytes. The reference shifts whatever is in [0x60], so a SetMem(8)
      // is visible here and a word never written is visible as nonsense -- which is why
      // SINF-4 makes the boot write it.
      return psxRamMegabytes() << 10;
    default:
      return static_cast<uint32_t>(kConstants[index]);
  }
}

}  // extern "C"
