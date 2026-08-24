// The boot shell's one target-only call.
//
// Implements docs/spec/48-boot-shell.md, SHELL-5's seam.
//
// SYS-11a: ROM-resident, like everything it sits between.
//
// Unlike the other *_rom_shim.cpp files this one crosses no vector: psxCdAsyncGetId is
// not a published slot (SHELL-5), so there is no dispatcher to go through and the thunk
// is a plain call. It exists so that src/boot/boot_shell.cpp's loop can be built for the
// host with a fake drive underneath it, which is CDF-19's arrangement one file over.

#include <psx/boot_shell.hpp>

#include <psx/cdrom_cmd.hpp>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

extern "C" {

int32_t psxRomCdAsyncGetId(uint8_t* dest, uint8_t* err_dest) {
  return psxCdAsyncGetId(dest, err_dest);
}

}  // extern "C"
