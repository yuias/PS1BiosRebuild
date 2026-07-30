# Specification: Heap Allocator and Pseudo-Random Numbers

Derived from `docs/analysis/08-heap-and-random.md`.

## HEAP-0: Which reference defects we reproduce

Earlier groups reproduce the reference's wrong answers on purpose (`STR-8`). This
group needs the rule stated more precisely, because two of its defects are of a
different kind.

**Reproduce defects whose effect is an observable result.** Software could have been
built against `strpbrk` returning `s`, or against `calloc` silently truncating an
overflowing product, so matching them cannot regress anything.

**Do not reproduce defects whose effect is undefined behaviour.** Returning an
uninitialised stack slot, or reading past the end of a block, cannot be depended on
by any caller — the values are not reproducible even on the real console. Copying
those has no compatibility benefit and turns a latent bug into a crash or silent
corruption.

Each deviation below says which rule it falls under.

## RAND-1: `rand` / `srand`

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(2Fh)` | `rand` | `int32_t ()` |
| `A0(30h)` | `srand` | `void (uint32_t seed)` |

```
rand:  seed = seed * 0x41C64E6D + 0x3039;  return (seed >> 16) & 0x7FFF
srand: seed = arg
```

Both constants and the shift are exact requirements: a game that seeds the generator
and expects a particular sequence gets a different one otherwise.

The seed's power-on value is **not** specified. `InitHeap` does not touch it, so the
first `rand()` of a cold boot reflects whatever the boot path left there. We zero it,
which is deterministic; the reference's value is not.

## HEAP-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(33h)` | `malloc` | `void* (int32_t size)` |
| `A0(34h)` | `free` | `void (void* p)` |
| `A0(37h)` | `calloc` | `void* (int32_t n, int32_t size)` |
| `A0(38h)` | `realloc` | `void* (void* p, int32_t size)` |
| `A0(39h)` | `InitHeap` | `void (void* base, int32_t size)` |

## HEAP-2: Block format

The format is part of the interface: the header sits immediately below the pointer
`malloc` hands out, so anything inspecting `*(uint32_t*)((char*)p - 4)` sees it.

```
H:      header word
H+4:    payload, and the pointer malloc returns
H+4+n:  next header, where n = header & ~3
```

- `size = header & ~3`, always a multiple of 4.
- **Bit 0 set means available.** Bit 1 is masked off and must be left clear.
- `0xFFFFFFFE` is the end-of-arena sentinel.

Returned pointers are therefore 4-byte aligned whenever the arena base is.

## HEAP-3: `InitHeap(base, size)`

Records the arena and resets the allocator so that the next `malloc` re-initialises
it. `size` is stored as given; the usable extent is rounded down to a multiple of 4.

`InitHeap` is also the only reset: calling it again discards all outstanding
allocations without freeing them.

## HEAP-4: `free(p)` sets the availability bit and nothing else

```
*(uint32_t*)((char*)p - 4) |= 1
```

No coalescing, no null check, no validation, no return value. `free(nullptr)` is
undefined and must not be made safe — a caller relying on it being a no-op would
behave differently here than on the console.

## HEAP-5: Coalescing happens in `malloc`

Adjacent available blocks are merged while `malloc` walks the chain, not when `free`
runs. On finding an available block that is too small:

- if the next header is the sentinel, the search has reached the end of the arena;
- else if the next block is available, absorb it — the current block's size grows by
  the neighbour's size **plus its header word** — and re-test;
- else skip to the next header.

Merging must add the header word. Getting that wrong leaks four bytes per merge and
eventually walks the chain off its rails.

## HEAP-6: `malloc(size)`

1. Round `size` up to a multiple of 4.
2. On the first call after `InitHeap`, lay down the end sentinel at the arena base,
   place the rover there, and advance the arena base past it.
3. Walk from the rover:
   - exact fit (`header == (size | 1)`) → clear bit 0, return `H + 4`.
   - larger (`header > (size | 1)`) → split: write `header - size - 4` at
     `H + size + 4` (still available), write `size` at `H`, return `H + 4`.
   - too small → coalesce or skip per `HEAP-5`.
4. On reaching the sentinel, restart from where the walk began, once. If that pass
   also fails, return `nullptr`.

Requesting a size the arena cannot hold returns `nullptr`. Requesting `0` returns a
valid pointer to a zero-length block.

### Deviation: block selection

The reference consults a helper (`0xBFC01B80`) whose return convention is
inconsistent between its call sites and has not been resolved. It can only influence
*which* block satisfies a request, never whether the allocator is correct, and no
caller can observe the choice. Our search is derived from the arena directly.

## HEAP-7: `calloc(n, size)`

```
total = n * size          (low 32 bits only)
p = malloc(total)
if (!p) return nullptr
zero total bytes at p
return p
```

**The overflowing multiply is reproduced** (`HEAP-0`, observable result): a product
that wraps requests a smaller block, and the caller gets a pointer it believes to be
larger. Clamping instead would make `calloc` fail where the console succeeded.

## HEAP-8: `realloc(p, size)`

```
if (p == nullptr) return malloc(size)
if (size == 0)   { free(p); return nullptr }
if the existing block is already large enough -> return p
try to absorb following available blocks -> if enough, return p
q = malloc(size); if (!q) return nullptr
copy min(old payload size, size) bytes from p to q
free(p)
return q
```

### Deviation: `realloc(p, 0)` returns `nullptr`

The reference frees the block and returns an uninitialised stack slot. `HEAP-0`,
undefined behaviour: not reproduced.

### Deviation: the copy length is `min(old, new)`

The reference copies the **new** size, reading past the old block when growing.
`HEAP-0`, undefined behaviour: not reproduced. Copying the minimum preserves exactly
the bytes a correct caller can observe.

### Deviation: in-place resize

The reference's in-place helper (`0xBFC01C8C`) is not analysed. We grow in place when
the block is already large enough or the following blocks are available, which keeps
`realloc` from failing under pressure where the console would have succeeded. Which
pointer comes back is not observable.

## HEAP-9: Unbound slots stay on the stub

`A0(3Ah)`, `A0(40h)`, `A0(4Fh)`, `A0(50h)`, `A0(52h)`, `A0(53h)`, `A0(9Ah)`,
`A0(9Bh)` and `A0(A1h)` are declared in the reference's table but bound to thunks that
re-enter themselves, so calling one hangs.

They stay on `syscallUnimplemented`, which returns `-1`. Per `SYS-6` a diagnosable
failure beats a hang, and nothing can be relying on the hang.

## HEAP-10: Host-testable

The allocator touches no hardware — its arena is whatever `InitHeap` was given — so
`tests/` exercises it natively against a static buffer. `InitHeap` doubles as the
per-test reset.

## Requirements summary

| ID | Requirement |
| --- | --- |
| HEAP-0 | Reproduce observable-result defects; do not reproduce undefined behaviour. |
| RAND-1 | LCG with multiplier `0x41C64E6D`, increment `0x3039`, result bits 16..30. |
| HEAP-1 | Five functions at the listed slots. |
| HEAP-2 | One-word header at `p - 4`; `size = header & ~3`; bit 0 means available; `0xFFFFFFFE` is the sentinel. |
| HEAP-3 | `InitHeap` records the arena and resets the allocator. |
| HEAP-4 | `free` only sets bit 0; no coalescing, no null check. |
| HEAP-5 | `malloc` coalesces adjacent available blocks, adding the absorbed header word. |
| HEAP-6 | Rover search with exact fit, split, and one wrap-around before failing. |
| HEAP-7 | `calloc` reproduces the wrapping multiply, then zeroes. |
| HEAP-8 | `realloc` as specified, with the three deviations above. |
| HEAP-9 | Self-referential reference slots stay on the stub. |
| HEAP-10 | No hardware dependencies; `InitHeap` is the test reset. |
