// The SYSTEM.CNF interpreter.
//
// Implements docs/spec/46-boot-tail.md, TAIL-7.
//
// Reached only from the ROM-resident boot tail, so the whole unit is ROM-resident;
// everything it calls -- the ctype table, the string functions, printf -- already is.

#include <psx/system_cnf.hpp>

#include <psx/ctype.hpp>
#include <psx/printf.hpp>
#include <psx/rom_section.hpp>
#include <psx/string.hpp>

PSX_ROM_UNIT

namespace {

// TAIL-11's wording rule: the reference's calls, their argument lists, our words.
const char kValueLine[] = "cnf: %s\t%08x\n";
const char kBootLine[] = "cnf: boot\t%s\n";
const char kArgumentLine[] = "cnf: argument\t%s\n";

bool isSpace(char c) {
  return (psx::ctypeFlags(static_cast<uint8_t>(c)) & psx::kCtypeSpace) != 0;
}

bool isHex(char c) {
  return (psx::ctypeFlags(static_cast<uint8_t>(c)) &
          (psx::kCtypeDigit | psx::kCtypeHexDigit)) != 0;
}

// Advance past the key and its `= `, or say why not. Returns the value position, or
// nullptr -- and nullptr means the PASS is over, not the line (TAIL-7): the reference's
// malformed-line exit is its function epilogue.
const char* skipKeyAndEquals(const char* p) {
  while (isSpace(*p)) {
    if (*p == '\n' || *p == '\0') {
      return nullptr;
    }
    p += 1;
  }
  if (*p != '=') {
    return nullptr;
  }
  p += 1;
  while (isSpace(*p)) {
    if (*p == '\n' || *p == '\0') {
      return nullptr;
    }
    p += 1;
  }
  return p;
}

// A line starts at the buffer's first byte or after a '\n'. Returns the start of the
// text after the first line-anchored prefix match of key, or nullptr when the buffer
// runs out.
//
// The '\n' scan and the match are the reference's two loops; note a '\r' does not end
// a line -- it is merely a space where one is skipped, which is what lets CRLF files
// work at all.
const char* findKey(const char* buffer, const char* key, int32_t key_len) {
  const char* line = buffer;
  for (;;) {
    if (psxStrncmp(line, key, key_len) == 0) {
      return line + key_len;
    }
    while (*line != '\n') {
      if (*line == '\0') {
        return nullptr;
      }
      line += 1;
    }
    line += 1;
  }
}

// One pass for one hex-valued key (TAIL-7).
void findValue(const char* buffer, uint32_t* dst, const char* key) {
  const char* p = findKey(buffer, key, psxStrlen(key));
  if (p == nullptr) {
    return;
  }
  p = skipKeyAndEquals(p);
  if (p == nullptr) {
    return;
  }
  // Hexadecimal, unconditionally. Accumulation stops at the first character that is
  // neither a digit nor a hex letter; an empty run stores 0.
  uint32_t value = 0;
  while (isHex(*p)) {
    const char c = *p;
    const uint32_t digit =
        (psx::ctypeFlags(static_cast<uint8_t>(c)) & psx::kCtypeDigit) != 0
            ? static_cast<uint32_t>(c - '0')
            : static_cast<uint32_t>(psxToupper(c) - 0x37);
    value = value * 16 + digit;
    p += 1;
  }
  *dst = value;
  psxPrintf(kValueLine, key, value);
}

}  // namespace

extern "C" void psxParseSystemCnf(const char* buffer, uint32_t* config, char* name,
                                  char* argument) {
  config[kPsxCnfTcbs] = 0;
  config[kPsxCnfEvents] = 0;
  config[kPsxCnfStackTop] = 0;
  name[0] = '\0';
  argument[0] = '\0';

  findValue(buffer, &config[kPsxCnfTcbs], "TCB");
  findValue(buffer, &config[kPsxCnfEvents], "EVENT");
  findValue(buffer, &config[kPsxCnfStackTop], "STACK");

  // The BOOT pass. The token runs to the first space-flagged character or the line's
  // end; everything after that separator -- spaces included -- is the argument.
  const char* p = findKey(buffer, "BOOT", 4);
  if (p == nullptr) {
    return;
  }
  p = skipKeyAndEquals(p);
  if (p == nullptr) {
    return;
  }
  char* out = name;
  while (*p != '\0' && *p != '\n' && !isSpace(*p)) {
    *out = *p;
    out += 1;
    p += 1;
  }
  *out = '\0';
  if (isSpace(*p) && *p != '\n' && *p != '\0') {
    // TAIL-7: the reference NUL-terminates its line at the '\n' and then
    // strncpy(0x180, rest, 0x80)s what follows the separator -- so a trailing '\r'
    // stays in the argument, a long line leaves it unterminated, and a short one is
    // NUL-padded. Reproduced by hand because our buffer is const where the
    // reference's scratch is not.
    const char* rest = p + 1;
    int32_t i = 0;
    while (i < kPsxCnfArgumentBytes && rest[i] != '\0' && rest[i] != '\n') {
      argument[i] = rest[i];
      i += 1;
    }
    while (i < kPsxCnfArgumentBytes) {
      argument[i] = '\0';
      i += 1;
    }
  }
  psxPrintf(kBootLine, name);
  psxPrintf(kArgumentLine, argument);
}
