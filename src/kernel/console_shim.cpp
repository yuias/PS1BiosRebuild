// The console installer's target-only call, kernel side.
//
// Implements docs/spec/23-console-and-init.md, CON-3.
//
// The mirror of src/boot/tty_rom_shim.cpp. That one is ROM code reaching a B-function;
// this is kernel code reaching an A-function, and the boundary bites in both directions.
// The reference has a thunk for each.

#include <psx/console.hpp>

#include <psx/hardware.inc>
#include <psx/serial.hpp>

extern "C" {

void psxVectorAddDummyTty() {
  // SYS-11b: A0(99h) by number, not by name. psxAddDummyTtyDevice is ROM-resident and
  // must stay there (SYS-10); this is kernel code, so no direct jump can encode it.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x99;
  __asm__ volatile("jalr %0"
                   :
                   : "r"(vector), "r"(number)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

void psxVectorAddSerialTty() {
  // SIO-12: the same route for A0(98h), which C0(1Bh)'s other selector installs.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x98;
  __asm__ volatile("jalr %0"
                   :
                   : "r"(vector), "r"(number)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

}  // extern "C"
