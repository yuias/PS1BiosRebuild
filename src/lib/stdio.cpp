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

// STD-2: the line editor. Every wait is a getchar and every echo a putchar, so CHR-2's
// column, tab expansion and CRLF all apply to what this prints.
const char* psxGets(char* buf) {
  // STD-2: 125 characters, and the terminator lands on buf[0x7D]. gets takes no size, so
  // this bound is the reference's own and the caller has to know it.
  char* const limit = buf + 0x7D;
  char* p = buf;

  for (;;) {
    int32_t c = psxGetchar();

    // Backspace and delete are one key. Nothing to erase is not an error and not a beep.
    if (c == 0x08 || c == 0x7F) {
      if (p > buf) {
        --p;
        psxPutchar(0x08);
        psxPutchar(' ');
        psxPutchar(0x08);
      }
      continue;
    }

    if (c == 0x0A || c == 0x0D) {
      // putchar's newline emits '\r' first (CHR-2), which is what puts the cursor back
      // for whatever prints next.
      psxPutchar(0x0A);
      *p = '\0';
      return buf;
    }

    // Ctrl-V takes the next character verbatim, class test and all. It is the only way to
    // put a control character into the buffer.
    if (c == 0x16) {
      c = psxGetchar();
      if (p < limit) {
        *p++ = static_cast<char>(c);
        psxPutchar(c);
      } else {
        psxPutchar(0x07);
      }
      continue;
    }

    // Before the class test, and it has to be: a tab's own class is kCtypeSpace alone,
    // which the mask below rejects. As a space it passes on the punct bit (STD-2a).
    if (c == 0x09) {
      c = ' ';
    }

    // STD-2a: the reference tests the class table against 0x97 -- upper | lower | digit |
    // punct, and 0x80, which no table entry sets. Done locally rather than through
    // psx::ctypeFlags, for FILE-4a's reason and with its guarantee: ctypeFlags is an
    // A-function and this is kernel code, so SYS-11 forbids the direct call, and over the
    // only range that can arrive here the two are exactly equivalent.
    //
    // Exactly, not approximately. CHR-6's getchar masks to seven bits, so c is 0x00-0x7F,
    // and over that range the four bits are set for 0x20-0x7E and for nothing else -- the
    // space included, on the punct bit its entry carries alongside space.
    if (c < 0x20 || c > 0x7E) {
      psxPutchar(0x07);
      continue;
    }

    if (p < limit) {
      *p++ = static_cast<char>(c);
      psxPutchar(c);
    } else {
      psxPutchar(0x07);
    }
  }
}

}  // extern "C"
