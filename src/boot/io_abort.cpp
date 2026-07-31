// The I/O abort exit: A0(B2h).
//
// Implements docs/spec/28-io-abort.md, ABORT-1 and ABORT-2.
//
// SYS-11a: ROM-resident. It is an A-function, and psxLongjmp is another one (JMP-1), so
// the two have to stay in ROM together for the call between them to encode.

#include <psx/console_ring.hpp>

#include <psx/rom_section.hpp>
#include <psx/setjmp.hpp>

PSX_ROM_UNIT

extern "C" {

// ABORT-2a: a global rather than an accessor. A0(B2h) is in ROM and whatever arms the
// buffer is in the kernel, and SYS-11 forbids the call between them but not the load --
// a 32-bit address in a register crosses a boundary a `jal` cannot. The reference keeps
// its at a fixed address for the same reason.
PsxJmpBuf psxIoAbortBuf;

void psxIoAbortExit(int32_t code) {
  // ABORT-2b: unvalidated, as JMP-3 already has psxLongjmp be. An unarmed buffer sends
  // this to address 0; ABORT-4 is what keeps that unreachable, not a check here.
  psxLongjmp(psxIoAbortBuf, code);
}

}  // extern "C"
