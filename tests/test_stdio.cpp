// Tests for docs/spec/24-character-io.md.

#include "console_stub.hpp"
#include "device_stub.hpp"
#include "file_stub.hpp"

#include <psx/file.hpp>
#include <psx/stdio.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

void expectText(std::string_view actual, std::string_view expected,
                std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got \"%.*s\", want \"%.*s\")\n",
                static_cast<int>(what.size()), what.data(),
                static_cast<int>(actual.size()), actual.data(),
                static_cast<int>(expected.size()), expected.data());
    ++failures;
  }
}

// CHR-9: the group's only outside call is psxWrite, so the file stub captures what each
// write dispatch was carrying -- at dispatch time, because psxPutchar hands it the
// address of a local.
std::string output() {
  return std::string(g_writtenBytes, g_writtenCount);
}

void reset() {
  std::memset(psxFileTable(), 0, kPsxFileCount * sizeof(PsxFileControlBlock));
  psxSetErrno(0);
  resetTestDevices();
  resetTestFileOps();
  resetTestConsole();
  g_captureWrites = true;
  psxResetTerminalColumn();
  psxInitFileSystem(kPsxConsoleDummy);
  resetTestFileOps();
}

// -- CHR-3: putchar --------------------------------------------------------------

void testPutcharAdvancesTheColumn() {
  reset();
  psxPutchar('a');
  psxPutchar('Z');
  psxPutchar('7');
  psxPutchar('!');
  psxPutchar(' ');
  expectEq(psxTerminalColumn(), 5, "CHR-3c: every printable advances, space included");
  expectText(output(), "aZ7! ", "CHR-3: and each one is written");

  // CHR-3c: control characters do not. 0x7F is control, not printable.
  reset();
  psxPutchar('\r');
  psxPutchar(0x7F);
  psxPutchar(0x01);
  expectEq(psxTerminalColumn(), 0, "CHR-3c: controls do not advance");
}

void testTabExpandsToTheNextStop() {
  reset();
  psxPutchar('a');
  psxPutchar('b');
  psxPutchar('c');
  psxPutchar('\t');
  // CHR-3a: to the next multiple of eight, and the tab itself is never written.
  expectEq(psxTerminalColumn(), 8, "CHR-3a: stopped at column 8");
  expectText(output(), "abc     ", "CHR-3a: five spaces, no tab byte");
}

void testTabAtAStopStillEmitsOne() {
  reset();
  // CHR-3a: the test comes after the first space, so a tab at column 0 is not free.
  psxPutchar('\t');
  expectEq(psxTerminalColumn(), 8, "CHR-3a: a full stop from column 0");
  expectText(output(), "        ", "CHR-3a: eight spaces, not zero");
}

void testNewlineIsCrlf() {
  reset();
  psxPutchar('x');
  psxPutchar('\n');
  // CHR-3b: the carriage return first, then the column reset, then the newline.
  expectText(output(), "x\r\n", "CHR-3b: CRLF");
  expectEq(psxTerminalColumn(), 0, "CHR-3b: and the column resets");
}

void testPutcharAlwaysWritesToDescriptorOne() {
  reset();
  psxPutchar('q');
  // CHR-3d: an immediate, not a lookup.
  expectEq(g_lastWriteFd, 1, "CHR-3d: descriptor 1");
}

// -- CHR-6: putc -----------------------------------------------------------------

void testPutcIsNotPutchar() {
  reset();
  // CHR-6a: no expansion, no CRLF, no column.
  psxPutc('\t', 1);
  psxPutc('\n', 1);
  expectText(output(), "\t\n", "CHR-6a: the bytes verbatim");
  expectEq(psxTerminalColumn(), 0, "CHR-6a: and the column is untouched");
}

void testPutcTakesTheCharacterFirst() {
  reset();
  // CHR-6: character, then descriptor -- the opposite of fputc. Writing to descriptor 0
  // rather than 1 is what proves the order.
  psxPutc('z', 0);
  expectEq(g_lastWriteFd, 0, "CHR-6: the second argument is the descriptor");
  expectText(output(), "z", "CHR-6: the first is the character");
}

// -- CHR-4, CHR-5: input ---------------------------------------------------------

void testGetcReportsFailure() {
  reset();
  // The stubbed dispatch returns g_opResult, which stands in for the device's read.
  g_opResult = 0;
  expectEq(psxGetc(0), -1, "CHR-4: a read of nothing is -1");
  g_opResult = -1;
  expectEq(psxGetc(0), -1, "CHR-4: and so is a failure");
}

void testGetcharNeverReportsFailure() {
  reset();
  g_opResult = 0;
  // CHR-5: the result is not checked, so this is 0 rather than -1. CHR-5a: 0 because the
  // local is initialised -- the reference returns the uninitialised stack byte.
  expectEq(psxGetchar(), 0, "CHR-5: getchar cannot report end of input");
  g_opResult = -1;
  expectEq(psxGetchar(), 0, "CHR-5: not even when the read fails");
}

// -- CHR-7: puts -----------------------------------------------------------------

void testPuts() {
  reset();
  psxPuts("hi");
  // CHR-7: no trailing newline.
  expectText(output(), "hi", "CHR-7: no newline is added");
  expectEq(psxTerminalColumn(), 2, "CHR-7: it goes through putchar");

  reset();
  psxPuts("a\tb\n");
  // CHR-7: and therefore gets CHR-3's treatment.
  expectText(output(), "a       b\r\n", "CHR-7: tabs and CRLF apply");

  reset();
  psxPuts(nullptr);
  // CHR-7: not a fault.
  expectText(output(), "<NULL>", "CHR-7: a null pointer prints <NULL>");

  reset();
  psxPuts("");
  expectText(output(), "", "CHR-7: an empty string writes nothing");
}

// -- CHR-2: the column belongs to the console ------------------------------------

void testInitConsoleClearsTheColumn() {
  reset();
  psxPutchar('a');
  expectEq(psxTerminalColumn(), 1, "CHR-2: advanced");
  psxInitConsole(kPsxConsoleDummy);
  expectEq(psxTerminalColumn(), 0, "CHR-2: and cleared with the console");
}

}  // namespace

int main() {
  testPutcharAdvancesTheColumn();
  testTabExpandsToTheNextStop();
  testTabAtAStopStillEmitsOne();
  testNewlineIsCrlf();
  testPutcharAlwaysWritesToDescriptorOne();
  testPutcIsNotPutchar();
  testPutcTakesTheCharacterFirst();
  testGetcReportsFailure();
  testGetcharNeverReportsFailure();
  testPuts();
  testInitConsoleClearsTheColumn();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all character I/O checks passed\n");
  return 0;
}
