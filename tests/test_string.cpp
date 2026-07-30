// Tests for docs/spec/04-string-functions.md.
//
// Several checks here assert behaviour that is *wrong* with respect to C. That is
// deliberate: STR-8 requires reproducing two defects in the reference BIOS, and
// pinning them with tests means a well-meaning correction fails the build instead
// of silently changing compatibility.

#include <psx/mem.hpp>
#include <psx/string.hpp>

#include <cstdio>
#include <cstring>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectStr(const char* actual, const char* expected, std::string_view what) {
  if (actual == nullptr || std::strcmp(actual, expected) != 0) {
    std::printf("FAIL: %.*s (got \"%s\", want \"%s\")\n",
                static_cast<int>(what.size()), what.data(),
                actual == nullptr ? "(null)" : actual, expected);
    ++failures;
  }
}

// -- STR-3: signed comparison ------------------------------------------------

void testSignedComparison() {
  // The high-bit case is the whole point: strcmp is signed-char, memcmp is
  // unsigned-byte, so the same bytes compare in opposite directions.
  const char hi[2] = {static_cast<char>(0x80), 0};
  const char lo[2] = {static_cast<char>(0x01), 0};

  expect(psxStrcmp(hi, lo) < 0, "strcmp treats 0x80 as negative");
  expect(psxMemcmp(hi, lo, 1) > 0, "memcmp treats 0x80 as positive");
  expect(psxStrcmp(hi, lo) == -128 - 1, "strcmp returns the signed difference");

  expect(psxStrncmp(hi, lo, 1) < 0, "strncmp is signed too");

  // Ordinary ASCII ordering.
  expect(psxStrcmp("abc", "abc") == 0, "strcmp equal -> 0");
  expect(psxStrcmp("abc", "abd") == 'c' - 'd', "strcmp reports first diff");
  expect(psxStrcmp("ab", "abc") < 0, "strcmp shorter prefix sorts first");
  expect(psxStrcmp("abc", "ab") > 0, "strcmp longer sorts after its prefix");
}

// -- STR-4: null handling ----------------------------------------------------

void testNullHandling() {
  char buf[8] = "x";

  expect(psxStrcat(nullptr, "a") == nullptr, "strcat(null dst) -> null");
  expect(psxStrcat(buf, nullptr) == nullptr, "strcat(null src) -> null");
  expect(psxStrcpy(nullptr, "a") == nullptr, "strcpy(null dst) -> null");
  expect(psxStrcpy(buf, nullptr) == nullptr, "strcpy(null src) -> null");
  expect(psxStrncat(buf, nullptr, 4) == nullptr, "strncat(null src) -> null");
  expect(psxStrncpy(buf, nullptr, 4) == nullptr, "strncpy(null src) -> null");

  expect(psxStrlen(nullptr) == 0, "strlen(null) -> 0");
  expect(psxStrchr(nullptr, 'a') == nullptr, "strchr(null) -> null");
  expect(psxStrrchr(nullptr, 'a') == nullptr, "strrchr(null) -> null");

  // Three-way, and ±1 rather than a character difference.
  expect(psxStrcmp(nullptr, nullptr) == 0, "strcmp(null, null) -> 0");
  expect(psxStrcmp(nullptr, "a") == -1, "strcmp(null, p) -> exactly -1");
  expect(psxStrcmp("a", nullptr) == 1, "strcmp(p, null) -> exactly +1");
  expect(psxStrncmp(nullptr, nullptr, 4) == 0, "strncmp(null, null) -> 0");
  expect(psxStrncmp(nullptr, "a", 4) == -1, "strncmp(null, p) -> exactly -1");
  expect(psxStrncmp("a", nullptr, 4) == 1, "strncmp(p, null) -> exactly +1");

  // strspn/strcspn/strpbrk/strstr have no null check by design, so there is
  // nothing to test here beyond not adding one -- passing null would fault.
}

// -- STR-5: signed n ---------------------------------------------------------

void testSignedLength() {
  char buf[8];

  std::strcpy(buf, "ab");
  expect(psxStrncat(buf, "cd", -1) == buf, "strncat(n < 0) -> dst");
  expectStr(buf, "ab", "strncat(n < 0) appends nothing");

  std::strcpy(buf, "zzzz");
  expect(psxStrncpy(buf, "ab", -1) == buf, "strncpy(n < 0) -> dst");
  expectStr(buf, "zzzz", "strncpy(n < 0) copies nothing");

  expect(psxStrncmp("a", "b", 0) == 0, "strncmp(n = 0) -> 0");
  expect(psxStrncmp("a", "b", -3) == 0, "strncmp(n < 0) -> 0");
}

// -- STR-6: strncpy pads, strncat terminates ---------------------------------

void testBoundedCopies() {
  char buf[8];

  psxMemset(buf, 'Z', 8);
  psxStrncpy(buf, "ab", 5);
  expect(std::memcmp(buf, "ab\0\0\0", 5) == 0, "strncpy zero-pads to n");
  expect(buf[5] == 'Z', "strncpy writes no further than n");

  // Source at least n long: no terminator, by design.
  psxMemset(buf, 'Z', 8);
  psxStrncpy(buf, "abcdef", 3);
  expect(std::memcmp(buf, "abc", 3) == 0, "strncpy copies exactly n");
  expect(buf[3] == 'Z', "strncpy does not terminate when src fills n");

  std::strcpy(buf, "ab");
  psxStrncat(buf, "cdef", 2);
  expectStr(buf, "abcd", "strncat appends at most n and terminates");
}

// -- STR-7: strspn / strcspn -------------------------------------------------

void testSpans() {
  // These two are one branch apart in the reference; a swap would make each do
  // the other's job, so both directions are checked explicitly.
  expect(psxStrspn("aabbcc", "ab") == 4, "strspn counts members of the set");
  expect(psxStrspn("xabc", "ab") == 0, "strspn stops at a non-member");
  expect(psxStrspn("", "ab") == 0, "strspn of empty string -> 0");
  expect(psxStrspn("abc", "") == 0, "strspn with empty set -> 0");

  expect(psxStrcspn("xyzab", "ab") == 3, "strcspn counts non-members");
  expect(psxStrcspn("abc", "ab") == 0, "strcspn stops at a member");
  expect(psxStrcspn("", "ab") == 0, "strcspn of empty string -> 0");
  expect(psxStrcspn("abc", "") == 3, "strcspn with empty set -> whole string");
}

// -- STR-2: aliased names ----------------------------------------------------

void testSearchAndAliases() {
  const char s[] = "hello world";

  expect(psxStrchr(s, 'o') == s + 4, "strchr finds the first match");
  expect(psxStrchr(s, 'z') == nullptr, "strchr reports absence");
  expect(psxStrchr(s, 0) == s + 11, "strchr(0) finds the terminator");
  expect(psxStrchr(s, 0x16F) == s + 4, "strchr uses only the low byte of c");

  expect(psxStrrchr(s, 'o') == s + 7, "strrchr finds the last match");
  expect(psxStrrchr(s, 'z') == nullptr, "strrchr reports absence");
  expect(psxStrrchr(s, 0) == s + 11, "strrchr(0) finds the terminator");
  expect(psxStrrchr(s, 'h') == s, "strrchr can match the first character");

  // BSD names must resolve to the same behaviour as the ANSI ones.
  expect(psxIndex(s, 'o') == psxStrchr(s, 'o'), "index == strchr");
  expect(psxRindex(s, 'o') == psxStrrchr(s, 'o'), "rindex == strrchr");
}

// -- STR-8a: strpbrk defect --------------------------------------------------

void testStrpbrkDefect() {
  const char s[] = "hello";

  // Correct behaviour, which the reference does get right.
  expect(psxStrpbrk(s, "le") == s + 1, "strpbrk finds the first match");
  expect(psxStrpbrk(s, "o") == s + 4, "strpbrk finds a late match");

  // The defect: no match returns s, not null.
  expect(psxStrpbrk(s, "xyz") == s,
         "STR-8a: strpbrk with no match returns s, not null");
  expect(psxStrpbrk(s, "") == s,
         "STR-8a: strpbrk with an empty set returns s, not null");

  // Null comes back only for an empty subject.
  expect(psxStrpbrk("", "abc") == nullptr,
         "STR-8a: strpbrk of an empty string is the only null case");
}

// -- STR-8b: strstr defects --------------------------------------------------

void testStrstrDefects() {
  // Cases the reference handles correctly.
  const char h[] = "xabc";
  expect(psxStrstr(h, "ab") == h + 1, "strstr finds a multi-char needle");
  expect(psxStrstr(h, "xa") == h, "strstr matches at index 0");
  expect(psxStrstr(h, "zz") == nullptr, "strstr reports a genuine absence");

  // Defect 1: no backtracking. The match at index 1 is real but missed.
  const char aab[] = "aab";
  expect(std::strstr(aab, "ab") == aab + 1, "reference point: C finds it");
  expect(psxStrstr(aab, "ab") == nullptr,
         "STR-8b: strstr misses a match inside a failed candidate");

  // Defect 2: a single-character needle reports the start of the haystack.
  const char xa[] = "Xa";
  expect(std::strstr(xa, "a") == xa + 1, "reference point: C finds it at 1");
  expect(psxStrstr(xa, "a") == xa,
         "STR-8b: single-char needle returns the haystack start");
  // Still null when the character genuinely is not present.
  expect(psxStrstr(xa, "z") == nullptr,
         "STR-8b: single-char needle absent -> null");

  // Defect 3: an empty needle is null, not haystack.
  expect(psxStrstr(h, "") == nullptr,
         "STR-8b: empty needle -> null, not haystack");
  expect(psxStrstr("", "a") == nullptr, "strstr of an empty haystack -> null");
}

// -- ordinary behaviour ------------------------------------------------------

void testBasics() {
  char buf[16];

  expect(psxStrcpy(buf, "abc") == buf, "strcpy returns dst");
  expectStr(buf, "abc", "strcpy copies including the terminator");
  expect(psxStrlen(buf) == 3, "strlen counts");
  expect(psxStrlen("") == 0, "strlen of empty string");

  expect(psxStrcat(buf, "def") == buf, "strcat returns dst");
  expectStr(buf, "abcdef", "strcat appends");

  std::strcpy(buf, "");
  psxStrcat(buf, "abc");
  expectStr(buf, "abc", "strcat onto an empty destination");
}

}  // namespace

int main() {
  testSignedComparison();
  testNullHandling();
  testSignedLength();
  testBoundedCopies();
  testSpans();
  testSearchAndAliases();
  testStrpbrkDefect();
  testStrstrDefects();
  testBasics();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all string function checks passed\n");
  return 0;
}
