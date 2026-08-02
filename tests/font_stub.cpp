// Host-side substitute for the font's one target-only call (FONT-5).

#include <psx/font.hpp>

// FONT-5: on the target these are ROM symbols. Here they are two numbers a test can
// recognise, chosen so an address computed from either says which block it came from.
extern "C" int32_t psxFontBlockBase(int32_t block) {
  return block == kPsxFontKanji ? 0x20000000 : 0x10000000;
}
