#pragma once

// printf: A0(3Fh).
//
// Implements docs/spec/25-printf.md.
//
// Three things catch callers out:
//
//   * There is no floating point. %f prints "f" -- unrecognised specs emit themselves,
//     which is also how %% works (PRN-2a).
//   * The precision counts the sign: %.5d of -42 is "-0042", five characters, not the
//     six C would give (PRN-6b).
//   * %hx of (short)-1 is "ffffffff". The h modifier sign-extends before the conversion
//     treats the value as unsigned (PRN-5a).

#include <stdarg.h>
#include <stdint.h>

extern "C" {

// A0(3Fh). Returns the number of characters the fields accounted for (PRN-6c).
int32_t psxPrintf(const char* fmt, ...);

// The engine. PRN-3: `fd` is ignored -- every character goes through psxPutchar, which
// writes to descriptor 1. Kept because the reference has it and removing it would be a
// guess about callers that have not been read.
int32_t psxVprintf(int32_t fd, const char* fmt, va_list args);

// PRN-11a: printf as reached from the relocated kernel. A tail jump through the A0
// vector, in assembly, because a C wrapper cannot forward varargs it cannot count.
// Defined in src/kernel/printf_thunk.S; tests/ substitutes a direct forward.
int32_t psxKernelPrintf(const char* fmt, ...);

}  // extern "C"
