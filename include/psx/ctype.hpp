#pragma once

// Character classification, A0(0Ah), A0(25h) and A0(26h).
//
// Implements docs/spec/05-numeric-conversion.md, CVT-2 through CVT-4.
//
// One table backs these three functions and the three numeric parsers in
// <psx/convert.hpp>. Its layout puts the entry for character c at index 1 + c so
// that EOF (-1) has a slot of its own, the same arrangement BSD's _ctype_ uses.

#include <stdint.h>

namespace psx {

// Flag bits, established from the code that tests them rather than assumed.
enum CtypeFlag : uint8_t {
  kCtypeUpper = 0x01,
  kCtypeLower = 0x02,
  kCtypeDigit = 0x04,
  kCtypeSpace = 0x08,
  kCtypePunct = 0x10,
  kCtypeControl = 0x20,
  kCtypeHexDigit = 0x40,
};

// Classification for c, which may be -1 (EOF) or 0..0xFF.
//
// Returns 0 for 0x80..0xFF. The reference has non-zero, self-contradictory entries
// there whose purpose is unestablished; see CVT-2a for why we do not reproduce them.
uint8_t ctypeFlags(int32_t c);

}  // namespace psx

extern "C" {

// Digit value of c: 0..9 for digits, 10..35 for letters of either case, and exactly
// 9999999 for anything else.
//
// The sentinel is load-bearing. The parsers test `todigit(c) < base` as an unsigned
// comparison, so it has to exceed every legal base.
int32_t psxTodigit(int32_t c);

// Case conversion. Both narrow to signed char, so a high byte comes back negative:
// psxTolower(0xE1) is -31, not 225.
int32_t psxToupper(int32_t c);
int32_t psxTolower(int32_t c);

}  // extern "C"
