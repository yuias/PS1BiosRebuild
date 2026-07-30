# Analysis: Sorting and Searching

Covers `A0(31h)`, `A0(35h)` and `A0(36h)`.

Reproduce with:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03098 0xbfc03104   # qsort driver
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03104 0xbfc03190   # swap helper
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02f20 0xbfc03098   # partition
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02d20 0xbfc02dac   # lsearch
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02dac 0xbfc02ea0   # bsearch
```

## Identification

| Slot | Address (v4.0) | Size | Function |
| --- | --- | --- | --- |
| `A0(31h)` | `0xBFC03098` | `0xF8` | `qsort(base, nel, width, compar)` |
| `A0(35h)` | `0xBFC02D20` | `0x8C` | `lsearch(key, base, nel, width, compar)` |
| `A0(36h)` | `0xBFC02DAC` | `0xF4` | `bsearch(key, base, nel, width, compar)` |

All three take five arguments, so `compar` arrives on the stack at `0x10` from the
caller's `$sp` per the o32 ABI.

## The comparator argument order differs between all three

This is the first thing to get right, because a comparator that is not symmetric
(the usual `*a - *b`) gives a different answer depending on which side each pointer
lands on.

| Function | Call |
| --- | --- |
| `lsearch` | `compar(key, element)` — `$a0 = key`, `$a1 = current` |
| `bsearch` | `compar(element, key)` — `$a0 = element`, `$a1 = key` |
| `qsort` | `compar(element, pivot)` — `$a0 = element`, `$a1 = pivot` |

`lsearch` is the odd one out.

## `lsearch` — linear scan, inclusive bound

```
$s3 = key, $s1 = base, $s0 = nel, $s4 = width, $s2 = compar
if (nel < 0) return nullptr
loop:
    if (compar(key, cur) == 0) return cur
    nel--
    if (nel < 0) return nullptr
    cur += width
    goto loop
```

It does not insert on failure, so despite the slot name it behaves as C's `lfind`
rather than `lsearch`.

**The count parameter is an inclusive last index, not an element count.** The
decrement happens before the test, so `nel = 3` performs four comparisons, at indices
0, 1, 2 and 3. `nel = 0` performs one, and `nel < 0` performs none.

That is self-consistent — every value of `nel` compares indices `0..nel` — so it reads
as a deliberate inclusive-bound convention rather than an off-by-one. But a caller
passing an element count the way the C name implies reads one element past the array.

## `bsearch` — halves the interval but always probes `lo`

```
$s5 = width, $s4 = base, $s6 = key, $s3 = compar
lo = 0
hi = nel
if (nel > 0) {
    loop:
        mid = (lo + hi) / 2                      # rounded toward zero
        cmp = compar(base + width*lo, key)       # <-- lo, not mid
        if (cmp >= 0) hi = mid
        else          lo = mid + 1
        if (lo < hi) goto loop
}
cmp = compar(base + width*lo, key)
return cmp == 0 ? base + width*lo : nullptr
```

The probe address is built from `$s1` (`lo`), while `mid` lives in a different
register and is only ever used to update the bounds:

```
multu $s5, $s1            # width * lo
addu  $s0, $s1, $s2       # lo + hi
...
sra   $s0, $at, 1         # mid
mflo  $t6                 # width * lo   <-- the product from before
addu  $a0, $s4, $t6       # base + width*lo
jalr  $s3
```

So this is not a binary search. It terminates — each iteration either raises `lo` or
lowers `hi` — but it converges on a position determined by comparisons against
whatever element `lo` currently points at, which is not the element being bisected.

Consequences, all of which the tests pin down:

- A key equal to `base[0]` is found, because the first comparison is against
  `base[0]` and drives `hi` down to `0`.
- Other keys are found only when the walk happens to land on them.
- `nel == 0` skips the loop but **still performs the final comparison at `lo = 0`**,
  reading `base[0]` of an empty array.
- When the walk drives `lo` up to `nel`, the final comparison reads `base[nel]`, one
  past the array, and can return a pointer outside it.

## `qsort`

### Driver, `0xBFC03098`

```
g_base = base
tmp = malloc(width)
g_tmp = tmp
if (tmp == nullptr) return              # silently does nothing
sortRange(0, nel - 1, width, compar)
free(tmp)
```

Two things follow from this:

- **`qsort` needs a working heap.** If `InitHeap` was never called, or the arena is
  full, `malloc` returns null and `qsort` returns without sorting and without any
  indication that it did not.
- `base` and the scratch buffer are passed to the swap helper through fixed RAM
  globals at `0xA0009020` and `0xA0009024` rather than as arguments, which is why the
  helper takes only indices.

### Swap helper, `0xBFC03104`

```
swap(i, j, width):
    p = g_base + width*i
    q = g_base + width*j
    memcpy(g_tmp, p, width)      # A0(2Ah)
    memcpy(p, q, width)
    memcpy(q, g_tmp, width)
```

A three-way exchange through the heap buffer, which is why the buffer has to be
`width` bytes and why the allocation failing disables the whole sort.

### Partition and recursion, `0xBFC02F20`

```
sortRange(lo, hi, width, compar):
  loop:
    if (!(lo < hi)) return
    mid = (lo + hi) / 2                  # rounded toward zero
    swap(mid, hi)                        # pivot moves to the end
    i = lo - 1
    j = hi
    partition:
        do { i++ } while (compar(base[i], base[hi]) <  0 && i < j)
        do { j-- } while (compar(base[j], base[hi]) >  0 && i < j)
        if (i < j) { swap(i, j); goto partition }
    swap(hi, i)                          # pivot into its final place
    sortRange(lo, i - 1, width, compar)  # recurse on the left
    lo = i + 1                           # tail-iterate on the right
    goto loop
```

A Hoare two-pointer partition with the middle element as pivot, moved to `hi` for the
duration. Recursion is only on the left half; the right half is handled by iterating,
which keeps the stack depth to the depth of the left spine.

That still means worst-case depth proportional to `nel` for input that defeats a
middle-element pivot — worth knowing on a console whose stack is `0x100` bytes below
the top of RAM.

The scan increments before comparing, so `i` starts at `lo`, and `compar(base[hi],
base[hi])` returns 0 which stops the `i` scan at the pivot itself. `i` therefore never
runs past `hi`.

There is a dead `if (hi < lo) goto place_pivot` test at `0xBFC02F8C`; `lo < hi` was
already established, so it never fires. A scheduling artefact.

### `nel` here is a count

Unlike `lsearch`, `qsort` takes an element count: the driver passes `nel - 1` as the
inclusive `hi`. So the two neighbouring functions use opposite conventions for the
same-looking parameter.
