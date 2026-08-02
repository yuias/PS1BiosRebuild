// Tests for docs/spec/44-kernel-allocator.md.
//
// KMEM-8: there is no hardware here, so this covers the whole group.

#include <psx/kernel_heap.hpp>

#include <cstdint>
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

// The heap. Word-aligned, and one word before it is reserved: KMEM-6 writes the first
// block's tag at `cursor - 4`, and on the first carve the cursor is base + 4, so nothing
// below base is touched -- but a test that got that wrong should corrupt a guard rather
// than the harness.
alignas(4) uint8_t g_guard[16];
alignas(4) uint8_t g_heap[512];

void initHeap(int32_t size) {
  std::memset(g_guard, 0xA5, sizeof(g_guard));
  std::memset(g_heap, 0xCC, sizeof(g_heap));
  psxSysInitMemory(g_heap, size);
}

uint32_t tagOf(void* p) {
  return *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(p) - 4);
}

bool isFailure(void* p) {
  return p == nullptr || reinterpret_cast<uintptr_t>(p) == kPsxKernelMallocFailed;
}

// -- KMEM-3, KMEM-7a: the region -----------------------------------------------------

void testInitRecordsTheRegion() {
  initHeap(256);
  expectEq(psxKernelHeapCursor(), static_cast<long>(reinterpret_cast<uintptr_t>(g_heap)),
           "KMEM-3: the cursor starts at base");
  // KMEM-3: four bytes past the rounded end, which is what makes KMEM-6's available space
  // come out at size - 4.
  expectEq(psxKernelHeapLimit(),
           static_cast<long>(reinterpret_cast<uintptr_t>(g_heap) + 256 + 4),
           "KMEM-3: and the limit is base + size + 4");
  expectEq(psxKernelHeapCarved(), 0, "KMEM-3: nothing is carved yet");
  // KMEM-3a: the reference stores a zero at base here and ours does not, because the
  // first allocation overwrites it before anything reads it.
  expectEq(g_heap[0], 0xCC, "KMEM-3a: the dead zero at base is not written");
}

// KMEM-7a: runs FIRST, before anything calls psxSysInitMemory, because the state it is
// about is the one a machine boots with -- every word zero. Nothing in the image calls
// the init, so this is what the allocator actually does on an unmodified BIOS.
void testAnUninitialisedHeapIsInert() {
  expect(psxKernelMalloc(16) == nullptr, "KMEM-7a: an uninitialised heap answers 0");
  expect(psxKernelMalloc(0) == nullptr, "KMEM-7a: for any size");
  expectEq(psxKernelHeapCarved(), 0, "KMEM-7a: and nothing was carved");
}

// -- KMEM-4: allocation ------------------------------------------------------------------

void testTheFirstAllocationIsAlwaysAnExactFit() {
  initHeap(256);
  void* a = psxKernelMalloc(16);
  expect(!isFailure(a), "KMEM-4: the first allocation succeeds");
  // KMEM-2: allocated, so bit 0 is clear, and the tag is the rounded size.
  expectEq(tagOf(a), 16, "KMEM-2: the tag is the size with bit 0 clear");
  // KMEM-6 carves exactly the request, so the block it leaves is exactly what the scan
  // then asks for -- the very first allocation always takes the exact-fit path, and the
  // split path is reachable only from a block that was freed and merged.
  expectEq(reinterpret_cast<uintptr_t>(a) - reinterpret_cast<uintptr_t>(g_heap), 4,
           "KMEM-4: the tag is at base and the data one word past it");
}

void testTheRoundingIsToFourBytes() {
  initHeap(256);
  void* a = psxKernelMalloc(13);
  expect(!isFailure(a), "KMEM-5: it succeeds");
  expectEq(tagOf(a), 16, "KMEM-5: 13 becomes 16");

  initHeap(256);
  void* b = psxKernelMalloc(16);
  expectEq(tagOf(b), 16, "KMEM-5: and 16 stays 16");
}

void testASecondAllocationCarvesItsOwnBlock() {
  initHeap(256);
  void* a = psxKernelMalloc(16);
  void* b = psxKernelMalloc(32);
  expect(!isFailure(b), "KMEM-4: the second succeeds");
  expectEq(tagOf(b), 32, "KMEM-4: with its own size");
  expect(reinterpret_cast<uintptr_t>(b) > reinterpret_cast<uintptr_t>(a),
         "KMEM-4: and it is past the first");
  // KMEM-4: both success paths leave the rover on the block just handed out.
  expectEq(psxKernelHeapRover(), reinterpret_cast<uintptr_t>(b) - 4,
           "KMEM-4: the rover is left on the block just handed out");
}

void testTheSplitPathNeedsAFreedBlock() {
  initHeap(256);
  void* a = psxKernelMalloc(32);
  psxKernelMalloc(16);
  psxKernelFree(a);
  // The rover is past `a`, so this scan reaches the sentinel, wraps, and finds a's
  // 32-byte free block -- which is bigger than the request, so it splits.
  void* c = psxKernelMalloc(16);
  expect(!isFailure(c), "KMEM-4: it succeeds");
  expectEq(reinterpret_cast<uintptr_t>(c), reinterpret_cast<uintptr_t>(a),
           "KMEM-4: reusing the freed block");
  expectEq(tagOf(c), 16, "KMEM-4: at the requested size");
  // KMEM-4: the remainder is 32 - 16 - 4 bytes and is still free.
  const uint32_t remainder =
      *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(c) + 16);
  expectEq(remainder, (32u - 16u - 4u) | 1u, "KMEM-4: and the remainder stays free");
}

void testAnExactFitTakesTheWholeBlock() {
  initHeap(256);
  void* a = psxKernelMalloc(32);
  psxKernelMalloc(16);
  psxKernelFree(a);
  // KMEM-4: the freed block is exactly 32 bytes, so asking for 32 takes it whole rather
  // than splitting it.
  void* c = psxKernelMalloc(32);
  expectEq(reinterpret_cast<uintptr_t>(c), reinterpret_cast<uintptr_t>(a),
           "KMEM-4: the exact fit reuses the block");
  expectEq(tagOf(c), 32, "KMEM-4: whole, with bit 0 cleared");
}

// -- KMEM-4a: free ------------------------------------------------------------------------

void testFreeSetsOneBitAndNothingElse() {
  initHeap(256);
  void* a = psxKernelMalloc(16);
  const uintptr_t roverBefore = psxKernelHeapRover();
  const uintptr_t cursorBefore = psxKernelHeapCursor();
  psxKernelFree(a);
  // KMEM-4a: one bit, and it does not touch the rover or the cursor.
  expectEq(tagOf(a), 16 | 1, "KMEM-4a: the free bit is set");
  expectEq(psxKernelHeapRover(), static_cast<long>(roverBefore),
           "KMEM-4a: the rover is untouched");
  expectEq(psxKernelHeapCursor(), static_cast<long>(cursorBefore),
           "KMEM-4a: and so is the cursor");
}

void testAFreedBlockIsFoundAfterTheScanWraps() {
  initHeap(256);
  void* a = psxKernelMalloc(16);
  psxKernelMalloc(16);
  psxKernelFree(a);
  // KMEM-4a: free does nothing but set a bit, and the rover is past `a` -- so the next
  // request walks to the end of the heap, spends one of its two retries resetting the
  // rover, and only then finds it. The wrap happens inside the same call, so the cost is
  // a rescan rather than the block being lost.
  void* c = psxKernelMalloc(16);
  expectEq(reinterpret_cast<uintptr_t>(c), reinterpret_cast<uintptr_t>(a),
           "KMEM-4a: the freed block is reused, after the wrap");
}

// -- KMEM-4: merging ----------------------------------------------------------------------

void testTwoAdjacentFreeBlocksMergeDuringAScan() {
  initHeap(256);
  void* a = psxKernelMalloc(16);
  void* b = psxKernelMalloc(16);
  psxKernelMalloc(16);
  psxKernelFree(a);
  psxKernelFree(b);
  // KMEM-4: forward-only merging, and only while a request is being served. A request too
  // big for either block alone but small enough for the pair proves it happened.
  void* big = psxKernelMalloc(32);
  expect(!isFailure(big), "KMEM-4: a request spanning two freed blocks succeeds");
  expectEq(reinterpret_cast<uintptr_t>(big), reinterpret_cast<uintptr_t>(a),
           "KMEM-4: at the first of the two, which absorbed the second");
}

// -- KMEM-4c: the two failure values --------------------------------------------------

void testAFullHeapAnswersOneOfTwoValues() {
  initHeap(64);
  // Fill it. KMEM-6's carve can only take min(heapSize, req), so once the region is spent
  // every further request fails.
  int32_t guard = 0;
  void* last = nullptr;
  for (;;) {
    void* p = psxKernelMalloc(16);
    if (isFailure(p)) {
      last = p;
      break;
    }
    guard += 1;
    if (guard > 64) {
      expect(false, "KMEM-4c: the heap never filled");
      return;
    }
  }
  // KMEM-4c: both are "failed", and a caller cannot tell which with one comparison.
  expect(last == nullptr || reinterpret_cast<uintptr_t>(last) == kPsxKernelMallocFailed,
         "KMEM-4c: failure is 0 or -1");
}

void testTheSentinelPathAnswersMinusOne() {
  initHeap(32);
  // One allocation takes what the heap has; the next walks to the sentinel as an
  // allocated block, which is KMEM-4c's second path.
  psxKernelMalloc(16);
  void* p = psxKernelMalloc(16);
  expect(isFailure(p), "KMEM-4c: the second fails");
  expectEq(reinterpret_cast<uintptr_t>(p), static_cast<long>(kPsxKernelMallocFailed),
           "KMEM-4c: and it answers -1, not 0");
}

// -- KMEM-7: two heaps ---------------------------------------------------------------------

void testItDoesNotTouchTheGuard() {
  initHeap(256);
  for (int32_t i = 0; i < 8; ++i) {
    void* p = psxKernelMalloc(16);
    if (isFailure(p)) {
      break;
    }
  }
  for (uint32_t i = 0; i < sizeof(g_guard); ++i) {
    if (g_guard[i] != 0xA5) {
      expect(false, "KMEM-3: nothing below base was written");
      return;
    }
  }
}

}  // namespace

int main() {
  // KMEM-7a first: it is about the state before any init runs.
  testAnUninitialisedHeapIsInert();
  testInitRecordsTheRegion();

  testTheFirstAllocationIsAlwaysAnExactFit();
  testTheRoundingIsToFourBytes();
  testASecondAllocationCarvesItsOwnBlock();
  testTheSplitPathNeedsAFreedBlock();
  testAnExactFitTakesTheWholeBlock();

  testFreeSetsOneBitAndNothingElse();
  testAFreedBlockIsFoundAfterTheScanWraps();
  testTwoAdjacentFreeBlocksMergeDuringAScan();

  testAFullHeapAnswersOneOfTwoValues();
  testTheSentinelPathAnswersMinusOne();
  testItDoesNotTouchTheGuard();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all kernel heap tests passed\n");
  return 0;
}
