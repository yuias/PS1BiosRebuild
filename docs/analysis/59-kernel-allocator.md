# Analysis: The Kernel's Own Allocator

`docs/analysis/57-loader-and-the-last-slots.md` §6's second group. It is **three slots, not
two**: `57` §4 named `B0(00h)` and `B0(01h)`, and the init that makes either work is
`C0(08h)`.

Entirely separate from `A0(33h)`'s allocator (`docs/spec/06-heap-and-random.md`): different
code, different heap, different algorithm, different tag convention.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x113c 0x1174   # C0(08h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1174 0x1408   # B0(00h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1408 0x1420   # B0(01h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1030 0x113c   # the carve helper
```

---

## 1. Three slots and five words of state

| Slot | Address | What |
| --- | --- | --- |
| `C0(08h)` | `0x113C` | give the heap a base and a size |
| `B0(00h)` | `0x1174` | allocate |
| `B0(01h)` | `0x1408` | free — **four instructions** |

| Address | What |
| --- | --- |
| `0x7460` | the carve cursor: where an unused part of the heap begins |
| `0x7464` | the heap's total size, as `C0(08h)` was given it |
| `0x7468` | the carve limit |
| `0x85FC` | the rover — the tag the next search starts at |
| `0x85F8` | where the rover resets to |
| `0x6D30` | the "the first block exists" flag |

`57` §4 asked who sizes the kernel heap and what `[0x7464]` is. **`C0(08h)` sizes it**, and
`[0x7464]` is that size — used for one thing only, in §5, where it turns out not to matter.

## 2. The tag, and its bit means the opposite of the obvious

Every block is one word of tag followed by its data:

```
[tag][data ...][tag][data ...] ... [-2]
```

The data pointer a caller gets is `tag_address + 4`, and `free` is handed that pointer and
looks four bytes back.

**Bit 0 of a tag means the block is FREE.** An allocated block's tag is its size with bit 0
clear; sizes are always multiples of four, so the bit is available. `0xFFFFFFFE` — a size
of `-2` with bit 0 clear — is the **end-of-heap sentinel**, and it reads as an allocated
block of absurd size, which is exactly what stops the scan walking off the end.

Reading the bit the other way round makes `B0(00h)`'s first test look like it frees the
block it was asked to allocate, which is how this was nearly written down backwards.

## 3. `C0(08h)` — the heap

```
C0(08h)(base, size):
    [0x7460] = base                      # the carve cursor
    [base]   = 0                         # SS3a
    [0x7468] = base + (size / 4) * 4 + 4 # the carve limit
    [0x7464] = size
    [0x6D30] = 0                         # nothing has been carved yet
```

- **It does not build a block**, only a region. The first `B0(00h)` does that (§4).
- **The limit is four bytes past the rounded end**, which is what makes §5's arithmetic
  come out at `size - 4` of usable space.
- Ten instructions, no validation of either argument, and no return value.

### 3a. It writes a zero at `base` and nothing reads it

`[base] = 0` is stored before the cursor is used, and the first allocation overwrites the
same word with the sentinel (§4). Written, never read.

## 4. `B0(00h)` — allocate

```
B0(00h)(n):
    req = (n + 3) & ~3
    if ([0x6D30] == 0):                         # first call ever
        if ([0x7460] >= [0x7468]) return 0
        [[0x7460]] = -2                         # the sentinel
        [0x85FC] = [0x85F8] = [0x7460]          # the rover
        [0x7460] += 4
        if (carve(req) != 0) return 0
        [0x6D30] = 1
    retries = 2
    forever:
        tag = [rover]
        if (tag & 1):                           # a free block
            if (tag == (req | 1)):              # exact fit
                [rover] = tag & ~1              # mark allocated
                return rover + 4
            if ((req | 1) < tag):               # big enough to split
                [rover + roundUp4(req) + 4] = tag - req - 4   # the remainder, still free
                [rover] = req                                 # allocated
                return rover + 4
            # too small: try to absorb what follows
            next = rover + (tag & ~3) + 4
            if ([next] == -2):                  # the end of the heap
                if (--retries > 0):  rover = [0x85F8];  continue
                if (carve(req) == 0) continue
                return 0                        # SS4b
            if ([next] & 1):                    # the next block is free too
                [rover] = tag + ([next] & ~1) + 4      # merge, still free
            else:
                rover = next                    # step over it
            continue
        # an allocated block
        if (tag == -2):                         # the end of the heap
            if (--retries > 0):  rover = [0x85F8];  continue
            if (carve(req) == 0) continue
            return -1                           # SS4b
        rover = rover + (tag & ~3) + 4          # step over it
```

- **A carve always produces an exact fit.** `carve` takes exactly the request (§5), so the
  block it leaves is exactly what the scan then asks for. **The very first allocation on a
  heap always takes the exact-fit path**, and the split path is reachable only from a block
  that was freed — found later.
- **Next fit with a rover.** The search starts where the last successful allocation ended —
  both the exact-fit and split paths leave `[0x85FC]` on the block they just handed out —
  so a run of allocations walks forward rather than restarting.
- **One wrap-around, then grow.** `retries` starts at `2` and is decremented at each end of
  the heap: the first time the rover resets to the beginning, the second time it carves new
  space out of the untouched region (§5).
- **Coalescing is lazy and forward-only.** A free block that is too small absorbs the next
  block *if that one is also free*, one at a time, and only while a request is being served.
  Nothing merges backwards, and nothing merges at `free`.
- `req` is `(n + 3) & ~3`, written as three separate increments and an `and`.

### 4a. `free` is four instructions and does not coalesce

```
B0(01h)(p):  [p - 4] |= 1
```

That is all of it. It does not merge with either neighbour, does not touch the rover, does
not validate the pointer, and has no return value. **Every bit of the work is deferred to
the next allocation that happens to walk past** — which is why §4's scan has a merge step
in it at all.

A consequence: freeing a block does not make the rover consider it. If the rover is already
past it, the block is not seen until the scan reaches the sentinel and spends one of its
two retries resetting — **which happens inside the same allocation call**, so the price is
a rescan rather than a lost block. That is what `retries = 2` is for.

### 4b. The two failure paths answer different values

Both "the heap is exhausted" exits call the carve helper and give up if it fails, and they
**do not agree on what to return**:

| Reached from | Returns |
| --- | --- |
| the end-sentinel found while looking at a **free** block | `0` |
| the end-sentinel found as an **allocated** block's tag | `-1` |

The two are the same condition arrived at down two branches, and the second is the one a
scan normally takes — the sentinel *is* an allocated block by §2's convention, so the free
branch's copy is reached only when a free block sits immediately before the sentinel.

So a caller cannot test the result with a single comparison: `0` and `-1` are both
"failed", and `-1` is also what a valid pointer can never be but `0` is what a null test
looks for.

### 4c. One comparison is dead

At the "too small" decision the code re-tests `tag < req` after already establishing
`tag < req | 1` and `tag != req | 1`. Since `req` is a multiple of four and `tag` has bit 0
set, `tag == req` is impossible, so the test is always true and its other arm — a jump back
to the top of the loop — cannot be reached.

## 5. The carve helper at `0x1030`, and its larger candidate can never fit

```
carve(req):
    if (req == 0):
        if ([0x7460] >= [0x7468]) return -1
        size = 0
    else:
        big   = max([0x7464], req)          # the heap's whole size, or the request
        small = min([0x7464], req)
        avail = ((([0x7468] - [0x7460]) / 4) * 4) - 4
        if      (avail >= big):    size = big
        else if (avail >= small):  size = small
        else:                      return -1
    [0x7460 + roundUp4(size)] = -2          # a new sentinel past the new block
    [[0x7460] - 4] = size | 1               # the new block, marked FREE
    [0x7460] += roundUp4(size + 4)
    return 0
```

- **The larger candidate is unreachable.** `avail` is at most the heap's size minus four, by
  §3's arithmetic, and `big` is at least the heap's size — so `avail >= big` is never true.
  Every successful carve therefore takes `min(heapSize, req)`, which for any request the
  heap could satisfy is the request.
- So `[0x7464]`, the only thing the heap's recorded size is used for, **changes nothing**.
  `57` §7's question about it is answered and the answer is "nothing".
- **The new block is marked free, not allocated**, and the caller re-scans — which is why
  `B0(00h)` loops back rather than returning the carved block directly.

## 6. It is not `A0(33h)`'s allocator

| | `A0(33h)`-`A0(39h)` | this group |
| --- | --- | --- |
| Lives in | ROM | the relocated kernel |
| Init | `A0(39h)` `InitHeap` | `C0(08h)` |
| Block bit 0 | `HEAP-*`'s convention | **set means free** |
| Search | `HEAP-*`'s | next fit with a rover and one wrap |
| Free | coalesces | four instructions, defers everything |
| Failure | `HEAP-*`'s | `0` **or** `-1`, depending on the branch |

Two independent heaps in one machine, and nothing connects them.

## 7. What this leaves

Settled: all three entry points, the tag convention, the rover, the lazy coalescing, both
failure values, the carve helper and the fact that its larger candidate is dead.

Not settled:

- **Nothing in the image calls any of the three.** No `jal` in the ROM or the relocated
  kernel targets `0x113C`, `0x1174` or `0x1408`, so all three exist for software reaching
  them through the vectors — and **the kernel's own allocator is never used by the
  kernel**. The claim covers `tools/romdis.py` over the whole ROM at `0xBFC00000` and over
  the kernel slice at its own VMA (`CDF-17`'s rule).

  So `C0(08h)` is never called either, which means that on an unmodified machine
  `[0x7460]` and `[0x7468]` are both zero, `B0(00h)`'s first call sees `0 >= 0`, and the
  allocator answers `0` forever. **It is inert unless software initialises it**, which is
  the opposite of `A0(33h)`'s heap — that one the boot sets up.
- **`0x1000` and `0x1018`**, immediately before the carve helper and unpublished.
