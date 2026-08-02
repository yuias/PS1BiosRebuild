// The controller pad's one target-only call.
//
// Implements docs/spec/41-controller-pad.md, PAD-9.
//
// Everything else the pad touches -- the port registers, I_STAT and I_MASK -- is
// CARD-9's shim, because it is the same port. What is left is `bzero`: it is A0(28h) and
// therefore ROM-resident (SYS-10), and psxInitPad is kernel-resident, so the call has to
// cross through the A0 vector (SYS-11).
//
// Going through the vector rather than jumping at the ROM address is also what the
// reference does, so a program that has replaced A0(28h) sees its own routine clear the
// pad buffers.

#include <psx/pad.hpp>

#include <psx/hardware.inc>

extern "C" {

void psxVectorBzero(void* dst, int32_t n) {
  register void* a0 __asm__("$4") = dst;
  register int32_t a1 __asm__("$5") = n;
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x28;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

}  // extern "C"
