// The dummy console's target-only calls, ROM side.
//
// Implements docs/spec/23-console-and-init.md, CON-3 and CON-9.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/tty_device.cpp calls into this, and
// a `jal` cannot cross between ROM and the relocated kernel -- putting these in a kernel
// shim would reintroduce exactly the fault SYS-11 exists to catch.

#include <psx/console.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" {

void psxRomAddDevice(const PsxDevice* device) {
  // CON-3: AddDevice is B0(47h) in the relocated kernel and this is ROM. The reference
  // answers with a thunk at 0xBFC0D9F0 -- `addiu $10, 0xB0; jr $10; addiu $9, 0x47` --
  // and this is the same route through the same vector (SYS-11b).
  //
  // $t0 and $t1 are the dispatcher's scratch (SYS-4); $a0 carries the descriptor.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x47;
  register const PsxDevice* a0 __asm__("$4") = device;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
}

PsxTargetAddr psxDeviceTextAddr(const char* text) {
  return reinterpret_cast<PsxTargetAddr>(text);
}

PsxTargetAddr psxDeviceOpAddr(int32_t (*op)()) {
  return reinterpret_cast<PsxTargetAddr>(op);
}

PsxTargetAddr psxDeviceEntryAddr(const void* entry) {
  return reinterpret_cast<PsxTargetAddr>(entry);
}

void psxRomPutchar(int32_t c) {
  // PRN-11: printf is ROM-resident and psxPutchar is B0(3Dh) in the relocated kernel, so
  // a direct call cannot be encoded (SYS-11). The reference answers with a thunk at
  // 0xBFC0D880 -- `addiu $10, 0xB0; jr $10; addiu $9, 0x3D` -- and this is the same
  // route through the same vector (SYS-11b).
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x3D;
  register int32_t a0 __asm__("$4") = c;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
}

}  // extern "C"
