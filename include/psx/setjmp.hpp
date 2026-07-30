#pragma once

// Non-local jumps, A0(13h) and A0(14h).
//
// Implements docs/spec/08-setjmp-longjmp.md.
//
// Two differences from standard C that will surprise a caller:
//
//   * longjmp(buf, 0) returns 0, not 1. `if (psxSetjmp(b))` therefore does NOT
//     detect a jump that passed zero.
//   * COP0 Status is not saved, so the interrupt mask does not unwind. A longjmp out
//     of a region that disabled interrupts leaves them disabled.

// PSX_JMPBUF_WORDS lives in hardware.inc so that src/lib/setjmp.S can assert against
// it -- assembly cannot include this header.
#include <psx/hardware.inc>

#include <stdint.h>

extern "C" {

using PsxJmpBuf = uint32_t[PSX_JMPBUF_WORDS];

// Returns 0 when called directly, or the value passed to psxLongjmp when arrived at
// through one. Does not validate buf.
int32_t psxSetjmp(PsxJmpBuf buf);

// Restores buf and returns value from the corresponding psxSetjmp. value is returned
// verbatim, including 0.
[[noreturn]] void psxLongjmp(PsxJmpBuf buf, int32_t value);

}  // extern "C"
