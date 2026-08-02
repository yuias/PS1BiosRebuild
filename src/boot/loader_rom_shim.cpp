// The program loader's target-only calls.
//
// Implements docs/spec/43-program-loader.md, LOAD-1a.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/loader.cpp calls into this and a
// `jal` cannot cross between ROM and the relocated kernel.
//
// The reference reaches open, read and close through four sixteen-byte thunks at
// 0xBFC0D880 for exactly this reason. Going through the vector rather than calling by
// name is also the behaviour: a program that has replaced B0(34h) sees its own `read`
// load the next program.

#include <psx/loader.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" {

int32_t psxVectorOpen(const char* name, int32_t mode) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x32;
  register const char* a0 __asm__("$4") = name;
  register int32_t a1 __asm__("$5") = mode;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24",
                     "$25", "$31", "memory");
  return result;
}

int32_t psxVectorRead(int32_t fd, void* buffer, int32_t length) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x34;
  register int32_t a0 __asm__("$4") = fd;
  register void* a1 __asm__("$5") = buffer;
  register int32_t a2 __asm__("$6") = length;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1), "+r"(a2)
                   : [vector] "r"(vector)
                   : "$3", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25",
                     "$31", "memory");
  return result;
}

int32_t psxVectorClose(int32_t fd) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x36;
  register int32_t a0 __asm__("$4") = fd;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

// LOAD-6b: the reference's is a four-instruction routine holding the bare syscall, and it
// calls it twice with no matching enter. SELF-2's shape, with $a0 = 2.
void psxVectorExitCriticalSection() {
  register int32_t a0 __asm__("$4") = 2;
  __asm__ volatile("syscall" : : "r"(a0) : "$2", "memory");
}

}  // extern "C"
