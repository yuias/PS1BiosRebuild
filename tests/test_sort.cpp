// Tests for docs/spec/07-sort-and-search.md.
//
// psxBsearch is not a working binary search (SORT-4). The tests below assert the
// reference's answers, including the lookups it gets wrong, so replacing it with a
// correct bisection fails the build.

#include <psx/heap.hpp>
#include <psx/sort.hpp>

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

alignas(4) unsigned char g_arena[2048];

void resetHeap() { psxInitHeap(g_arena, sizeof(g_arena)); }

int g_compareCalls = 0;

int32_t compareInt(const void* a, const void* b) {
  ++g_compareCalls;
  int x;
  int y;
  std::memcpy(&x, a, sizeof(x));
  std::memcpy(&y, b, sizeof(y));
  return x - y;
}

bool isSorted(const int* v, int n) {
  for (int i = 1; i < n; ++i) {
    if (v[i - 1] > v[i]) {
      return false;
    }
  }
  return true;
}

// -- SORT-6: qsort -----------------------------------------------------------

void testQsort() {
  resetHeap();

  int v[] = {5, 3, 9, 1, 7, 2, 8, 6, 4, 0};
  psxQsort(v, 10, sizeof(int), compareInt);
  expect(isSorted(v, 10), "qsort sorts");

  // Argument order is observable through the comparator: compar(element, pivot) with
  // `x - y` ascends. If the operands were swapped this would come out descending.
  expect(v[0] == 0 && v[9] == 9, "SORT-2: qsort ascends with `x - y`");

  // Already sorted, reverse sorted, and degenerate sizes.
  int asc[] = {1, 2, 3, 4, 5};
  psxQsort(asc, 5, sizeof(int), compareInt);
  expect(isSorted(asc, 5), "qsort on already-sorted input");

  int desc[] = {5, 4, 3, 2, 1};
  psxQsort(desc, 5, sizeof(int), compareInt);
  expect(isSorted(desc, 5), "qsort on reverse-sorted input");

  int dup[] = {2, 1, 2, 1, 2, 1};
  psxQsort(dup, 6, sizeof(int), compareInt);
  expect(isSorted(dup, 6), "qsort with many duplicates");

  int one[] = {42};
  psxQsort(one, 1, sizeof(int), compareInt);
  expect(one[0] == 42, "qsort of one element");

  int none[] = {7};
  psxQsort(none, 0, sizeof(int), compareInt);
  expect(none[0] == 7, "qsort of zero elements touches nothing");

  // Wider elements exercise the scratch buffer.
  struct Pair {
    int key;
    int tag;
  };
  Pair pairs[] = {{3, 30}, {1, 10}, {2, 20}};
  psxQsort(pairs, 3, sizeof(Pair), compareInt);
  expect(pairs[0].key == 1 && pairs[0].tag == 10,
         "qsort moves whole elements, not just the compared field");
  expect(pairs[2].key == 3 && pairs[2].tag == 30, "...for the last one too");
}

// -- SORT-5: qsort needs the heap --------------------------------------------

void testQsortWithoutHeap() {
  // An arena too small for even the scratch buffer, so malloc fails.
  static unsigned char tiny[4];
  psxInitHeap(tiny, sizeof(tiny));

  int v[] = {3, 1, 2};
  psxQsort(v, 3, sizeof(int), compareInt);
  expect(v[0] == 3 && v[1] == 1 && v[2] == 2,
         "SORT-5: qsort silently does nothing when the allocation fails");

  resetHeap();
}

void testQsortReleasesScratch() {
  resetHeap();

  void* before = psxMalloc(8);
  psxFree(before);

  int v[] = {2, 1};
  psxQsort(v, 2, sizeof(int), compareInt);

  // The scratch buffer must be freed, so the same block is available again.
  void* after = psxMalloc(8);
  expect(after == before, "SORT-5: qsort frees its scratch buffer");
}

// -- SORT-3: lsearch -----------------------------------------------------------

void testLsearch() {
  int v[] = {10, 20, 30, 40};
  int key = 30;

  // The bound is an inclusive last index, so 3 covers all four elements.
  void* found = psxLsearch(&key, v, 3, sizeof(int), compareInt);
  expect(found == &v[2], "SORT-3: lsearch finds an element within the bound");

  // A bound of 1 covers only indices 0 and 1, so 30 is out of range.
  expect(psxLsearch(&key, v, 1, sizeof(int), compareInt) == nullptr,
         "SORT-3: the bound is respected");

  // 0 covers exactly index 0.
  int first = 10;
  expect(psxLsearch(&first, v, 0, sizeof(int), compareInt) == &v[0],
         "SORT-3: a bound of 0 searches one element");

  // Negative searches nothing, even for a key that is present.
  expect(psxLsearch(&first, v, -1, sizeof(int), compareInt) == nullptr,
         "SORT-3: a negative bound searches nothing");

  // Comparison count confirms the inclusive convention: bound 3 is four calls.
  g_compareCalls = 0;
  int absent = 99;
  psxLsearch(&absent, v, 3, sizeof(int), compareInt);
  expect(g_compareCalls == 4,
         "SORT-3: a bound of 3 makes four comparisons, not three");

  // SORT-2: lsearch passes the key first. `x - y` is zero either way for a match, so
  // this is checked via a comparator that only matches one orientation.
  struct OneWay {
    static int32_t compare(const void* a, const void* b) {
      int x;
      int y;
      std::memcpy(&x, a, sizeof(x));
      std::memcpy(&y, b, sizeof(y));
      // Matches only when the first argument is the key sentinel.
      return (x == -1 && y == 20) ? 0 : 1;
    }
  };
  int sentinel = -1;
  expect(psxLsearch(&sentinel, v, 3, sizeof(int), OneWay::compare) == &v[1],
         "SORT-2: lsearch calls compar(key, element)");
}

// -- SORT-4: bsearch reproduces the reference's defect -----------------------

void testBsearchDefect() {
  int v[] = {10, 20, 30, 40, 50, 60, 70, 80};
  const int n = 8;

  // The first comparison is against v[0], which drives hi down to 0, so a key equal
  // to the first element is always found.
  int k0 = 10;
  expect(psxBsearch(&k0, v, n, sizeof(int), compareInt) == &v[0],
         "SORT-4: a key equal to the first element is found");

  // The exact outcome for every key present in this array. Only three of the eight
  // are found; the rest are missed even though the array is sorted and they are all
  // there. Pinning the whole table rather than a count means any change to the walk
  // shows up here, in either direction.
  struct Expectation {
    int key;
    int index;  // -1 for "reported absent"
  };
  const Expectation expected[] = {
      {10, 0}, {20, -1}, {30, -1}, {40, -1},
      {50, -1}, {60, 5}, {70, -1}, {80, 7},
  };
  for (const Expectation& e : expected) {
    int key = e.key;
    void* p = psxBsearch(&key, v, n, sizeof(int), compareInt);
    const int got = p == nullptr
                        ? -1
                        : static_cast<int>(static_cast<int*>(p) - v);
    if (got != e.index) {
      std::printf("FAIL: SORT-4: key %d -> index %d, expected %d\n", e.key, got,
                  e.index);
      ++failures;
    }
  }

  // Absent keys are never reported as found.
  int absent[] = {5, 15, 25, 99};
  for (int key : absent) {
    expect(psxBsearch(&key, v, n, sizeof(int), compareInt) == nullptr,
           "SORT-4: an absent key is not reported");
  }

  // Deviation: bounded accesses. An empty array must not read v[0].
  int any = 10;
  expect(psxBsearch(&any, v, 0, sizeof(int), compareInt) == nullptr,
         "SORT-4 deviation: nel == 0 returns null without reading the array");

  // A key above everything drives lo up to nel; that must not read v[nel].
  int high = 1000;
  expect(psxBsearch(&high, v, n, sizeof(int), compareInt) == nullptr,
         "SORT-4 deviation: a key past the end returns null, not v[nel]");

  // Single element, both hit and miss.
  int one[] = {7};
  int seven = 7;
  int eight = 8;
  expect(psxBsearch(&seven, one, 1, sizeof(int), compareInt) == &one[0],
         "bsearch on a single element, present");
  expect(psxBsearch(&eight, one, 1, sizeof(int), compareInt) == nullptr,
         "bsearch on a single element, absent");
}

}  // namespace

int main() {
  testQsort();
  testQsortWithoutHeap();
  testQsortReleasesScratch();
  testLsearch();
  testBsearchDefect();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all sort and search checks passed\n");
  return 0;
}
