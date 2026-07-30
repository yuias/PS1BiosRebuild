# Analysis: Heap Allocator and Pseudo-Random Numbers

Covers `A0(2Fh)`, `A0(30h)`, `A0(33h)`, `A0(34h)`, `A0(37h)`, `A0(38h)`, `A0(39h)`.

Reproduce with, for example:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc01e24 0xbfc01e5c   # InitHeap
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc01e5c 0xbfc020f0   # malloc
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc020f0 0xbfc02104   # free
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02200 0xbfc02240   # rand/srand
```

## Identification

| Slot | Address (v4.0) | Size | Function |
| --- | --- | --- | --- |
| `A0(2Fh)` | `0xBFC02200` | `0x30` | `rand()` |
| `A0(30h)` | `0xBFC02230` | `0x10` | `srand(seed)` |
| `A0(33h)` | `0xBFC01E5C` | `0x294` | `malloc(size)` |
| `A0(34h)` | `0xBFC020F0` | `0x14` | `free(p)` |
| `A0(37h)` | `0xBFC021A0` | `0x60` | `calloc(n, size)` |
| `A0(38h)` | `0xBFC02104` | `0x9C` | `realloc(p, size)` |
| `A0(39h)` | `0xBFC01E24` | `0x38` | `InitHeap(base, size)` |

`A0(31h)` (`qsort`), `A0(35h)` (`lsearch`), `A0(36h)` (`bsearch`) and `A0(32h)`
(`strtod`) sit in the same address range but are separate groups.

## `rand` / `srand`

```
rand:   seed = seed * 0x41C64E6D + 0x3039
        return (seed >> 16) & 0x7FFF
srand:  seed = arg
```

`0x41C64E6D` is 1103515245 and `0x3039` is 12345 — the linear congruential generator
published in the C standard as a sample `rand`. The result is bits 16..30, so the
range is `0`-`32767`.

The seed lives at `0xA0009010` and is **not** initialised by `InitHeap`, so the first
`rand()` after a cold boot depends on whatever the boot path left in that word.

## Heap globals

All at fixed RAM addresses, reached as offsets from `0xA0010000`:

| Address | Offset used | Contents |
| --- | --- | --- |
| `0xA0009000` | `-0x7000` | arena base; advanced past the first header at init |
| `0xA0009004` | `-0x6FFC` | arena size, as passed to `InitHeap` |
| `0xA0009008` | `-0x6FF8` | arena end |
| `0xA000900C` | `-0x6FF4` | "allocator initialised" flag |
| `0xA0009010` | `-0x6FF0` | `rand` seed |
| `0xA000B060` | `-0x4FA0` | rover start, for the wrap-around retry |
| `0xA000B064` | `-0x4F9C` | rover — the block `malloc` resumes its search from |

## `InitHeap(base, size)`

```
heap_base = base
heap_end  = base + (size & ~3) + 4
heap_size = size
*base     = 0
heap_ready = 0
```

Note it stores `size` unrounded but computes `heap_end` from the rounded value, and
that `heap_end` is one word *past* the rounded region. It does not touch the rover
globals or the `rand` seed; the rover is set up on the first `malloc`.

## Block format

A block is a one-word header followed by its payload:

```
H:      header
H+4:    payload  (this is the pointer malloc returns)
H+4+n:  next header, where n = header & ~3
```

- `size = header & ~3`, always a multiple of 4.
- **`bit 0` set means the block is available.** Bit 1 is masked off and unused.
- The header value `0xFFFFFFFE` is the **end-of-arena sentinel**. Note that this is
  also the mask the code uses to clear the availability bit (`and rX, hdr, -2`), so
  the same constant serves both purposes.

## `free(p)` — five instructions

```
lw    $t6, -4($a0)
ori   $t7, $t6, 1
sw    $t7, -4($a0)
```

That is the whole function. It sets the availability bit and returns. There is:

- no coalescing,
- no null check (`free(nullptr)` reads `*(char*)-4`),
- no validation that `p` came from `malloc`,
- no return value.

## Coalescing happens in `malloc`, not `free`

This is the design point that makes the rest make sense. `malloc` walks the chain
from the rover and, when it finds an available block that is too small, checks the
*next* header:

```
next_addr = rover + (header & ~3) + 4
next      = *next_addr
if (next == 0xFFFFFFFE)      -> end of arena, see the retry logic below
else if (next & 1)           -> *rover = header + (next & ~1) + 4     # absorb it
else                         -> rover = next_addr                      # skip over it
```

Absorbing adds the neighbour's size **and its header word** to the current block, so
repeated `free`s of adjacent blocks get merged lazily the next time an allocation
walks over them.

## `malloc(size)`

```
size = (size + 3) & ~3
if (!heap_ready) {
    if (!(heap_base < heap_end)) return nullptr
    *heap_base = 0xFFFFFFFE          # end sentinel
    rover = heap_base
    heap_base += 4
    if (growHeap(size) != 0) return nullptr
    rover_start = rover
    heap_ready = 1
}
attempts = 2
loop {
    header = *rover
    if (header & 1) {                        # available
        if (header == (size | 1)) { *rover = header & ~1; return rover + 4 }
        if (header > (size | 1)) {           # split
            *(rover + size + 4) = header - size - 4      # remainder, still available
            *rover = size                                # now in use
            return rover + 4
        }
        ... coalesce-or-skip, as above
    } else {                                 # in use
        if (header == 0xFFFFFFFE) { ...retry, see below }
        rover = rover + (header & ~3) + 4
    }
}
```

The split arithmetic is worth stating precisely: the remainder header goes at
`rover + size + 4` and holds `header - size - 4`. Since `header` had bit 0 set and
`size` is a multiple of 4, the remainder keeps bit 0 set and stays available.

### The retry counter

On reaching the end sentinel, `attempts` is decremented. While it is still positive
the rover is reset to `rover_start` and the walk repeats — so the search wraps once
before giving up. When it is exhausted, `growHeap(size)` is called and its result
decides the outcome.

### `growHeap` at `0xBFC01B80` — unresolved

This helper clamps its argument against `heap_size` and computes
`(heap_end - heap_base) >> 2`, so it is working within the fixed arena rather than
obtaining memory from anywhere. Its **return convention is inconsistent between its
three call sites**:

- at the init site and at one of the exhaustion sites, a non-zero return is treated
  as failure and `malloc` returns `nullptr`;
- at the other exhaustion site (`0xBFC02088`) a non-zero return is *returned to the
  caller as `malloc`'s result*.

One of those readings must be wrong, or the function returns a pointer in some cases
and a status in others. Establishing which needs a full read of the helper, which has
not been done.

The practical impact is limited: `growHeap` can only influence *which* block a
request is satisfied from, not whether the allocator is correct. Nothing observable
depends on the choice.

## `calloc(n, size)`

```
total = size * n            # multu, low word only
p = malloc(total)
if (!p) return nullptr
bzero(p, total)             # A0(28h)
return p
```

The multiply keeps only the low 32 bits, so a product that overflows silently
requests a smaller block than the caller asked for — `calloc(0x10000, 0x10000)`
allocates zero bytes and returns a pointer the caller will treat as 4 GiB.

## `realloc(p, size)`

```
if (p == nullptr) return malloc(size)
if (size == 0)   { free(p); return <uninitialised stack slot> }
q = tryResizeInPlace(p, size)        # 0xBFC01C8C, not analysed
if (q) return q
q = malloc(size)
if (!q) return nullptr
bcopy(p, q, size)                    # A0(27h), copies `size` bytes
free(p)
return q
```

Two memory-safety defects here:

1. **`realloc(p, 0)` returns an uninitialised stack slot.** The word at `0x24($sp)`
   that the epilogue loads is only written on the other paths; the `size == 0` path
   frees the block and falls straight through to the epilogue.
2. **The copy length is the new size, not the old one.** When growing, `bcopy` reads
   `size` bytes out of a block that is smaller than that, running past its end into
   whatever follows — another allocation, or off the arena entirely.

The in-place resize helper at `0xBFC01C8C` is not analysed, so it is not known which
requests reach the copy path.

## Self-referential A0 slots

Unrelated to the heap but found while mapping this range: `A0(3Ah)` points at
`0xBFC0D8D0`, which is a thunk reading

```
addiu $t2, $zero, 0xa0
jr    $t2
addiu $t1, $zero, 0x3a
```

— that is, it re-enters `A0(3Ah)`, i.e. itself. `A0(40h)`, `A0(4Fh)`, `A0(50h)`,
`A0(52h)`, `A0(53h)`, `A0(9Ah)`, `A0(9Bh)` and `A0(A1h)` have the same shape with
their own numbers.

These are slots declared in the table but not bound to an implementation; something
is expected to overwrite the entry at run time before anyone calls it. Until then the
reference hangs rather than returning an error.
