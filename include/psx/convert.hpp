#pragma once

// Numeric conversion, A0(0Ch)-A0(12h).
//
// Implements docs/spec/05-numeric-conversion.md, CVT-5 through CVT-9.
//
// These parsers are substantially non-standard. The differences that matter:
//
//   * A run of '-' is accepted and each one toggles the sign, so "--5" is +5.
//   * A base outside 2..36 becomes 10. Base 0 is not "auto-detect".
//   * Prefixes override the base argument: "0b" selects binary, "0x" hex, and a
//     leading 'o'/'O' octal. A bare leading '0' does NOT mean octal.
//   * Overflow wraps silently; there is no clamping and no error reporting.
//   * endptr is written unconditionally, so it must not be null.
//   * atoi is not strtol-with-base-10: it lacks the 'o' octal form.

#include <stdint.h>

extern "C" {

// |n|, wrapping rather than trapping, so psxAbs(INT32_MIN) is INT32_MIN.
// psxLabs is the same function; the reference has byte-identical bodies.
int32_t psxAbs(int32_t n);
int32_t psxLabs(int32_t n);

// Parses a signed value. Returns 0 with endptr untouched when s is null.
// endptr must not be null. When no digits are consumed it points after any white
// space, sign and prefix -- it does not rewind to s the way C's strtol does.
int32_t psxStrtol(const char* s, char** endptr, int32_t base);

// As psxStrtol without sign handling.
uint32_t psxStrtoul(const char* s, char** endptr, int32_t base);

// Base 10, no 'o'/'O' octal form. psxAtol forwards to psxAtoi.
int32_t psxAtoi(const char* s);
int32_t psxAtol(const char* s);

// Parses base 10, stores the value through out, and returns the end pointer.
// out is written unconditionally and must not be null.
char* psxAtob(const char* s, int32_t* out);

}  // extern "C"
