// Tests for docs/spec/46-boot-tail.md, TAIL-7 -- the SYSTEM.CNF interpreter.
//
// The parser's quirks are the reference's: hex-only values, first-match-wins,
// prefix matching, and a malformed match abandoning the whole pass. Each is easy
// to "correct" by accident, so each gets an explicit check.

#include <psx/system_cnf.hpp>

#include <cstdio>
#include <cstring>
#include <string_view>

// The parser prints its matches (TAIL-11's wording rule); the test cares about the
// stores, so the sink is enough -- and defining it here keeps psx_lib's real printf
// (and the I/O stack under it) out of the link.
extern "C" int32_t psxPrintf(const char*, ...) { return 0; }

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

struct Result {
  uint32_t config[3];
  char name[0x80];
  char argument[kPsxCnfArgumentBytes];
};

Result parse(const char* text) {
  Result r;
  std::memset(&r, 0x5A, sizeof(r));  // dirt, so the entry clears are visible
  psxParseSystemCnf(text, r.config, r.name, r.argument);
  return r;
}

void testEntryClears() {
  const Result r = parse("");
  expect(r.config[kPsxCnfTcbs] == 0, "empty file: TCB word cleared");
  expect(r.config[kPsxCnfEvents] == 0, "empty file: EVENT word cleared");
  expect(r.config[kPsxCnfStackTop] == 0, "empty file: STACK word cleared");
  expect(r.name[0] == '\0', "empty file: name cleared");
  expect(r.argument[0] == '\0', "empty file: argument cleared");
}

void testTypicalFile() {
  const Result r = parse(
      "BOOT = cdrom:\\SLES_123.45;1\r\n"
      "TCB = 4\r\n"
      "EVENT = 10\r\n"
      "STACK = 801FFF00\r\n");
  expect(r.config[kPsxCnfTcbs] == 4, "typical: TCB");
  expect(r.config[kPsxCnfEvents] == 0x10, "typical: EVENT is hex");
  expect(r.config[kPsxCnfStackTop] == 0x801FFF00, "typical: STACK");
  expect(std::strcmp(r.name, "cdrom:\\SLES_123.45;1") == 0, "typical: BOOT token");
  expect(r.argument[0] == '\0', "typical: CRLF leaves no argument");
}

void testHexAlways() {
  // TAIL-7: "TCB = 10" is sixteen TCBs, and letters work in either case.
  const Result r = parse("TCB = 10\nEVENT = ff\nSTACK = 8001FFf0\n");
  expect(r.config[kPsxCnfTcbs] == 0x10, "hex: TCB = 10 is sixteen");
  expect(r.config[kPsxCnfEvents] == 0xFF, "hex: lowercase digits");
  expect(r.config[kPsxCnfStackTop] == 0x8001FFF0, "hex: mixed case");
}

void testFirstMatchWins() {
  const Result r = parse("TCB = 1\r\nTCB = 2\r\n");
  expect(r.config[kPsxCnfTcbs] == 1, "first match wins");
}

void testMalformedAbandonsPass() {
  // TAIL-7: the matched line has no '=', so the whole TCB pass is over -- the
  // well-formed line below it is never seen. EVENT still parses: passes are
  // independent.
  const Result r = parse("TCB 8\r\nTCB = 2\r\nEVENT = 3\r\n");
  expect(r.config[kPsxCnfTcbs] == 0, "malformed match abandons the pass");
  expect(r.config[kPsxCnfEvents] == 3, "other passes unaffected");
}

void testPrefixMatch() {
  // "TCBX" matches "TCB" and then abandons at the 'X'.
  const Result r = parse("TCBX = 8\r\nTCB = 2\r\n");
  expect(r.config[kPsxCnfTcbs] == 0, "prefix match abandons, not skips");
}

void testLineAnchoring() {
  // A key in the middle of a line is not a match.
  const Result r = parse("XTCB = 8\r\nSTACKTCB = 9\r\n");
  expect(r.config[kPsxCnfTcbs] == 0, "mid-line key is not a match");
  // ...but "STACKTCB" is a prefix match for STACK, which then abandons at 'T'.
  expect(r.config[kPsxCnfStackTop] == 0, "STACKTCB abandons the STACK pass");
}

void testValueTermination() {
  // Accumulation stops at the first non-hex character; an empty run stores 0.
  const Result a = parse("TCB = 1g2\r\n");
  expect(a.config[kPsxCnfTcbs] == 1, "value stops at the first non-hex char");
  const Result b = parse("TCB = zz\r\n");
  expect(b.config[kPsxCnfTcbs] == 0, "an empty hex run stores 0");
}

void testBootArgument() {
  // TAIL-7: the token ends at the first space; the rest of the line is the
  // argument, trailing '\r' included (the reference's strncpy takes it).
  const Result r = parse("BOOT = cdrom:\\A.EXE;1 arg one\r\n");
  expect(std::strcmp(r.name, "cdrom:\\A.EXE;1") == 0, "boot: token");
  expect(std::strcmp(r.argument, "arg one\r") == 0, "boot: argument keeps its CR");
}

void testBootWithoutArgument() {
  // LF-only line with no space: TAIL-7's recorded deviation -- the token stops at
  // the line end and the argument stays empty.
  const Result r = parse("BOOT=cdrom:\\B.EXE;1\nTCB = 2\n");
  expect(std::strcmp(r.name, "cdrom:\\B.EXE;1") == 0, "boot: LF-only token");
  expect(r.argument[0] == '\0', "boot: no separator, no argument");
  expect(r.config[kPsxCnfTcbs] == 2, "boot: later lines still parse");
}

void testFirstBootLineActs() {
  const Result r = parse("BOOT = cdrom:\\ONE.EXE;1\r\nBOOT = cdrom:\\TWO.EXE;1\r\n");
  expect(std::strcmp(r.name, "cdrom:\\ONE.EXE;1") == 0, "only the first BOOT acts");
}

void testArgumentBound() {
  // The copy is strncpy-shaped with bound 0x80: a long argument is truncated and,
  // at exactly the bound, unterminated.
  char text[0x200];
  std::memset(text, 0, sizeof(text));
  std::strcpy(text, "BOOT = X ");
  for (int i = 0; i < 0x100; ++i) {
    std::strcat(text, "a");
  }
  std::strcat(text, "\r\n");
  const Result r = parse(text);
  expect(std::strcmp(r.name, "X") == 0, "bound: token");
  bool all = true;
  for (int i = 0; i < kPsxCnfArgumentBytes; ++i) {
    all = all && r.argument[i] == 'a';
  }
  expect(all, "bound: 0x80 bytes copied, no terminator inside");
}

}  // namespace

int main() {
  testEntryClears();
  testTypicalFile();
  testHexAlways();
  testFirstMatchWins();
  testMalformedAbandonsPass();
  testPrefixMatch();
  testLineAnchoring();
  testValueTermination();
  testBootArgument();
  testBootWithoutArgument();
  testFirstBootLineActs();
  testArgumentBound();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("system_cnf: all tests passed\n");
  return 0;
}
