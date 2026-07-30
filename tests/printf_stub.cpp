// Host-side definition of printf's kernel-side entry point (PRN-11a).
//
// On the target psxKernelPrintf is a tail jump through the A0 vector, in assembly,
// because printf is ROM-resident and its kernel-side callers are not, and because a C
// wrapper cannot forward varargs it cannot count. Neither constraint exists here.
//
// Its own translation unit rather than part of console_stub.cpp: src/lib/device.cpp and
// src/lib/file.cpp both call it for their diagnostics, so every test that reaches either
// needs this and most of them have no console.

#include <psx/printf.hpp>
#include <psx/stdio.hpp>

#include <stdarg.h>

// PRN-11: on the target this is a B0 vector call, because printf is ROM-resident and
// psxPutchar is a B-function. No boundary here.
extern "C" void psxRomPutchar(int32_t c) { psxPutchar(c); }

extern "C" int32_t psxKernelPrintf(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  const int32_t n = psxVprintf(1, fmt, args);
  va_end(args);
  return n;
}
