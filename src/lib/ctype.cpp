// Character classification, A0(0Ah), A0(25h) and A0(26h).
//
// Implements docs/spec/05-numeric-conversion.md, CVT-2 through CVT-4.

#include <psx/ctype.hpp>

#include <psx/rom_section.hpp>

// SYS-11a: this whole file is ROM-resident, helpers included.
PSX_ROM_UNIT

namespace psx {
namespace {

// The table is generated from the classification rules at compile time rather than
// transcribed from the reference. The rules were checked to reproduce all 128 ASCII
// entries of the reference table exactly; see docs/analysis/07-numeric-conversion.md.
//
// Index 1 + c, so kCtype[0] is the EOF slot.
constexpr int kCtypeSize = 1 + 0x100;

constexpr uint8_t classify(int c) {
  if (c >= 0x30 && c <= 0x39) {
    return kCtypeDigit;
  }
  if (c >= 0x41 && c <= 0x46) {
    return kCtypeUpper | kCtypeHexDigit;
  }
  if (c >= 0x47 && c <= 0x5A) {
    return kCtypeUpper;
  }
  if (c >= 0x61 && c <= 0x66) {
    return kCtypeLower | kCtypeHexDigit;
  }
  if (c >= 0x67 && c <= 0x7A) {
    return kCtypeLower;
  }
  // The space character carries punct as well as space, matching the reference.
  // BSD pairs space with a separate "blank" bit instead.
  if (c == 0x20) {
    return kCtypeSpace | kCtypePunct;
  }
  if (c >= 0x09 && c <= 0x0D) {
    return kCtypeSpace;
  }
  if (c <= 0x08 || (c >= 0x0E && c <= 0x1F) || c == 0x7F) {
    return kCtypeControl;
  }
  if ((c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) ||
      (c >= 0x5B && c <= 0x60) || (c >= 0x7B && c <= 0x7E)) {
    return kCtypePunct;
  }
  // CVT-2a: 0x80..0xFF classify as nothing. Deliberate deviation.
  return 0;
}

constexpr auto kCtype = [] {
  struct Table {
    uint8_t entries[kCtypeSize];
  } table{};
  table.entries[0] = 0;  // EOF
  for (int c = 0; c <= 0xFF; ++c) {
    table.entries[1 + c] = classify(c);
  }
  return table;
}();

// Narrow to signed char the way the reference's `sll 24; sra 24` pair does.
constexpr int32_t narrow(int32_t c) {
  return static_cast<int32_t>(static_cast<signed char>(c & 0xFF));
}

}  // namespace

uint8_t ctypeFlags(int32_t c) {
  if (c < -1 || c > 0xFF) {
    return 0;
  }
  return kCtype.entries[1 + c];
}

}  // namespace psx

extern "C" {

int32_t psxToupper(int32_t c) {
  const int32_t narrowed = psx::narrow(c);
  if ((psx::ctypeFlags(narrowed & 0xFF) & psx::kCtypeLower) != 0) {
    return psx::narrow((narrowed & 0xFF) - 0x20);
  }
  return narrowed;
}

int32_t psxTolower(int32_t c) {
  const int32_t narrowed = psx::narrow(c);
  if ((psx::ctypeFlags(narrowed & 0xFF) & psx::kCtypeUpper) != 0) {
    return psx::narrow((narrowed & 0xFF) + 0x20);
  }
  return narrowed;
}

int32_t psxTodigit(int32_t c) {
  const int32_t narrowed = psx::narrow(c);
  const uint8_t flags = psx::ctypeFlags(narrowed & 0xFF);

  if ((flags & psx::kCtypeDigit) != 0) {
    return narrowed - 0x30;
  }
  if ((flags & (psx::kCtypeUpper | psx::kCtypeLower)) != 0) {
    // 0x57 == 87, so 'a' (97) maps to 10 and 'z' to 35.
    return psxTolower(narrowed) - 0x57;
  }
  // CVT-3: exactly this value. The parsers depend on it exceeding every base.
  return 9999999;
}

}  // extern "C"
