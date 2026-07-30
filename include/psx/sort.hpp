#pragma once

// Sorting and searching, A0(31h), A0(35h), A0(36h).
//
// Implements docs/spec/07-sort-and-search.md.
//
// Three traps in this group, all inherited from the reference:
//
//   * The comparator argument order is different in each function. A comparator of
//     the usual `*a - *b` shape is not symmetric, so getting this wrong reverses the
//     comparison rather than failing loudly.
//   * psxLsearch's bound is an inclusive last index, not an element count.
//   * psxBsearch is not a working binary search. It halves the interval but always
//     compares the element at the low bound, so it finds a key only when the walk
//     happens to land on it. Reproduced deliberately; see SORT-4.

#include <stdint.h>

extern "C" {

// Returns negative, zero or positive. Which pointer is which depends on the caller --
// see the per-function notes below.
using PsxCompare = int32_t (*)(const void*, const void*);

// Sorts nel elements of width bytes in place.
//
// compar is called as compar(element, pivot).
//
// Requires a working heap: qsort allocates width bytes to swap through and, if that
// allocation fails, returns having done nothing and reported nothing (SORT-5).
void psxQsort(void* base, int32_t nel, int32_t width, PsxCompare compar);

// Linear scan over indices 0..last INCLUSIVE. A caller holding an element count must
// pass n - 1. A negative bound searches nothing.
//
// compar is called as compar(key, element) -- the opposite way round from the other
// two functions here.
//
// Returns the first element for which compar returns 0, or nullptr. Does not insert
// on failure, so this is C's lfind rather than lsearch.
void* psxLsearch(const void* key, void* base, int32_t last, int32_t width,
                 PsxCompare compar);

// Searches nel elements. compar is called as compar(element, key).
//
// NOT a binary search -- see the header comment and SORT-4. Reproduces the
// reference's behaviour, so it misses keys a correct bisection would find.
void* psxBsearch(const void* key, const void* base, int32_t nel, int32_t width,
                 PsxCompare compar);

}  // extern "C"
