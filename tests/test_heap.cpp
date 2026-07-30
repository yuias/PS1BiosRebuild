// Tests for docs/spec/06-heap-and-random.md.
//
// The block format is observable (the header sits at p - 4), so several tests read it
// back directly rather than only checking that allocations behave.

#include <psx/heap.hpp>
#include <psx/random.hpp>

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

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

// A generously aligned arena. InitHeap doubles as the per-test reset (HEAP-10).
alignas(4) unsigned char g_arena[4096];

void resetHeap(int32_t size = sizeof(g_arena)) {
  psxInitHeap(g_arena, size);
}

uint32_t headerOf(void* p) {
  uint32_t h;
  std::memcpy(&h, static_cast<unsigned char*>(p) - 4, sizeof(h));
  return h;
}

// -- RAND-1 ------------------------------------------------------------------

void testRandom() {
  psxSrand(1);
  // Hand-computed from the specified constants, so this catches a wrong multiplier,
  // a wrong increment, or the wrong bit field being returned.
  const uint32_t s1 = 1u * 0x41C64E6Du + 0x3039u;
  const uint32_t s2 = s1 * 0x41C64E6Du + 0x3039u;
  expectEq(psxRand(), static_cast<int32_t>((s1 >> 16) & 0x7FFF),
           "RAND-1: first value after srand(1)");
  expectEq(psxRand(), static_cast<int32_t>((s2 >> 16) & 0x7FFF),
           "RAND-1: second value");

  // Reseeding reproduces the sequence.
  psxSrand(12345);
  const int32_t a = psxRand();
  const int32_t b = psxRand();
  psxSrand(12345);
  expectEq(psxRand(), a, "RAND-1: srand reproduces the sequence");
  expectEq(psxRand(), b, "RAND-1: ...for the second value too");

  // Range is 15 bits.
  psxSrand(0);
  for (int i = 0; i < 500; ++i) {
    const int32_t v = psxRand();
    if (v < 0 || v > 32767) {
      expect(false, "RAND-1: value outside 0..32767");
      break;
    }
  }
}

// -- HEAP-2: block format ----------------------------------------------------

void testBlockFormat() {
  resetHeap();

  void* p = psxMalloc(10);
  expect(p != nullptr, "malloc returns a block");
  expect((reinterpret_cast<uintptr_t>(p) & 3) == 0, "HEAP-2: payload is 4-aligned");

  const uint32_t header = headerOf(p);
  expectEq(header & psx::kHeapSizeMask, 12,
           "HEAP-2: size is rounded up to a multiple of 4");
  expect((header & psx::kHeapAvailable) == 0,
         "HEAP-2: an allocated block has bit 0 clear");

  psxFree(p);
  expect((headerOf(p) & psx::kHeapAvailable) != 0,
         "HEAP-4: free sets bit 0");
  expectEq(headerOf(p) & psx::kHeapSizeMask, 12,
           "HEAP-4: free leaves the size alone");
}

// -- HEAP-4/5: free does not merge, malloc does ------------------------------

void testLazyCoalescing() {
  resetHeap();

  void* a = psxMalloc(16);
  void* b = psxMalloc(16);
  void* c = psxMalloc(16);
  expect(a && b && c, "three allocations succeed");

  psxFree(a);
  psxFree(b);

  // HEAP-4: free only flipped bits, so b's header is still where it was.
  expect((headerOf(b) & psx::kHeapAvailable) != 0,
         "HEAP-4: b is marked available");
  expectEq(headerOf(b) & psx::kHeapSizeMask, 16,
           "HEAP-4: free did not merge a into b");

  // HEAP-5: an allocation that walks over them merges the pair, so a request larger
  // than either block on its own now fits. 16 + 16 + 4 reclaimed header = 36.
  void* big = psxMalloc(36);
  expect(big == a, "HEAP-5: malloc merges the adjacent free blocks and reuses them");
  expectEq(headerOf(big) & psx::kHeapSizeMask, 36,
           "HEAP-5: the merged size includes the absorbed header word");

  psxFree(c);
  psxFree(big);
}

void testSplitLeavesRemainder() {
  resetHeap();

  void* a = psxMalloc(64);
  psxFree(a);

  // Re-allocating a smaller size splits the block; the remainder must stay usable.
  void* small = psxMalloc(8);
  expect(small == a, "a split reuses the front of the free block");
  expectEq(headerOf(small) & psx::kHeapSizeMask, 8, "the split block is exact");

  void* rest = psxMalloc(8);
  expect(rest != nullptr, "the remainder of the split is still allocatable");
  expect(rest != small, "the remainder is a distinct block");
}

// -- HEAP-6: exhaustion ------------------------------------------------------

void testExhaustion() {
  resetHeap();

  expect(psxMalloc(1 << 20) == nullptr,
         "HEAP-6: a request larger than the arena returns null");

  // The arena must still work afterwards.
  void* p = psxMalloc(16);
  expect(p != nullptr, "the heap survives a failed request");
  psxFree(p);

  // Fill it and confirm we eventually get null rather than wandering off.
  resetHeap(256);
  int count = 0;
  while (psxMalloc(16) != nullptr) {
    if (++count > 64) {
      expect(false, "HEAP-6: a 256-byte arena handed out more than it holds");
      break;
    }
  }
  expect(count > 0 && count <= 64, "HEAP-6: a small arena fills and then fails");
}

void testZeroSize() {
  resetHeap();
  void* p = psxMalloc(0);
  expect(p != nullptr, "HEAP-6: malloc(0) returns a valid pointer");
  expectEq(headerOf(p) & psx::kHeapSizeMask, 0, "malloc(0) block has size 0");
  psxFree(p);
}

void testReinitDiscards() {
  resetHeap();
  void* a = psxMalloc(32);
  expect(a != nullptr, "allocation before reinit");

  // HEAP-3: InitHeap is the only reset, and it drops everything outstanding.
  resetHeap();
  void* b = psxMalloc(32);
  expect(b == a, "HEAP-3: InitHeap discards outstanding allocations");
}

// -- HEAP-7: calloc ----------------------------------------------------------

void testCalloc() {
  resetHeap();

  auto* p = static_cast<unsigned char*>(psxCalloc(4, 8));
  expect(p != nullptr, "calloc returns a block");
  for (int i = 0; i < 32; ++i) {
    if (p[i] != 0) {
      expect(false, "calloc zeroes the block");
      break;
    }
  }
  expectEq(headerOf(p) & psx::kHeapSizeMask, 32, "calloc allocates n * size");
  psxFree(p);

  // HEAP-7: the product wraps. 0x10000 * 0x10000 is 0 in 32 bits, so this asks for
  // nothing and succeeds, rather than failing on an impossible size.
  resetHeap();
  void* q = psxCalloc(0x10000, 0x10000);
  expect(q != nullptr,
         "HEAP-7: an overflowing product wraps to 0 and succeeds");
  expectEq(headerOf(q) & psx::kHeapSizeMask, 0,
           "HEAP-7: the wrapped size is what gets allocated");
}

// -- HEAP-8: realloc ---------------------------------------------------------

void testRealloc() {
  resetHeap();

  // p == nullptr behaves as malloc.
  void* p = psxRealloc(nullptr, 16);
  expect(p != nullptr, "HEAP-8: realloc(null, n) allocates");
  expectEq(headerOf(p) & psx::kHeapSizeMask, 16, "...with the requested size");

  // Contents survive a move.
  std::memcpy(p, "abcdefgh", 8);
  void* grown = psxRealloc(p, 512);
  expect(grown != nullptr, "realloc can grow");
  expect(std::memcmp(grown, "abcdefgh", 8) == 0,
         "HEAP-8: realloc preserves the old contents");

  // Shrinking keeps the pointer, since the block is already big enough.
  void* shrunk = psxRealloc(grown, 8);
  expect(shrunk == grown, "HEAP-8: shrinking reuses the block");

  // size == 0 frees and returns null -- the reference returns an uninitialised stack
  // slot here, which HEAP-0 says not to reproduce.
  expect(psxRealloc(shrunk, 0) == nullptr,
         "HEAP-8: realloc(p, 0) returns null, not garbage");
}

void testReallocGrowsInPlace() {
  resetHeap();

  void* a = psxMalloc(16);
  void* b = psxMalloc(16);
  expect(a && b, "two adjacent allocations");
  psxFree(b);

  // b is available and directly after a, so a can absorb it without moving.
  void* grown = psxRealloc(a, 32);
  expect(grown == a, "HEAP-8: realloc grows in place when it can");
  expect((headerOf(grown) & psx::kHeapSizeMask) >= 32,
         "...and the block really is large enough");
}

}  // namespace

int main() {
  testRandom();
  testBlockFormat();
  testLazyCoalescing();
  testSplitLeavesRemainder();
  testExhaustion();
  testZeroSize();
  testReinitDiscards();
  testCalloc();
  testRealloc();
  testReallocGrowsInPlace();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all heap and random checks passed\n");
  return 0;
}
