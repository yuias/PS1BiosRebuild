#pragma once

// The console ring buffer: C0(15h), C0(17h), C0(18h), C0(19h).
//
// Implements docs/spec/26-console-ring.md.
//
// Nothing in the kernel uses these. They exist for a console driver to call -- the
// serial console's read is a ring pop and its input path is a ring push.
//
// Three things catch callers out:
//
//   * A full ring drops the character and says nothing (RING-4a), and an empty one
//     diagnoses and then pops anyway (RING-5a). Neither reports through a return value.
//   * psxCircPutc takes the character FIRST and psxCdevInput takes it second. The
//     reference disagrees with itself here and both orders are reproduced (RING-1).
//   * An XOFF stops input as well as output, so everything typed before the XON is
//     lost (RING-6b).

#include <psx/setjmp.hpp>

#include <stdint.h>

extern "C" {

// RING-2: the data area. The structure is 0x10C bytes on the target.
inline constexpr int32_t kPsxConsoleRingBytes = 0x100;

// RING-3: the flag word at +0x00.
enum PsxConsoleRingFlag : uint32_t {
  // Skip the line discipline entirely -- no XON/XOFF, no Ctrl-C. The serial console's
  // ioctl 0x7401 is what sets it.
  kPsxRingVerbatim = 0x01,
  // Stopped by an XOFF. Written only by psxCdevInput; the driver's transmit path spins
  // on it, and psxCdevInput itself drops input while it is set.
  kPsxRingStopped = 0x02,
  // RING-3a: unestablished. Read by psxCdevInput and set by nothing in either reference
  // image. Defined so a driver can match the reference and so nothing else claims it.
  kPsxRingAbortOnCtrlC = 0x04,
};

// RING-2: supplied by the driver, never by the kernel. The layout is an interface, in
// the same direction as PsxDevice's (DEV-3).
//
// RING-2a: both ends are native pointers into `data`, not indices and not
// PsxTargetAddr. Nothing round-trips one through 32 bits -- only this group and its
// driver ever read them -- so a host pointer costs a wider struct in tests/ and nothing
// else. Every bound is written as the end of `data` rather than as the reference's
// literal +0x10C, which is the same thing wherever a pointer is four bytes.
struct PsxConsoleRing {
  uint32_t flags;  // 0x00
  char* write;     // 0x04
  char* read;      // 0x08
  char data[kPsxConsoleRingBytes];  // 0x0C
};

static_assert(sizeof(char*) != 4 || sizeof(PsxConsoleRing) == 0x10C,
              "PsxConsoleRing must be 0x10C bytes on the target (RING-2)");

// C0(18h). Stores one character, or drops it when the ring is full (RING-4a).
// The character is the first argument, as putc's is (CHR-6).
void psxCircPutc(int32_t c, PsxConsoleRing* ring);

// C0(17h). Pops one character, 0..255 (RING-5b). On an empty ring this diagnoses and
// then pops anyway, leaving the ring 255 characters full (RING-5a).
int32_t psxCircGetc(PsxConsoleRing* ring);

// C0(15h). The line discipline: XON/XOFF, the Ctrl-C abort, and the store.
void psxCdevInput(PsxConsoleRing* ring, int32_t c);

// C0(19h). Prints the diagnostic and aborts. ABORT-3: it does NOT return, so everything
// after a call to it is unreachable -- which is why the file allocator has no full-table
// result and psxCircGetc cannot underflow.
[[noreturn]] void psxIoAbort(const char* a, const char* b);

// A0(B2h). ABORT-2: longjmp through the buffer below. Published, unlike RING-8a's
// deferral, because docs/analysis/31 reads it.
[[noreturn]] void psxIoAbortExit(int32_t code);

// ABORT-2a: the buffer both regions address as data. ABORT-4: kernelInit arms it, and
// ABORT-4a is why that setjmp cannot be wrapped in a helper.
extern PsxJmpBuf psxIoAbortBuf;

// -- Per-configuration ------------------------------------------------------------------

// ABORT-5: A0(B2h) is ROM-resident and psxIoAbort is kernel code, so the call goes
// through the A0 vector (SYS-11b). tests/ substitutes a host longjmp.
[[noreturn]] void psxVectorIoAbortExit(int32_t code);

// RING-7: when non-zero, an XOFF is ignored. Cleared with the console by C0(1Bh) and by
// psxFindDevice's not-found path, and set by nothing in either reference image, so the
// XOFF branch it guards is unreachable on a booted machine.
int32_t psxIgnoreFlowControl();
void psxSetIgnoreFlowControl(int32_t value);

}  // extern "C"
