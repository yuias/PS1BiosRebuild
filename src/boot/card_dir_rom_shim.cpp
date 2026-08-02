// The directory layer's target-only calls, ROM side.
//
// Implements docs/spec/33-card-directory.md, DIR-13.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/card_directory.cpp calls into this,
// and a `jal` cannot cross between ROM and the relocated kernel -- putting these in a
// kernel shim would reintroduce exactly the fault SYS-11 exists to catch.
//
// Seven B-functions, seven thunks. The reference's own sit at 0xBFC0D970-0xBFC0DA40 and
// take the same route through the same vector (SYS-11b).

#include <psx/card_dir.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

// $t0 and $t1 are the dispatcher's scratch (SYS-4), and it ends in `jr`, so $ra is ours
// to lose. Everything else the callee may touch is named on each call below.

extern "C" {

int32_t psxRomCardRead(int32_t port, int32_t sector, void* buffer) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x4F;
  register int32_t a0 __asm__("$4") = port;
  register int32_t a1 __asm__("$5") = sector;
  register void* a2 __asm__("$6") = buffer;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1), "+r"(a2)
                   : [vector] "r"(vector)
                   : "$3", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25",
                     "$31", "memory");
  return result;
}

int32_t psxRomCardWrite(int32_t port, int32_t sector, void* buffer) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x4E;
  register int32_t a0 __asm__("$4") = port;
  register int32_t a1 __asm__("$5") = sector;
  register void* a2 __asm__("$6") = buffer;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1), "+r"(a2)
                   : [vector] "r"(vector)
                   : "$3", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25",
                     "$31", "memory");
  return result;
}

int32_t psxRomCardInfo(int32_t port) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x4D;
  register int32_t a0 __asm__("$4") = port;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

void psxRomNewCard() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x50;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

int32_t psxRomCardPort() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x58;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  return result;
}

void psxRomDeliverEvent(int32_t class_, int32_t spec) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x07;
  register int32_t a0 __asm__("$4") = class_;
  register int32_t a1 __asm__("$5") = spec;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

void psxRomUnDeliverEvent(int32_t class_, int32_t spec) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x20;
  register int32_t a0 __asm__("$4") = class_;
  register int32_t a1 __asm__("$5") = spec;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

int32_t psxRomSetCardFindMode(int32_t mode) {
  // C0, not B0: DIR-10's two accessors are C-functions.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x1A;
  register int32_t a0 __asm__("$4") = mode;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

int32_t psxRomCardFindMode() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x1D;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  return result;
}

}  // extern "C"
