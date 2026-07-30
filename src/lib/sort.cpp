// Sorting and searching, A0(31h), A0(35h), A0(36h).
//
// Implements docs/spec/07-sort-and-search.md.

#include <psx/sort.hpp>

#include <psx/heap.hpp>
#include <psx/mem.hpp>
#include <psx/rom_section.hpp>

// SYS-11a: this whole file is ROM-resident, helpers included.
PSX_ROM_UNIT

namespace {

using Byte = unsigned char;

// Offsets are computed in 32 bits, matching the reference's `multu`. Widening to
// 64 bits would also pull a 64-bit multiply helper into a freestanding build that has
// no runtime library to supply one.
uint32_t byteOffset(int32_t index, int32_t width) {
  return static_cast<uint32_t>(index) * static_cast<uint32_t>(width);
}

Byte* elementAt(void* base, int32_t index, int32_t width) {
  return static_cast<Byte*>(base) + byteOffset(index, width);
}

const Byte* elementAt(const void* base, int32_t index, int32_t width) {
  return static_cast<const Byte*>(base) + byteOffset(index, width);
}

// Rounds toward zero, matching the reference's `bgez`/`+1`/`sra` sequence rather than
// the arithmetic shift a plain `/ 2` would compile to for negatives.
int32_t midpoint(int32_t lo, int32_t hi) {
  const int32_t sum = lo + hi;
  return sum >= 0 ? sum / 2 : (sum + 1) / 2;
}

// State the swap helper needs. The reference keeps the equivalents at fixed RAM
// addresses (0xA0009020 and 0xA0009024) so that its helper can take only indices;
// threading them through is the same thing without the globals.
struct SortContext {
  void* base;
  int32_t width;
  Byte* scratch;
};

// Three-way exchange through the heap-allocated scratch buffer, as the reference
// does. The buffer is why qsort needs a working heap at all.
void swapElements(const SortContext& ctx, int32_t i, int32_t j) {
  Byte* p = elementAt(ctx.base, i, ctx.width);
  Byte* q = elementAt(ctx.base, j, ctx.width);
  psxMemcpy(ctx.scratch, p, ctx.width);
  psxMemcpy(p, q, ctx.width);
  psxMemcpy(q, ctx.scratch, ctx.width);
}

// Middle-element pivot, Hoare two-pointer partition, recurse left and iterate right.
//
// Transcribed rather than replaced with an equivalent sort: the partition scheme
// determines the final order of elements the comparator calls equal, which is
// observable (SORT-6).
void sortRange(const SortContext& ctx, int32_t lo, int32_t hi,
               PsxCompare compar) {
  while (lo < hi) {
    swapElements(ctx, midpoint(lo, hi), hi);
    const Byte* pivot = elementAt(ctx.base, hi, ctx.width);

    int32_t i = lo - 1;
    int32_t j = hi;
    for (;;) {
      // The two scans test their conditions in the opposite order, which is not a
      // transcription slip: the reference compares before checking the bound going
      // up, and checks the bound before comparing coming down. That difference
      // changes how many comparator calls each scan makes.
      //
      // Incrementing before comparing means i starts at lo. compar(pivot, pivot) is
      // 0, which stops this scan at the pivot and keeps i from passing hi.
      do {
        ++i;
      } while (compar(elementAt(ctx.base, i, ctx.width), pivot) < 0 && i < j);
      do {
        --j;
      } while (i < j &&
               compar(elementAt(ctx.base, j, ctx.width), pivot) > 0);
      if (i >= j) {
        break;
      }
      swapElements(ctx, i, j);
    }

    swapElements(ctx, hi, i);
    sortRange(ctx, lo, i - 1, compar);
    lo = i + 1;
  }
}

}  // namespace

extern "C" {

void psxQsort(void* base, int32_t nel, int32_t width,
                           PsxCompare compar) {
  auto* scratch = static_cast<Byte*>(psxMalloc(width));
  if (scratch == nullptr) {
    // SORT-5: no sort, no error. Matching the silence matters -- a caller cannot
    // distinguish this from success on the console either.
    return;
  }
  const SortContext ctx{base, width, scratch};
  sortRange(ctx, 0, nel - 1, compar);
  psxFree(scratch);
}

void* psxLsearch(const void* key, void* base, int32_t last,
                              int32_t width, PsxCompare compar) {
  if (last < 0) {
    return nullptr;
  }
  Byte* cur = static_cast<Byte*>(base);
  // SORT-3: inclusive bound, so this runs last + 1 times. Not clamped.
  for (int32_t remaining = last;; --remaining) {
    // SORT-2: key first here, unlike the other two functions in this file.
    if (compar(key, cur) == 0) {
      return cur;
    }
    if (remaining <= 0) {
      return nullptr;
    }
    cur += width;
  }
}

void* psxBsearch(const void* key, const void* base, int32_t nel,
                              int32_t width, PsxCompare compar) {
  int32_t lo = 0;
  int32_t hi = nel;

  if (nel > 0) {
    do {
      const int32_t mid = midpoint(lo, hi);
      // SORT-4: the probe is at lo, not mid. This is the reference's defect and is
      // reproduced on purpose -- do not "fix" it, the tests assert these answers.
      const int32_t cmp = compar(elementAt(base, lo, width), key);
      if (cmp >= 0) {
        hi = mid;
      } else {
        lo = mid + 1;
      }
    } while (lo < hi);
  }

  // The reference performs this comparison unconditionally, which reads base[0] of an
  // empty array and base[nel] when the walk ran lo up to the end. HEAP-0: undefined
  // behaviour, so bounded here instead. Neither case can change an in-bounds result.
  if (lo >= nel) {
    return nullptr;
  }
  const Byte* candidate = elementAt(base, lo, width);
  if (compar(candidate, key) != 0) {
    return nullptr;
  }
  return const_cast<Byte*>(candidate);
}

}  // extern "C"
