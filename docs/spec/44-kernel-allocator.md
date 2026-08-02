# Specification: The Kernel's Own Allocator

Derived from [`docs/analysis/59-kernel-allocator.md`](../analysis/59-kernel-allocator.md).

A second heap, with nothing in common with `docs/spec/06-heap-and-random.md`'s but the
word "malloc". It **corrects `docs/analysis/57` §4** (`KMEM-1`), which named two slots
where there are three.

## KMEM-1: Three slots

| Slot | Name here | What |
| --- | --- | --- |
| `C0(08h)` | `psxSysInitMemory` | give the heap a base and a size |
| `B0(00h)` | `psxKernelMalloc` | allocate |
| `B0(01h)` | `psxKernelFree` | mark a block free, and nothing else |

B- and C-functions, so **kernel-resident** — no `PSX_ROM_UNIT`. Portable in full: there is
no hardware here and no target-only part at all, which makes this the first group since the
file control block table with nothing for a shim to hold.

**Nothing in the image calls any of the three** (`docs/analysis/59` §7), so all three exist
for software, and the kernel never uses its own allocator.

## KMEM-2: The tag, and bit 0 means free

A block is one word of tag followed by its data, and the pointer a caller gets is
`tag + 4`. Sizes are multiples of four, so bit 0 of a tag is spare, and **it is set when
the block is free**.

`0xFFFFFFFE` is the end-of-heap sentinel: a tag with bit 0 clear, so the scan reads it as an
allocated block of absurd size and stops rather than walking off the end.

The convention is the opposite of the obvious reading and the opposite of `HEAP-*`'s. It is
stated here as a requirement because getting it backwards makes `psxKernelMalloc`'s first
comparison look like it frees what it was asked to allocate.

## KMEM-3: `psxSysInitMemory(base, size)`

```
[cursor] = base
[base]   = 0                          # KMEM-3a
[limit]  = base + (size / 4) * 4 + 4
[heapSize] = size
[carved] = 0
```

- **It builds a region, not a block.** The first `psxKernelMalloc` builds the first block.
- Neither argument is validated and there is no return value.
- The limit is four bytes past the rounded end, which is what makes `KMEM-6`'s available
  space come out at `size - 4`.

### KMEM-3a: The zero at `base` is dead

It is stored before the cursor is used and the first allocation overwrites the same word
with the sentinel. Nothing reads it in between.

`HEAP-0`: not an observable result, so it is **not reproduced** — `PAD-7b`'s reasoning for
the dead prefill, and `GPU-3`'s for the unreachable report.

## KMEM-4: `psxKernelMalloc(n)` — next fit with a rover

```
req = (n + 3) & ~3
if (nothing has been carved yet):
    if (cursor >= limit) return 0
    [cursor] = -2                       # the sentinel
    rover = roverStart = cursor
    cursor += 4
    if (carve(req) != 0) return 0
    carved = 1
retries = 2
forever:
    tag = [rover]
    if (tag & 1):                                   # free
        if (tag == (req | 1)):
            [rover] = tag & ~1
            return rover + 4
        if ((req | 1) < tag):
            [rover + roundUp4(req) + 4] = tag - req - 4
            [rover] = req
            return rover + 4
        next = rover + (tag & ~3) + 4
        if ([next] == -2):
            if (--retries > 0) { rover = roverStart; continue }
            if (carve(req) == 0) continue
            return 0                                # KMEM-4c
        if ([next] & 1):  [rover] = tag + ([next] & ~1) + 4    # merge forward
        else:             rover = next
        continue
    if (tag == -2):                                 # the sentinel
        if (--retries > 0) { rover = roverStart; continue }
        if (carve(req) == 0) continue
        return -1                                   # KMEM-4c
    rover = rover + (tag & ~3) + 4
```

- **A carve always produces an exact fit**, because `KMEM-6` takes exactly the request. So
  the first allocation on a heap never splits, and the split path is reachable only from a
  block that was freed.
- **The rover is left on the block that was handed out**, by both success paths, so a run
  of allocations walks forward instead of restarting.
- **One wrap-around, then grow.** `retries` is `2`: the first end-of-heap resets the rover,
  the second carves new space out of the untouched region.
- **Coalescing is lazy and forward-only**, one neighbour at a time, and only while a
  request is being served.

### KMEM-4a: `psxKernelFree` is four instructions

```
psxKernelFree(p):  [p - 4] |= 1
```

No merge, no rover update, no validation, no return value. **Every bit of the work is
deferred to the next allocation that walks past**, which is why `KMEM-4`'s scan has a merge
step at all.

Consequence, reproduced: a block freed behind the rover is not seen until the scan reaches
the end of the heap and spends one of its two retries resetting. **That wrap happens inside
the same allocation call**, so the cost of deferring the work is a rescan and not a lost
block — which is what makes `KMEM-4`'s `retries = 2` load-bearing rather than a
belt-and-braces guard.

### KMEM-4b: One comparison is dead and is not written

After establishing `tag < req | 1` and `tag != req | 1`, the reference tests `tag < req`
again. `req` is a multiple of four and `tag` has bit 0 set, so `tag == req` is impossible
and the test always passes; its other arm cannot be reached.

`KMEM-3a`'s rule: not written.

### KMEM-4c: The two failure paths answer different values

Both exhaustion exits do the same thing and disagree about the result:

| Reached from | Returns |
| --- | --- |
| the sentinel found while looking at a **free** block | `0` |
| the sentinel found as an **allocated** block's tag | `-1` |

The second is the one a scan normally takes, because by `KMEM-2` the sentinel *is* an
allocated block; the first is reached only when a free block sits immediately before it.

**Both are reproduced.** A caller cannot test the result with one comparison, and that is
an observable result rather than an internal detail: `0` is what a null test looks for and
`-1` is what an "is this a valid pointer" test looks for, and this function can answer
either.

## KMEM-5: The rounding is `(n + 3) & ~3`

Written in the reference as three separate increments and an `and`, which is the same
value. Ours writes the arithmetic.

A request of `0` is rounded to `0` and reaches `carve(0)`, which has its own path
(`KMEM-6`).

## KMEM-6: `carve`, and its larger candidate can never fit

```
carve(req):
    if (req == 0):
        if (cursor >= limit) return -1
        size = 0
    else:
        big   = max(heapSize, req)
        small = min(heapSize, req)
        avail = ((limit - cursor) / 4) * 4 - 4
        if      (avail >= big):   size = big
        else if (avail >= small): size = small
        else:                     return -1
    [cursor + roundUp4(size)] = -2          # a new sentinel
    [cursor - 4] = size | 1                 # the new block, FREE
    cursor += roundUp4(size + 4)
    return 0
```

- **The new block is marked free**, and `psxKernelMalloc` re-scans rather than taking it
  directly.
- **The larger candidate is unreachable.** `avail` is at most `heapSize - 4` by `KMEM-3`'s
  arithmetic and `big` is at least `heapSize`, so `avail >= big` never holds. Every carve
  that succeeds takes `min(heapSize, req)`, which for any request the heap could satisfy is
  the request.
- So **`heapSize` changes nothing**. `docs/analysis/57` §7 asked what it was for; the answer
  is nothing, and it is kept because `KMEM-3` records it and a caller could read it back if
  a future group finds a reader.

The branch is written out even though it is unreachable, unlike `KMEM-3a` and `KMEM-4b`:
those are dead for all inputs, and this one is dead only because of an inequality between
two values a caller supplies. A different `psxSysInitMemory` would reach it.

## KMEM-7: It is not `A0(33h)`'s allocator

| | `A0(33h)`-`A0(39h)` | this group |
| --- | --- | --- |
| Lives in | ROM | the relocated kernel |
| Init | `A0(39h)` | `C0(08h)` |
| Bit 0 of a tag | `HEAP-*`'s convention | **set means free** |
| Search | `HEAP-*`'s | next fit with a rover, one wrap |
| Free | coalesces | four instructions |
| Failure | `HEAP-*`'s | `0` **or** `-1` |

Two heaps, no connection. Neither may be used to implement the other.

### KMEM-7a: It is inert until software initialises it

Nothing calls `psxSysInitMemory`, so on an unmodified machine the cursor and the limit are
both zero, the first `psxKernelMalloc` sees `0 >= 0`, and it answers `0` forever.

That is the reference's behaviour and ours, and it is the opposite of `A0(33h)`'s heap,
which the boot sets up. **Nothing in this project may call `psxKernelMalloc` expecting
memory.**

## KMEM-8: What verifies it

- **`tests/`** covers all of it — there is no hardware. A heap in a host array, then: the
  first call's carve, exact fit, split, the rover's position after each, forward merging,
  the wrap-and-retry, `KMEM-4a`'s deferral, both of `KMEM-4c`'s failure values, and
  `KMEM-7a`'s uninitialised case.
- **`checkimage.py`** pins the three slots (`KMEM-1`).
- **The self-test** does not touch it. `KMEM-7a` says it does nothing until initialised,
  and initialising it would mean carving a region out of a machine the self-test does not
  own the memory map of.

## Requirements summary

| ID | Requirement |
| --- | --- |
| KMEM-1 | Three slots, kernel-resident, fully portable. Corrects `docs/analysis/57` §4. |
| KMEM-2 | The tag convention: bit 0 set means **free**; `-2` is the sentinel. |
| KMEM-3 | `psxSysInitMemory` builds a region, not a block. |
| KMEM-3a | Its zero at `base` is dead and is not written. |
| KMEM-4 | Next fit with a rover, one wrap, then a carve. |
| KMEM-4a | `psxKernelFree` sets one bit and defers everything. |
| KMEM-4b | A dead comparison, not written. |
| KMEM-4c | Two failure paths, two different values. Both reproduced. |
| KMEM-5 | The rounding. |
| KMEM-6 | `carve`, and why its larger candidate never fits. |
| KMEM-7 | It is not `A0(33h)`'s allocator. |
| KMEM-7a | Inert until software initialises it. |
| KMEM-8 | `tests/` covers everything; `checkimage` pins; the self-test stays away. |
