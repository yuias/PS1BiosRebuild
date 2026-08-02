// The console installer's target-only call, kernel side.
//
// Implements docs/spec/23-console-and-init.md, CON-3.
//
// The mirror of src/boot/tty_rom_shim.cpp. That one is ROM code reaching a B-function;
// this is kernel code reaching an A-function, and the boundary bites in both directions.
// The reference has a thunk for each.

#include <psx/console.hpp>

#include <psx/card.hpp>
#include <psx/console_ring.hpp>
#include <psx/hardware.inc>
#include <psx/serial.hpp>

extern "C" {

void psxVectorAddDummyTty() {
  // SYS-11b: A0(99h) by number, not by name. psxAddDummyTtyDevice is ROM-resident and
  // must stay there (SYS-10); this is kernel code, so no direct jump can encode it.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x99;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

[[noreturn]] void psxVectorIoAbortExit(int32_t code) {
  // ABORT-5: A0(B2h) is ROM-resident and psxIoAbort is kernel code. A helper is fine
  // here, unlike ABORT-4a's setjmp, because longjmp does not care whose frame calls it.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0xB2;
  register int32_t a0 __asm__("$4") = code;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  __builtin_unreachable();
}

void psxVectorAddSerialTty() {
  // SIO-12: the same route for A0(98h), which C0(1Bh)'s other selector installs.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x98;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

void psxVectorAddCdRomDevice() {
  // STD-5: A0(96h), the other half of the pair C0(12h) ends with. A0(97h) already has a
  // helper of its own in src/kernel/card_shim.cpp.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x96;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

void psxVectorResetCardFindMode() {
  // STD-4. Not a vector crossing -- C0(1Ah) is kernel code like this is, so this is a
  // plain call. It lives here for the link reason src/lib/console.cpp records.
  psxSetCardFindMode(0);
}

void psxVectorSystemError3A(int32_t code) {
  // STD-7a: A0(3Ah). In the reference this never returns -- its table entry is the thunk
  // that calls A0(3Ah) (HEAP-9) -- so psxExit's own return is dead code there and live
  // here.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x3A;
  register int32_t a0 __asm__("$4") = code;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
}

}  // extern "C"
