// A0(B4h)'s two accesses that only exist on a CPU.
//
// Implements docs/spec/51-system-info.md, SINF-3.
//
// SYS-11a: ROM-resident, like its caller.

#include <psx/system_info.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" {

uint32_t psxRamMegabytes() {
  return *reinterpret_cast<volatile const uint32_t*>(PSX_RAM_MEGABYTES_ADDR);
}

PsxTargetAddr psxRomIdAddr(const void* field) {
  return reinterpret_cast<PsxTargetAddr>(field);
}

}  // extern "C"
