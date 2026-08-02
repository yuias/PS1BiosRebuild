// The Shift-JIS font's one target-only call.
//
// Implements docs/spec/45-shift-jis-font.md, FONT-5.
//
// Kernel-resident, like the two entry points it serves. Taking the address of a ROM symbol
// is a lui/addiu pair rather than a jump, so SYS-11 does not apply -- what the kernel may
// not do is `jal` into ROM, and it does not need to.

#include <psx/font.hpp>

extern "C" {

// src/boot/font_data.S. Declared as arrays so the linker resolves their addresses; nothing
// here reads through them.
extern const uint8_t kPsxFontNonKanjiBlock[];
extern const uint8_t kPsxFontKanjiBlock[];

int32_t psxFontBlockBase(int32_t block) {
  const uint8_t* base =
      block == kPsxFontKanji ? kPsxFontKanjiBlock : kPsxFontNonKanjiBlock;
  return static_cast<int32_t>(reinterpret_cast<uintptr_t>(base));
}

}  // extern "C"
