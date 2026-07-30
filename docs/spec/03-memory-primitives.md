# Specification: Memory Primitives

Derived from `docs/analysis/05-memory-primitives.md`.

These are the first BIOS functions with real bodies, and they set the pattern for
the rest: pure, no hardware access, and therefore testable on the host without an
emulator. `tests/` compiles the same source natively and exercises it.

## MEM-1: Slots and signatures

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(27h)` | `bcopy` | `void* (const void* src, void* dst, int32_t n)` |
| `A0(28h)` | `bzero` | `void* (void* dst, int32_t n)` |
| `A0(29h)` | `bcmp` | `int32_t (const void* a, const void* b, int32_t n)` |
| `A0(2Ah)` | `memcpy` | `void* (void* dst, const void* src, int32_t n)` |
| `A0(2Bh)` | `memset` | `void* (void* dst, int32_t c, int32_t n)` |
| `A0(2Ch)` | `memmove` | `void* (void* dst, const void* src, int32_t n)` |
| `A0(2Dh)` | `memcmp` | `int32_t (const void* a, const void* b, int32_t n)` |
| `A0(2Eh)` | `memchr` | `void* (const void* s, int32_t c, int32_t n)` |

`bcopy` takes source first. `memcpy` takes destination first. This is not
negotiable — callers were compiled against it.

## MEM-2: `n` is signed

`n` is `int32_t` and a value `<= 0` means "do nothing". It must not be reinterpreted
as an unsigned count; a caller passing `-1` must not trigger a 4 GiB copy.

## MEM-3: Null tolerance

Calls with a null pointer must return rather than fault. Which pointer is checked
differs per function and must be matched exactly:

| Function | Returns null if |
| --- | --- |
| `bcopy` | `src == nullptr` |
| `memcpy`, `memmove` | `dst == nullptr` |
| `bzero`, `memset` | `dst == nullptr` |
| `memchr` | `s == nullptr` |
| `bcmp`, `memcmp` | either pointer is null (returns `0`) |

The unchecked pointer is genuinely unchecked. Adding a check would be harmless in
isolation but would diverge from the reference for a caller that passes a null
source with `n == 0` and expects the destination back.

## MEM-4: Return values for degenerate lengths

| Function | `n <= 0` returns |
| --- | --- |
| `bcopy` | `src` |
| `memcpy`, `memmove` | `dst` |
| `bzero`, `memset` | `nullptr` |
| `bcmp`, `memcmp` | `0` |
| `memchr` | `nullptr` |

`bzero` and `memset` returning null for `n <= 0` is a deviation from standard C,
where `memset` returns `dst` unconditionally. It is reproduced because it is
observable.

## MEM-5: Overlap

`memmove` must copy backward when `src < dst && dst < src + n`, and forward
otherwise. `memcpy` and `bcopy` copy forward unconditionally and are permitted to
corrupt overlapping ranges.

## MEM-6: Comparison result

`bcmp` and `memcmp` return the difference of the first pair of differing bytes,
read as **unsigned** bytes, so the result lies in `[-255, 255]`. They return `0`
for equal ranges, for `n <= 0`, and for null input.

Callers must not assume the result is normalised to `-1`/`0`/`1`.

## MEM-7: ROM residency

These are A-functions and live in ROM, matching the reference. That places them in
kseg1, so they execute uncached.

We are free to copy word-at-a-time where both pointers are aligned, since nothing
observable depends on the transfer granularity — only on the resulting bytes.
Whether to do so is a performance question deferred until there is something to
measure; the initial implementation is byte-at-a-time for clarity.

## MEM-8: Host-testable

The implementations must not reference any hardware register, COP0, or
target-specific intrinsic, so that `tests/` can compile and run them natively.
Any function in this group that needs hardware belongs in a different group.

## Requirements summary

| ID | Requirement |
| --- | --- |
| MEM-1 | Eight functions at the listed slots with the listed argument orders. |
| MEM-2 | `n` is signed; `n <= 0` is a no-op. |
| MEM-3 | Per-function null tolerance exactly as tabulated. |
| MEM-4 | Per-function return value for `n <= 0` exactly as tabulated. |
| MEM-5 | `memmove` handles overlap; `memcpy`/`bcopy` need not. |
| MEM-6 | Comparisons return an unsigned-byte difference, not a normalised sign. |
| MEM-7 | ROM-resident. |
| MEM-8 | No hardware dependencies, so the group is host-testable. |
