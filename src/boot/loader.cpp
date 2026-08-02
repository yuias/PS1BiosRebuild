// The program loader.
//
// Implements docs/spec/43-program-loader.md.
//
// A-functions, so ROM-resident (SYS-10). Everything it uses that is also ROM-resident --
// memcpy, toupper, strcat, flushCache, printf -- is a direct call; open, read and close
// are B-functions and go through the vector (LOAD-1a, src/boot/loader_rom_shim.cpp).
//
// psxExec is not here: it writes $sp, $fp and $gp, so it is assembly (LOAD-5a,
// src/boot/exec.S). What of it is testable lives here as psxExecZeroBss.

#include <psx/loader.hpp>

#include <psx/ctype.hpp>
#include <psx/mem.hpp>
#include <psx/printf.hpp>
#include <psx/rom_section.hpp>
#include <psx/string.hpp>

PSX_ROM_UNIT

namespace {

// LOAD-7: the calls are reproduced with their argument lists and the words are ours
// (docs/clean-room-policy.md rule 3, PAD-4a and GPU-4a's precedent).
const char kNoExecutable[] = "loader: not an executable file\n";
const char kRunningBootFile[] = "loader: running the boot file %s\n";
const char kNoBootFile[] = "loader: no boot file\n";
// LOAD-6a: the ISO 9660 version suffix, appended whatever the device is.
const char kVersionSuffix[] = ";1";

// LOAD-3a: one fixed object, so a second load while a first is in progress destroys the
// first's header. That is a property of the interface and is reproduced, not fixed.
uint8_t g_headerSector[kPsxExecSectorBytes];

// LOAD-6: psxLoadExec's own header, and the pair the reference calls the next psxExec's
// stack. Written here and read by nothing in this group -- psxExec takes its stack out of
// the header instead (LOAD-5). Recorded as the reference has it; docs/analysis/58 §2 did
// not find a reader either.
PsxExecHeader g_execHeader;
uint32_t g_execStackBase;
uint32_t g_execStackOffset;

// LOAD-6a: room for the longest name a caller can pass, plus the suffix and a terminator.
// The reference's is a stack buffer of the same shape.
inline constexpr int32_t kNameBytes = 128;
char g_name[kNameBytes];

// LOAD-6e: nothing analysed writes the reference's, so ours is empty and the fallback
// reports rather than loading something arbitrary.
const char kBootFileName[] = "";

// LOAD-3: a whole sector to get sixty bytes, and the signature is never looked at.
int32_t readHeader(int32_t fd, PsxExecHeader* exec) {
  if (psxVectorRead(fd, g_headerSector, kPsxExecSectorBytes) < kPsxExecSectorBytes) {
    return 0;
  }
  psxMemcpy(exec, g_headerSector + kPsxExecHeaderOffset, kPsxExecHeaderBytes);
  return 1;
}

}  // namespace

extern "C" {

// -- LOAD-3, LOAD-4: the two loads ------------------------------------------------------

int32_t psxLoadHeader(const char* filename, PsxExecHeader* exec) {
  // LOAD-3: mode 1, the bit nothing anywhere tests.
  const int32_t fd = psxVectorOpen(filename, 1);
  if (fd < 0) {
    return 0;
  }
  const int32_t ok = readHeader(fd, exec);
  psxVectorClose(fd);
  return ok != 0 ? 1 : 0;
}

int32_t psxLoad(const char* filename, PsxExecHeader* exec) {
  const int32_t fd = psxVectorOpen(filename, 1);
  if (fd < 0) {
    return 0;
  }
  if (readHeader(fd, exec) == 0) {
    psxVectorClose(fd);
    return 0;
  }
  // LOAD-4: the destination and the length come straight out of the file, and the result
  // is discarded -- a file whose body is short loads partially and still answers 1.
  (void)psxVectorRead(fd, reinterpret_cast<void*>(exec->text_addr),
                      static_cast<int32_t>(exec->text_size));
  psxVectorClose(fd);
  // LOAD-4: load-bearing. read writes RAM and leaves the instruction cache alone, so
  // without this the program that was just loaded may not be what runs (CDF-19a's hazard,
  // one layer up).
  flushCache();
  return 1;
}

// -- LOAD-5a: the testable half of psxExec ------------------------------------------------

void psxExecZeroBss(PsxExecHeader* exec) {
  if (exec->bss_size == 0) {
    return;
  }
  // LOAD-5: by words, and no alignment check either way -- a size that is not a multiple
  // of four clears up to three bytes past the end.
  uint32_t* cursor = reinterpret_cast<uint32_t*>(exec->bss_addr);
  int32_t remaining = static_cast<int32_t>(exec->bss_size);
  while (remaining > 0) {
    *cursor = 0;
    cursor += 1;
    remaining -= 4;
  }
}

// -- LOAD-6a: the name ---------------------------------------------------------------------

void psxLoadExecNormaliseName(const char* filename, char* out) {
  const char* in = filename;
  char* cursor = out;

  // LOAD-6a: the device prefix, copied verbatim. It stores the character it is looking at
  // and stops on what comes *next*, so the ':' itself is left for the loop below -- and a
  // name with no ':' is swallowed whole, which is why such a name is never uppercased.
  if (*in != '\0' && *in != ':') {
    char c = *in;
    for (;;) {
      *cursor = c;
      const char next = in[1];
      in += 1;
      cursor += 1;
      if (next == '\0' || next == ':') {
        break;
      }
      c = next;
    }
  }

  // The rest is uppercased -- which for a name with no prefix is only the terminator.
  for (;;) {
    const char c = static_cast<char>(psxToupper(*in));
    in += 1;
    *cursor = c;
    cursor += 1;
    if (c == '\0') {
      break;
    }
  }

  // LOAD-6a: and a version suffix, unless the name already carries one. Applied whatever
  // the device is, so a memory card path gets one too.
  for (const char* p = out; *p != '\0'; p += 1) {
    if (*p == ';') {
      return;
    }
  }
  psxStrcat(out, kVersionSuffix);
}

const char* psxBootFileName() { return kBootFileName; }

// -- LOAD-6: LoadExec ------------------------------------------------------------------------

void psxLoadExec(const char* filename, uint32_t stackbase, uint32_t stackoffset) {
  psxLoadExecNormaliseName(filename, g_name);

  const uint32_t savedBase = g_execStackBase;
  const uint32_t savedOffset = g_execStackOffset;

  // LOAD-6b: unpaired, and the reference does it twice. The effect is to guarantee
  // interrupts are on before a program runs, whatever the caller had arranged.
  psxVectorExitCriticalSection();
  if (psxLoad(g_name, &g_execHeader) == 1) {
    g_execStackBase = stackbase;
    g_execStackOffset = stackoffset;
    // LOAD-5: a call, so this comes back.
    psxExec(&g_execHeader, 1, 0);
  } else {
    psxPrintf(kNoExecutable);
  }

  // LOAD-6c: unconditional. Both paths arrive here, so there is no way to ask for only
  // the caller's program.
  psxPrintf(kRunningBootFile, psxBootFileName());
  psxVectorExitCriticalSection();
  if (psxLoad(psxBootFileName(), &g_execHeader) == 1) {
    g_execStackBase = savedBase;
    g_execStackOffset = savedOffset;
    psxExec(&g_execHeader, 1, 0);
  }
  psxPrintf(kNoBootFile);

  // LOAD-6d: the reference's last instruction is a branch to itself, and its epilogue is
  // unreachable. Volatile so this survives being obviously pointless.
  for (;;) {
    volatile int32_t spin = 0;
    (void)spin;
  }
}

}  // extern "C"
