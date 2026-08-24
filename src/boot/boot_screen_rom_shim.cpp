// The boot screen's one vector crossing.
//
// Implements docs/spec/49-boot-screen.md, SCR-4.
//
// SYS-11a: ROM-resident, like its caller. The glyph lookup is a B-function and lives in
// the relocated kernel, so it cannot be reached by `jal` (SYS-11) -- it goes through the
// B0 vector, which is also what makes this the first thing in the project to exercise
// FONT-6's wiring on a CPU rather than only its arithmetic.

#include <psx/boot_screen.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" {

// B0(51h) psxSjisGlyphAddress. SELF-9a: every register the dispatcher and the callee may
// destroy is named -- as an output where the call writes it, as a clobber otherwise.
// Fourteen call sites in this project once passed these as plain inputs and the compiler
// was free to reuse a register the call had already clobbered.
int32_t psxRomSjisGlyphAddress(int32_t code) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x51;
  register int32_t a0 __asm__("$4") = code;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

}  // extern "C"
