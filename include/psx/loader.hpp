#pragma once

// The program loader: A0(41h), A0(42h), A0(43h), A0(51h).
//
// Implements docs/spec/43-program-loader.md.
//
// The first group here built entirely on functions that already exist -- open, read,
// close, memcpy, toupper, strcat, flushCache and printf -- and it adds no hardware
// surface at all.
//
// Two things catch callers out:
//
//   * psxLoad validates nothing (LOAD-4). The destination and the length come out of the
//     file, and it answers 1 whether or not the program itself was read.
//   * psxLoadExec never returns, and it runs the boot file whether or not the caller's
//     program loaded (LOAD-6c, LOAD-6d).

#include <stdint.h>

extern "C" {

// LOAD-3: the header sector, and where in it the structure starts.
inline constexpr int32_t kPsxExecSectorBytes = 0x800;
inline constexpr int32_t kPsxExecHeaderOffset = 0x10;
inline constexpr int32_t kPsxExecHeaderBytes = 0x3C;

// LOAD-2: sixty bytes, and `data_addr`/`data_size` are read by nothing. They are here
// because the file format has them.
struct PsxExecHeader {
  uint32_t pc0;
  uint32_t gp0;
  uint32_t text_addr;
  uint32_t text_size;
  uint32_t data_addr;
  uint32_t data_size;
  uint32_t bss_addr;
  uint32_t bss_size;
  uint32_t stack_addr;
  uint32_t stack_size;
  // LOAD-5: psxExec's saves, in the caller's structure rather than on a stack -- which is
  // why a nested psxExec on one header destroys the outer one's return path.
  uint32_t saved_sp;
  uint32_t saved_fp;
  uint32_t saved_gp;
  uint32_t saved_ra;
  uint32_t saved_s0;
};

// A0(41h), A0(42h). 1 on success, 0 when the header could not be read -- and psxLoad
// answers 1 even when the program's own read failed (LOAD-4).
int32_t psxLoadHeader(const char* filename, PsxExecHeader* exec);
int32_t psxLoad(const char* filename, PsxExecHeader* exec);

// A0(43h). Runs the program and comes back with 1 (LOAD-5). Assembly, because it writes
// $sp, $fp and $gp (LOAD-5a).
int32_t psxExec(PsxExecHeader* exec, int32_t arg1, int32_t arg2);

// A0(51h). LOAD-6d: does not return. Nothing in this project may call it.
void psxLoadExec(const char* filename, uint32_t stackbase, uint32_t stackoffset);

// LOAD-5a: the part of psxExec that is not register manipulation, split out so tests/ can
// reach it. Zeroes by words, so a size that is not a multiple of four clears up to three
// bytes past the end -- which is what the reference does.
void psxExecZeroBss(PsxExecHeader* exec);

// LOAD-6a: the name normalisation, split out for the same reason. `out` needs room for
// the name plus the two characters LOAD-6a may append plus a terminator.
void psxLoadExecNormaliseName(const char* filename, char* out);

// SYS-10: A0(44h), in src/boot/cache.S. ROM-resident, so a ROM-resident caller reaches it
// by name (SYS-11 does not apply within a region).
void flushCache();

// LOAD-6e: the boot file's name. Nothing analysed writes it (docs/analysis/58 §7), so
// ours starts empty and the fallback reports rather than loading something arbitrary.
const char* psxBootFileName();

// LOAD-1a: open, read and close reached through the B0 vector, because this group is
// ROM-resident and they are not (SYS-11) -- and because a program that replaced one of
// them should see its own routine load the next program.
int32_t psxVectorOpen(const char* name, int32_t mode);
int32_t psxVectorRead(int32_t fd, void* buffer, int32_t length);
int32_t psxVectorClose(int32_t fd);
// LOAD-6b: unpaired, twice, as the reference has it.
void psxVectorExitCriticalSection();

}  // extern "C"
