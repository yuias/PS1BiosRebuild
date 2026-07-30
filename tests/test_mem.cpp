// Tests for docs/spec/03-memory-primitives.md.
//
// The interesting cases are the ones where the BIOS deviates from standard C:
// signed lengths, per-function null tolerance, and the return value for a
// degenerate length. Those are the requirements a from-memory reimplementation
// would get wrong, so they carry the most tests.

#include <psx/mem.hpp>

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

void expectBytes(const void* actual, const void* expected, int n,
                 std::string_view what) {
  if (std::memcmp(actual, expected, static_cast<size_t>(n)) != 0) {
    std::printf("FAIL: %.*s (content mismatch)\n",
                static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

// -- MEM-1: argument order ---------------------------------------------------

void testArgumentOrder() {
  // The single most consequential difference in this group: bcopy takes the
  // source first, memcpy the destination.
  char src[] = "abcdef";
  char dst[8] = {};

  void* r = psxBcopy(src, dst, 6);
  expectBytes(dst, "abcdef", 6, "bcopy copies src -> dst");
  expect(r == src, "bcopy returns src");

  char dst2[8] = {};
  void* r2 = psxMemcpy(dst2, src, 6);
  expectBytes(dst2, "abcdef", 6, "memcpy copies src -> dst");
  expect(r2 == dst2, "memcpy returns dst");
}

// -- MEM-2: signed length ----------------------------------------------------

void testSignedLength() {
  // A negative count reinterpreted as unsigned would be a 4 GiB transfer. The
  // guard has to be a signed comparison.
  char dst[4] = {'w', 'x', 'y', 'z'};
  const char src[4] = {'a', 'b', 'c', 'd'};

  psxMemcpy(dst, src, -1);
  expectBytes(dst, "wxyz", 4, "memcpy with n = -1 copies nothing");

  psxMemcpy(dst, src, 0);
  expectBytes(dst, "wxyz", 4, "memcpy with n = 0 copies nothing");

  char fill[4] = {'w', 'x', 'y', 'z'};
  psxMemset(fill, '!', -5);
  expectBytes(fill, "wxyz", 4, "memset with n = -5 writes nothing");

  psxBzero(fill, -5);
  expectBytes(fill, "wxyz", 4, "bzero with n = -5 writes nothing");

  expect(psxMemcmp("aaaa", "bbbb", -1) == 0, "memcmp with n < 0 returns 0");
  expect(psxMemchr("abc", 'b', -1) == nullptr, "memchr with n < 0 returns null");
}

// -- MEM-3: null tolerance ---------------------------------------------------

void testNullTolerance() {
  char buf[4] = {};

  // Checked pointers.
  expect(psxBcopy(nullptr, buf, 4) == nullptr, "bcopy(null src) -> null");
  expect(psxMemcpy(nullptr, buf, 4) == nullptr, "memcpy(null dst) -> null");
  expect(psxMemmove(nullptr, buf, 4) == nullptr, "memmove(null dst) -> null");
  expect(psxBzero(nullptr, 4) == nullptr, "bzero(null dst) -> null");
  expect(psxMemset(nullptr, 0, 4) == nullptr, "memset(null dst) -> null");
  expect(psxMemchr(nullptr, 0, 4) == nullptr, "memchr(null s) -> null");

  // Comparisons check both sides.
  expect(psxBcmp(nullptr, buf, 4) == 0, "bcmp(null, p) -> 0");
  expect(psxBcmp(buf, nullptr, 4) == 0, "bcmp(p, null) -> 0");
  expect(psxMemcmp(nullptr, buf, 4) == 0, "memcmp(null, p) -> 0");
  expect(psxMemcmp(buf, nullptr, 4) == 0, "memcmp(p, null) -> 0");

  // The *unchecked* pointer stays unchecked. With n == 0 nothing is
  // dereferenced, so these must return the pointer rather than null.
  expect(psxMemcpy(buf, nullptr, 0) == buf,
         "memcpy does not check src: returns dst");
  expect(psxBcopy(buf, nullptr, 0) == buf,
         "bcopy does not check dst: returns src");
}

// -- MEM-4: return value for a degenerate length -----------------------------

void testDegenerateLengthReturns() {
  char buf[4] = {};

  // Copies hand back their pointer...
  expect(psxBcopy(buf, buf, 0) == buf, "bcopy(n = 0) -> src");
  expect(psxMemcpy(buf, buf, 0) == buf, "memcpy(n = 0) -> dst");
  expect(psxMemmove(buf, buf, 0) == buf, "memmove(n = 0) -> dst");

  // ...but the fills return null, which is where C's memset differs.
  expect(psxBzero(buf, 0) == nullptr, "bzero(n = 0) -> null, not dst");
  expect(psxMemset(buf, 0, 0) == nullptr, "memset(n = 0) -> null, not dst");

  // Non-degenerate lengths do return the destination.
  expect(psxBzero(buf, 4) == buf, "bzero(n > 0) -> dst");
  expect(psxMemset(buf, 0, 4) == buf, "memset(n > 0) -> dst");
}

// -- MEM-5: overlap ----------------------------------------------------------

void testOverlap() {
  // src < dst && dst < src + n: the case a forward copy corrupts.
  char a[8] = {'1', '2', '3', '4', '5', 0, 0, 0};
  psxMemmove(a + 2, a, 5);
  expectBytes(a, "1212345", 7, "memmove handles src < dst overlap");

  // dst < src: forward is safe and must be used.
  char b[8] = {'1', '2', '3', '4', '5', '6', '7', 0};
  psxMemmove(b, b + 2, 5);
  expectBytes(b, "3456767", 7, "memmove handles dst < src overlap");

  // Exactly adjacent, not overlapping.
  char c[8] = {'a', 'b', 'c', 'd', 0, 0, 0, 0};
  psxMemmove(c + 4, c, 4);
  expectBytes(c, "abcdabcd", 8, "memmove with adjacent ranges");

  // Same pointer.
  char d[4] = {'w', 'x', 'y', 'z'};
  expect(psxMemmove(d, d, 4) == d, "memmove(dst == src) returns dst");
  expectBytes(d, "wxyz", 4, "memmove(dst == src) leaves content alone");
}

// -- MEM-6: comparison result ------------------------------------------------

void testComparisonResult() {
  // Unsigned-byte difference, not a normalised sign. A signed-char
  // implementation would get the 0x80-vs-0x01 case backwards.
  const unsigned char hi[1] = {0x80};
  const unsigned char lo[1] = {0x01};

  expect(psxMemcmp(hi, lo, 1) == 0x80 - 0x01,
         "memcmp returns the unsigned-byte difference");
  expect(psxMemcmp(lo, hi, 1) == 0x01 - 0x80,
         "memcmp difference is signed in the other direction");
  expect(psxMemcmp(hi, lo, 1) > 0, "0x80 compares greater than 0x01");

  expect(psxMemcmp("abc", "abc", 3) == 0, "memcmp equal -> 0");
  expect(psxMemcmp("abc", "abd", 3) == 'c' - 'd', "memcmp reports first diff");
  expect(psxMemcmp("abc", "abd", 2) == 0, "memcmp respects n");

  // bcmp and memcmp are the same function as far as callers can tell.
  expect(psxBcmp(hi, lo, 1) == psxMemcmp(hi, lo, 1),
         "bcmp and memcmp agree");
}

// -- ordinary behaviour ------------------------------------------------------

void testBasics() {
  char buf[8];

  psxMemset(buf, 0xAB, 8);
  for (char byte : buf) {
    expect(static_cast<unsigned char>(byte) == 0xAB, "memset fills every byte");
  }

  // Only the low byte of c is used.
  psxMemset(buf, 0x1FF, 4);
  expect(static_cast<unsigned char>(buf[0]) == 0xFF,
         "memset uses only the low byte of c");

  psxBzero(buf, 8);
  for (char byte : buf) {
    expect(byte == 0, "bzero clears every byte");
  }

  const char s[] = "hello";
  expect(psxMemchr(s, 'l', 5) == s + 2, "memchr finds the first match");
  expect(psxMemchr(s, 'z', 5) == nullptr, "memchr reports absence");
  expect(psxMemchr(s, 'o', 4) == nullptr, "memchr respects n");
  // 0x16C truncates to 'l', which first occurs at index 2.
  expect(psxMemchr(s, 0x16C, 5) == s + 2,
         "memchr uses only the low byte of c");
}

}  // namespace

int main() {
  testArgumentOrder();
  testSignedLength();
  testNullTolerance();
  testDegenerateLengthReturns();
  testOverlap();
  testComparisonResult();
  testBasics();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all memory primitive checks passed\n");
  return 0;
}
