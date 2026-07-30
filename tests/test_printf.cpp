// Tests for docs/spec/25-printf.md.

#include "console_stub.hpp"
#include "device_stub.hpp"
#include "file_stub.hpp"

#include <psx/console.hpp>
#include <psx/file.hpp>
#include <psx/printf.hpp>
#include <psx/stdio.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {

int failures = 0;

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

// CHR-3b makes putchar send CRLF, which would clutter every expectation, so the checks
// below avoid newlines and compare the raw byte stream.
std::string output() { return std::string(g_writtenBytes, g_writtenCount); }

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

// Runs one format and compares both the bytes and the reported count.
template <typename... Args>
void check(std::string_view expected, int32_t expected_count, const char* fmt,
           Args... args) {
  reset();
  const int32_t n = psxPrintf(fmt, args...);
  const std::string got = output();
  if (got != expected) {
    std::printf("FAIL: \"%s\" gave \"%s\", want \"%.*s\"\n", fmt, got.c_str(),
                static_cast<int>(expected.size()), expected.data());
    ++failures;
  }
  if (n != expected_count) {
    std::printf("FAIL: \"%s\" counted %d, want %d\n", fmt, n, expected_count);
    ++failures;
  }
}

// -- PRN-2: the conversion set ---------------------------------------------------

void testBasicConversions() {
  check("hello", 5, "hello");
  check("42", 2, "%d", 42);
  check("-42", 3, "%d", -42);
  check("42", 2, "%i", 42);
  check("52", 2, "%o", 42);
  check("2a", 2, "%x", 42);
  check("2A", 2, "%X", 42);
  check("42", 2, "%u", 42);
  check("A", 1, "%c", 'A');
  check("hi", 2, "%s", "hi");
  check("4294967254", 10, "%u", -42);
}

void testUppercaseVariantsAreLong() {
  // PRN-2: D, O and U are the same conversions with the long flag implied.
  check("42", 2, "%D", 42);
  check("52", 2, "%O", 42);
  check("42", 2, "%U", 42);
}

void testUnrecognisedSpecsPrintThemselves() {
  // PRN-2a: there is no %% case -- it takes the same path as %q, and so does %f.
  check("%", 1, "%%");
  check("q", 1, "%q");
  check("f", 1, "%f");
  check("a%b", 3, "a%%b");
}

void testNulInsideASpecEndsTheFormat() {
  // PRN-2: the format stops there; the 'x' after it is never reached because the string
  // already ended.
  check("a", 1, "a%");
}

// -- PRN-4: parsing --------------------------------------------------------------

void testWidthAndAlignment() {
  check("    42", 6, "%6d", 42);
  check("42    ", 6, "%-6d", 42);
  check("000042", 6, "%06d", 42);
  // PRN-4: '-' beats '0'.
  check("42    ", 6, "%-06d", 42);
}

void testStarWidth() {
  check("    42", 6, "%*d", 6, 42);
  // PRN-4: a negative * negates and falls into '-'.
  check("42    ", 6, "%*d", -6, 42);
}

void testSignFlags() {
  check("+42", 3, "%+d", 42);
  check(" 42", 3, "% d", 42);
  // PRN-4a: '+' wins whichever order the flags appear in.
  check("+42", 3, "% +d", 42);
  check("+42", 3, "%+ d", 42);
  check("-42", 3, "% d", -42);
}

// -- PRN-5, PRN-6: precision and padding -----------------------------------------

void testPrecisionOnIntegers() {
  check("00042", 5, "%.5d", 42);
  // PRN-5: a precision cancels '0'.
  check("  00042", 7, "%7.5d", 42);
  // PRN-5: zero with a precision of zero prints nothing at all.
  check("", 0, "%.0d", 0);
  check("0", 1, "%d", 0);
}

void testPrecisionCountsTheSign() {
  // PRN-6b: the departure from C. C gives "-00042"; the reference counts the sign
  // towards the precision, so five characters in total.
  check("-0042", 5, "%.5d", -42);
  check("+0042", 5, "%+.5d", 42);
}

void testPrecisionOnStrings() {
  check("hel", 3, "%.3s", "hello");
  check("hi", 2, "%.5s", "hi");
  check("", 0, "%.0s", "hello");
}

void testAlternateForm() {
  check("0x2a", 4, "%#x", 42);
  // PRN-6a: the prefix re-reads the conversion character, so %#X gives 0X.
  check("0X2A", 4, "%#X", 42);
  // PRN-5: '#' on a zero hex value asks for no prefix.
  check("0", 1, "%#x", 0);
  // PRN-5: '#' on octal prepends a '0' unless there already is one.
  check("052", 3, "%#o", 42);
  check("0", 1, "%#o", 0);
}

// -- PRN-5a: the length modifiers ------------------------------------------------

void testShortSignExtendsFirst() {
  // PRN-5a: the departure from C. C promotes to int and prints ffff.
  check("ffffffff", 8, "%hx", static_cast<int32_t>(static_cast<int16_t>(-1)));
  check("-1", 2, "%hd", static_cast<int32_t>(static_cast<int16_t>(-1)));
  // A value that fits is unaffected.
  check("7b", 2, "%hx", 123);
}

// -- PRN-7, PRN-8, PRN-9 ---------------------------------------------------------

void testNullString() {
  // PRN-7: not a fault. Note puts spells its own fallback <NULL> (CHR-7).
  check("(null)", 6, "%s", static_cast<const char*>(nullptr));
}

void testCharacterTakesTheFieldPath() {
  // PRN-9: width and alignment apply to a single character.
  check("    A", 5, "%5c", 'A');
  check("A    ", 5, "%-5c", 'A');
}

void testStoreCount() {
  reset();
  int32_t n = -1;
  const int32_t total = psxPrintf("abc%n", &n);
  // PRN-8: emits nothing, and the count is what had been produced so far.
  expectEq(n, 3, "PRN-8: %n stored the running count");
  expectEq(total, 3, "PRN-8: and contributed nothing itself");
  expectEq(static_cast<long>(output().size()), 3, "PRN-8: three characters written");
}

// -- PRN-6c ----------------------------------------------------------------------

void testCountIsTheFieldWidth() {
  // PRN-6c: max(content, width) per conversion, plus one per literal character.
  check("ab    42cd", 10, "ab%6dcd", 42);
}

}  // namespace

int main() {
  testBasicConversions();
  testUppercaseVariantsAreLong();
  testUnrecognisedSpecsPrintThemselves();
  testNulInsideASpecEndsTheFormat();
  testWidthAndAlignment();
  testStarWidth();
  testSignFlags();
  testPrecisionOnIntegers();
  testPrecisionCountsTheSign();
  testPrecisionOnStrings();
  testAlternateForm();
  testShortSignExtendsFirst();
  testNullString();
  testCharacterTakesTheFieldPath();
  testStoreCount();
  testCountIsTheFieldWidth();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all printf checks passed\n");
  return 0;
}
