// Character I/O: B0(3Ah)-B0(3Dh) and B0(3Fh).
//
// Implements docs/spec/24-character-io.md.
//
// CHR-9: no new target-only part. Everything here is arithmetic, a table lookup and a
// call to psxWrite, whose own dispatch FILE-13 already split out.
//
// B-functions, so kernel-resident -- no PSX_ROM_UNIT.

#include <psx/stdio.hpp>

#include <psx/file.hpp>

namespace {

// CHR-2: the only state in the group. C0(1Bh) clears it with the console.
int32_t g_column;

// CHR-3c: the reference tests ctype[c] & 0x97 -- upper | lower | digit | punct | 0x80.
// Over every one of the 256 entries that is exactly "printable": 0x20 through 0x7E.
// Space is punct as well as space, which is what terminates CHR-3a's loop; 0x7F and the
// whole high half set none of the mask's bits.
//
// Written as the range rather than as a table lookup for SYS-11's reason -- ctypeFlags is
// an A-function and this is kernel code -- and on DEV-7a's precedent. Unlike most such
// substitutions this one is not merely equivalent over ASCII: it agrees on all 256.
bool advancesColumn(int32_t c) { return c >= 0x20 && c <= 0x7E; }

// CHR-3d: the descriptor putchar writes to, as an immediate rather than a lookup.
constexpr int32_t kStdout = 1;

}  // namespace

extern "C" {

int32_t psxTerminalColumn() { return g_column; }

void psxResetTerminalColumn() { g_column = 0; }

int32_t psxPutchar(int32_t c) {
  const char byte = static_cast<char>(c);

  if (byte == '\t') {
    // CHR-3a: at least one space -- the test comes after -- and the tab itself is never
    // written. CHR-3e: unsigned, so no negative-dividend correction.
    do {
      psxPutchar(' ');
    } while (g_column % 8 != 0);
    return 0;
  }

  if (byte == '\n') {
    // CHR-3b: the carriage return goes through putchar too, and takes the general path
    // below -- it is classified as space, so it does not advance the column.
    psxPutchar('\r');
    g_column = 0;
    return psxWrite(kStdout, &byte, 1);
  }

  if (advancesColumn(static_cast<unsigned char>(byte))) {
    ++g_column;
  }
  return psxWrite(kStdout, &byte, 1);
}

int32_t psxPutc(int32_t c, int32_t fd) {
  // CHR-6, CHR-6a: one byte, straight to the descriptor. Deliberately not psxPutchar.
  const char byte = static_cast<char>(c);
  return psxWrite(fd, &byte, 1);
}

int32_t psxGetc(int32_t fd) {
  char byte = 0;
  if (psxRead(fd, &byte, 1) > 0) {
    // CHR-4a: sign-extended, so 0xFF returns -1 -- the same value as the failure below.
    return byte;
  }
  return -1;
}

int32_t psxGetchar() {
  // CHR-5a: zero-initialised. The reference returns the uninitialised stack byte when
  // the read fails, which is undefined rather than an observable result (HEAP-0).
  char byte = 0;
  // CHR-5: the result is deliberately not checked. This is why getchar cannot report end
  // of input, and it is not getc(0).
  psxRead(0, &byte, 1);
  return static_cast<char>(byte & 0x7F);
}

void psxPuts(const char* s) {
  // CHR-7: not a fault, and not nothing.
  if (s == nullptr) {
    s = "<NULL>";
  }
  // CHR-7: no trailing newline. Through psxPutchar, so tabs and newlines in the string
  // do get CHR-3's treatment.
  for (; *s != '\0'; ++s) {
    psxPutchar(*s);
  }
}

}  // extern "C"
