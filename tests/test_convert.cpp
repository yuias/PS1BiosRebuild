// Tests for docs/spec/05-numeric-conversion.md.
//
// The parsers deviate from C in several ways that are easy to "correct" by accident,
// so each deviation gets an explicit check. Several tests compare against the host
// libc to make the divergence visible rather than merely asserted.

#include <psx/convert.hpp>
#include <psx/ctype.hpp>

#include <cstdio>
#include <cstdlib>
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

// -- CVT-2: the classification table -----------------------------------------

void testCtypeTable() {
  using namespace psx;

  expect(ctypeFlags(-1) == 0, "EOF slot classifies as nothing");

  expect(ctypeFlags('0') == kCtypeDigit, "'0' is digit only");
  expect(ctypeFlags('A') == (kCtypeUpper | kCtypeHexDigit), "'A' is upper+hex");
  expect(ctypeFlags('G') == kCtypeUpper, "'G' is upper only");
  expect(ctypeFlags('f') == (kCtypeLower | kCtypeHexDigit), "'f' is lower+hex");
  expect(ctypeFlags('z') == kCtypeLower, "'z' is lower only");
  expect(ctypeFlags('\t') == kCtypeSpace, "tab is space");
  expect(ctypeFlags('\0') == kCtypeControl, "NUL is control");
  expect(ctypeFlags(0x7F) == kCtypeControl, "DEL is control");
  expect(ctypeFlags('!') == kCtypePunct, "'!' is punct");

  // The reference marks the space character as punct as well as space.
  expect(ctypeFlags(' ') == (kCtypeSpace | kCtypePunct),
         "space is space+punct, matching the reference");

  // CVT-2a: documented deviation.
  expect(ctypeFlags(0x92) == 0, "CVT-2a: 0x92 classifies as nothing");
  expect(ctypeFlags(0xFF) == 0, "CVT-2a: 0xFF classifies as nothing");
}

// -- CVT-3: todigit ----------------------------------------------------------

void testTodigit() {
  expectEq(psxTodigit('0'), 0, "todigit('0')");
  expectEq(psxTodigit('9'), 9, "todigit('9')");
  expectEq(psxTodigit('a'), 10, "todigit('a')");
  expectEq(psxTodigit('A'), 10, "todigit('A') is case-insensitive");
  expectEq(psxTodigit('z'), 35, "todigit('z')");
  expectEq(psxTodigit('Z'), 35, "todigit('Z')");

  // The sentinel is load-bearing: the parsers compare it unsigned against the base.
  expectEq(psxTodigit('!'), 9999999, "todigit of punctuation is the sentinel");
  expectEq(psxTodigit(0), 9999999, "todigit of NUL is the sentinel");
  expectEq(psxTodigit(' '), 9999999, "todigit of space is the sentinel");
}

// -- CVT-4: case conversion --------------------------------------------------

void testCaseConversion() {
  expectEq(psxToupper('a'), 'A', "toupper('a')");
  expectEq(psxToupper('A'), 'A', "toupper of upper is unchanged");
  expectEq(psxToupper('5'), '5', "toupper of a digit is unchanged");
  expectEq(psxTolower('Z'), 'z', "tolower('Z')");
  expectEq(psxTolower('z'), 'z', "tolower of lower is unchanged");

  // Narrowed to signed char, so high bytes come back negative.
  expectEq(psxTolower(0xE1), -31, "tolower(0xE1) is -31, not 225");
  expectEq(psxToupper(0xE1), -31, "toupper(0xE1) is -31, not 225");

  // Only the low byte is significant.
  expectEq(psxToupper(0x161), 'A', "toupper uses only the low byte");
}

// -- CVT-5: abs --------------------------------------------------------------

void testAbs() {
  expectEq(psxAbs(5), 5, "abs of a positive");
  expectEq(psxAbs(-5), 5, "abs of a negative");
  expectEq(psxAbs(0), 0, "abs of zero");
  expect(psxAbs(INT32_MIN) == INT32_MIN,
         "CVT-5: abs(INT32_MIN) wraps to itself rather than trapping");
  expectEq(psxLabs(-7), 7, "labs matches abs");
}

// -- CVT-6: strtol -----------------------------------------------------------

void testStrtolBasics() {
  char* end = nullptr;

  expectEq(psxStrtol("123", &end, 10), 123, "strtol decimal");
  expect(*end == '\0', "strtol endptr stops at the terminator");

  expectEq(psxStrtol("  \t 42xyz", &end, 10), 42, "strtol skips leading space");
  expect(*end == 'x', "strtol endptr points at the first non-digit");

  expectEq(psxStrtol("-7", &end, 10), -7, "strtol negative");
  expectEq(psxStrtol("7f", &end, 16), 0x7F, "strtol base 16");
  expectEq(psxStrtol("zz", &end, 36), 35 * 36 + 35, "strtol base 36");

  // Null string: returns 0 and leaves endptr alone.
  char* untouched = reinterpret_cast<char*>(0x1234);
  end = untouched;
  expectEq(psxStrtol(nullptr, &end, 10), 0, "strtol(null) -> 0");
  expect(end == untouched, "strtol(null) leaves endptr alone");
}

void testStrtolSignRun() {
  char* end = nullptr;

  // CVT-6 step 3: each '-' toggles. C stops at the first sign.
  expectEq(psxStrtol("-5", &end, 10), -5, "one minus");
  expectEq(psxStrtol("--5", &end, 10), 5, "CVT-6: two minuses cancel");
  expectEq(psxStrtol("---5", &end, 10), -5, "CVT-6: three minuses negate");
  expectEq(std::strtol("--5", nullptr, 10), 0,
           "reference point: C rejects \"--5\"");

  // No '+' handling at all.
  expectEq(psxStrtol("+5", &end, 10), 0, "CVT-6: '+' is not accepted");
  expect(*end == '+', "endptr stops at the '+'");
}

void testStrtolBaseNormalisation() {
  char* end = nullptr;

  // Out of range collapses to 10, and base 0 is just another out-of-range value.
  expectEq(psxStrtol("10", &end, 0), 10, "CVT-6: base 0 becomes 10");
  expectEq(psxStrtol("10", &end, 1), 10, "CVT-6: base 1 becomes 10");
  expectEq(psxStrtol("10", &end, 37), 10, "CVT-6: base 37 becomes 10");
  expectEq(psxStrtol("10", &end, -5), 10, "CVT-6: negative base becomes 10");

  // C would auto-detect hex for base 0.
  expectEq(std::strtol("0x10", nullptr, 0), 16,
           "reference point: C base 0 auto-detects hex");
}

void testStrtolPrefixes() {
  char* end = nullptr;

  // Prefixes override the caller's base.
  expectEq(psxStrtol("0x1f", &end, 10), 0x1F,
           "CVT-6: 0x prefix overrides base 10");
  expectEq(psxStrtol("0b1011", &end, 10), 0b1011,
           "CVT-6: 0b selects binary, which C has no notion of");
  expectEq(psxStrtol("O777", &end, 10), 0777,
           "CVT-6: leading 'O' selects octal");
  expectEq(psxStrtol("o10", &end, 10), 8, "CVT-6: lowercase 'o' too");

  // A bare leading zero does NOT mean octal.
  expectEq(psxStrtol("0777", &end, 10), 777,
           "CVT-6: bare leading 0 stays decimal");
  expectEq(std::strtol("0777", nullptr, 0), 0777,
           "reference point: C base 0 reads it as octal");

  // "0" on its own, and a truncated prefix.
  expectEq(psxStrtol("0", &end, 10), 0, "strtol(\"0\")");
  expect(*end == '\0', "the lone '0' is consumed");
  expectEq(psxStrtol("0x", &end, 10), 0, "truncated 0x prefix yields 0");
  expect(*end == '\0', "CVT-6: endptr does not rewind past a consumed prefix");
}

void testStrtolNoOverflowDetection() {
  char* end = nullptr;

  // CVT-6 step 6: wraps, no clamp, nothing reported.
  //
  // Asserting the wrapped value rather than comparing against the host's strtol:
  // `long` is 64-bit here, so the host would not clamp either and the comparison
  // would say nothing about the behaviour under test.
  expect(static_cast<uint32_t>(psxStrtol("4294967296", &end, 10)) == 0,
         "CVT-6: 2^32 wraps to 0 rather than clamping");
  expectEq(psxStrtol("99999999999", &end, 10), 1215752191,
           "CVT-6: 99999999999 keeps only its low 32 bits");
  expect(psxStrtol("99999999999", &end, 10) != INT32_MAX,
         "CVT-6: no saturation at INT32_MAX");
}

void testStrtolEndptrOnFailure() {
  char* end = nullptr;
  const char* s = "  -qq";

  expectEq(psxStrtol(s, &end, 10), 0, "no digits -> 0");
  // C rewinds endptr to the start when no conversion happened; this does not.
  expect(end == s + 3,
         "CVT-6: endptr stays after the consumed space and sign");
  expect(end != s, "CVT-6: endptr is not rewound to s");
}

// -- CVT-7: strtoul ----------------------------------------------------------

void testStrtoul() {
  char* end = nullptr;

  expect(psxStrtoul("123", &end, 10) == 123u, "strtoul decimal");
  expect(psxStrtoul("ff", &end, 16) == 0xFFu, "strtoul base 16");
  expect(psxStrtoul("0b101", &end, 10) == 5u, "strtoul honours the 0b prefix");
  expect(psxStrtoul("O17", &end, 10) == 017u, "strtoul honours the 'O' prefix");

  // No sign step: '-' is not consumed and terminates the scan immediately.
  expect(psxStrtoul("-5", &end, 10) == 0u, "CVT-7: strtoul does not accept '-'");
  expect(*end == '-', "CVT-7: endptr stops at the '-'");
}

// -- CVT-8: atoi is not strtol-with-base-10 ----------------------------------

void testAtoi() {
  expectEq(psxAtoi("123"), 123, "atoi decimal");
  expectEq(psxAtoi("  -42"), -42, "atoi skips space and takes a sign");
  expectEq(psxAtoi("--42"), 42, "atoi has the same sign-run behaviour");
  expectEq(psxAtoi("0x10"), 16, "atoi honours the 0x prefix");
  expectEq(psxAtoi("0b11"), 3, "atoi honours the 0b prefix");
  expectEq(psxAtoi("12ab"), 12, "atoi stops at the first non-digit");
  expectEq(psxAtoi(nullptr), 0, "atoi(null) -> 0");

  // The one difference from strtol, and the reason atoi cannot be a wrapper.
  char* end = nullptr;
  expectEq(psxAtoi("O777"), 0, "CVT-8: atoi has no 'O' octal form");
  expectEq(psxStrtol("O777", &end, 10), 0777,
           "CVT-8: strtol does have it, so the two must differ here");

  expectEq(psxAtol("-9"), -9, "atol forwards to atoi");
}

// -- CVT-9: atob -------------------------------------------------------------

void testAtob() {
  int32_t value = -1;
  const char* s = "42rest";

  char* end = psxAtob(s, &value);
  expectEq(value, 42, "atob stores the value through out");
  expect(end == s + 2, "CVT-9: atob returns the end pointer");

  value = -1;
  end = psxAtob("-7", &value);
  expectEq(value, -7, "atob handles a sign");
  expect(end != nullptr && *end == '\0', "atob endptr at the terminator");
}

}  // namespace

int main() {
  testCtypeTable();
  testTodigit();
  testCaseConversion();
  testAbs();
  testStrtolBasics();
  testStrtolSignRun();
  testStrtolBaseNormalisation();
  testStrtolPrefixes();
  testStrtolNoOverflowDetection();
  testStrtolEndptrOnFailure();
  testStrtoul();
  testAtoi();
  testAtob();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all numeric conversion checks passed\n");
  return 0;
}
