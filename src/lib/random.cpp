// Pseudo-random numbers, A0(2Fh) and A0(30h).
//
// Implements docs/spec/06-heap-and-random.md, RAND-1.

#include <psx/random.hpp>

#include <psx/rom_section.hpp>

// SYS-11a: this whole file is ROM-resident, helpers included.
PSX_ROM_UNIT

namespace {

constexpr uint32_t kMultiplier = 0x41C64E6D;  // 1103515245
constexpr uint32_t kIncrement = 0x3039;       // 12345

// The reference keeps this at 0xA0009010 and never initialises it, so its first value
// after a cold boot is whatever the boot path left there. Zero is at least
// deterministic; RAND-1 does not specify the power-on value.
uint32_t g_seed = 0;

}  // namespace

extern "C" {

int32_t psxRand() {
  g_seed = g_seed * kMultiplier + kIncrement;
  // Bits 16..30: the low bits of an LCG with a power-of-two modulus have short
  // periods, which is why the middle of the word is used.
  return static_cast<int32_t>((g_seed >> 16) & 0x7FFF);
}

void psxSrand(uint32_t seed) { g_seed = seed; }

}  // extern "C"
