# Specification: Sorting and Searching

Derived from `docs/analysis/09-sort-and-search.md`. `HEAP-0` governs which reference
defects are reproduced.

## SORT-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(31h)` | `qsort` | `void (void* base, int32_t nel, int32_t width, Compare compar)` |
| `A0(35h)` | `lsearch` | `void* (const void* key, void* base, int32_t last, int32_t width, Compare compar)` |
| `A0(36h)` | `bsearch` | `void* (const void* key, const void* base, int32_t nel, int32_t width, Compare compar)` |

`Compare` is `int32_t (*)(const void*, const void*)`.

## SORT-2: The comparator argument order differs per function

| Function | Call |
| --- | --- |
| `lsearch` | `compar(key, element)` |
| `bsearch` | `compar(element, key)` |
| `qsort` | `compar(element, pivot)` |

These must be matched exactly. A caller's comparator is usually `*a - *b`, which is
not symmetric, so swapping the operands reverses the meaning of the result — an
ascending sort becomes descending, and a search compares the wrong way round.

## SORT-3: `lsearch`'s bound is an inclusive last index

`lsearch` compares elements at indices `0` through `last` inclusive: `last = 3`
performs four comparisons, `last = 0` performs one, and a negative value performs
none and returns `nullptr`.

The parameter is named `last` rather than `nel` in our declaration so the convention
is visible at the call site. Callers holding an element count must pass `n - 1`.

This is not clamped. Every value of `last` behaves consistently under the inclusive
reading, and clamping would change the comparison count for a caller using the
convention correctly.

It returns the address of the first element for which `compar` returns `0`, or
`nullptr`. It does **not** insert the key on failure, so it behaves as C's `lfind`
despite the slot name.

## SORT-4: `bsearch` probes `lo`, not `mid` — reproduced

The reference halves the interval with `mid = (lo + hi) / 2` but always compares the
element at `lo`:

```
lo = 0; hi = nel
if (nel > 0) {
    do {
        mid = (lo + hi) / 2
        cmp = compar(base + width*lo, key)
        if (cmp >= 0) hi = mid; else lo = mid + 1
    } while (lo < hi)
}
cmp = compar(base + width*lo, key)
return cmp == 0 ? base + width*lo : nullptr
```

This is not a working binary search, and it is reproduced: `HEAP-0`, observable
result. Which keys it finds is a deterministic function of the input, so software
built against it saw exactly this.

Do not replace it with a correct bisection. The tests assert the reference's answers,
including the ones a correct implementation would get right.

### Deviation: accesses stay inside the array

Two paths in the reference read out of bounds — the final comparison when `nel == 0`,
and the final comparison when the walk drives `lo` up to `nel`. `HEAP-0`, undefined
behaviour: not reproduced. Both cases return `nullptr` instead.

Neither changes an in-bounds result. The only outcomes the reads can produce are a
spurious match on memory outside the array, returning a pointer no caller can use.

## SORT-5: `qsort` requires a working heap

`qsort` allocates `width` bytes to swap through, and **returns without sorting if the
allocation fails** — no error, no partial sort. That happens when `InitHeap` has not
run or the arena is exhausted.

This is reproduced, including the silence: a caller cannot distinguish "sorted" from
"heap unavailable" any more than it could on the console. The allocation is freed
before returning.

## SORT-6: `qsort`'s algorithm

```
if (nel < 1) return                     # hi = nel - 1, and lo < hi fails
sortRange(0, nel - 1):
  loop:
    if (!(lo < hi)) return
    mid = (lo + hi) / 2                 # rounded toward zero
    swap(mid, hi)
    i = lo - 1; j = hi
    partition:
        do { i++ } while (compar(base[i], base[hi]) <  0 && i < j)
        do { j-- } while (compar(base[j], base[hi]) >  0 && i < j)
        if (i < j) { swap(i, j); goto partition }
    swap(hi, i)
    sortRange(lo, i - 1)
    lo = i + 1
    goto loop
```

The scheme is specified rather than left free because two things about it are
observable:

- **The final order of elements the comparator calls equal.** Quicksort is not
  stable, and which of several equal elements ends up where is fully determined by
  the partition scheme.
- **The sequence of comparator calls**, for a comparator with side effects.

`nel` here is an element **count**, unlike `lsearch`'s inclusive bound.

Recursion is on the left half only, with the right half handled by iterating. Stack
depth is therefore the depth of the left spine, which is proportional to `nel` in the
worst case. That matters on a console whose stack sits `0x100` bytes below the top of
RAM, but it is what the reference does.

## SORT-7: Host-testable

No hardware access. `qsort` needs the heap, so tests call `InitHeap` first —
`HEAP-10` already makes that the per-test reset.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SORT-1 | Three functions at the listed slots, `compar` as the fifth argument. |
| SORT-2 | Per-function comparator argument order exactly as tabulated. |
| SORT-3 | `lsearch`'s bound is an inclusive last index; no clamping; no insertion. |
| SORT-4 | `bsearch` probes `lo` and is reproduced; out-of-bounds reads are not. |
| SORT-5 | `qsort` allocates `width` bytes and silently does nothing if that fails. |
| SORT-6 | `qsort` uses the specified pivot and partition, so equal-element order matches. |
| SORT-7 | No hardware dependencies. |
