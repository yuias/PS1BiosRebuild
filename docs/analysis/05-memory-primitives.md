# Analysis: Memory Primitives, `A0(27h)`-`A0(2Eh)`

Reproduce with, for example:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc01a90 0xbfc01acc   # bcopy
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02b50 0xbfc02b8c   # memcpy
```

Slot targets come from `tools/dumpvectors.py assets/SCPH-7000.bin --table a0`.

## Identification

Each function was identified from which register it loads through and how many
arguments it consumes, not from its position in the table. That distinction
matters here: two of these functions do the same work with the arguments in the
opposite order.

| Slot | Address (v4.0) | Function | Signature |
| --- | --- | --- | --- |
| `A0(27h)` | `0xBFC01A90` | `bcopy` | `(src, dst, n)` |
| `A0(28h)` | `0xBFC01ACC` | `bzero` | `(dst, n)` |
| `A0(29h)` | `0xBFC01B08` | `bcmp` | `(a, b, n)` |
| `A0(2Ah)` | `0xBFC02B50` | `memcpy` | `(dst, src, n)` |
| `A0(2Bh)` | `0xBFC02B8C` | `memset` | `(dst, c, n)` |
| `A0(2Ch)` | `0xBFC02BC8` | `memmove` | `(dst, src, n)` |
| `A0(2Dh)` | `0xBFC02C50` | `memcmp` | `(a, b, n)` |
| `A0(2Eh)` | `0xBFC02CC0` | `memchr` | `(s, c, n)` |

`A0(27h)` and `A0(2Ah)` are the pair to be careful about. `A0(27h)` loads with
`lbu $t6, 0($a0)` and stores with `sb $t6, -1($a1)` — source is the *first*
argument, the BSD `bcopy` order. `A0(2Ah)` loads from `$a1` and stores to `$a0`,
the C `memcpy` order. Getting these the wrong way round would produce a BIOS that
works until something calls one of them.

Independent corroboration for `A0(2Ah)`: the ROM init sequence calls
`0xBFC02B50(dst_in_ram, rom_pointer, 0xC)` — destination first, and the source is
in ROM so it cannot be the destination.

## Behaviour that is not standard C

All eight share a defensive prologue. Since games call these constantly and are
known to pass degenerate arguments, the exact handling is part of the interface.

### Null pointer checks

- `bcopy` returns `NULL` if `src` is `NULL`. It does **not** check `dst`.
- `memcpy`, `memmove`, `memset`, `bzero`, `memchr` return `NULL` if their first
  pointer argument is `NULL`. They do **not** check the second.
- `bcmp` and `memcmp` return `0` if *either* pointer is `NULL`.

### Length handling, and the return-value quirk

`n` is treated as **signed**. The tests are `blez`/`bgtz`/`bltz`/`bgez`, so a
negative `n` behaves as zero rather than as a huge unsigned count.

The return value for a zero-or-negative `n` is not uniform, and this is the part
most likely to be got wrong by assuming C semantics:

| Function | `n <= 0` returns |
| --- | --- |
| `bcopy` | `src` |
| `memcpy` | `dst` |
| `memmove` | `dst` |
| `bzero` | **`NULL`** |
| `memset` | **`NULL`** |
| `bcmp`, `memcmp` | `0` |
| `memchr` | `NULL` |

The two fill functions differ from the copy functions. Their prologue is:

```
beqz  $a0, ret_null       # dst == NULL
andi  $a1, $a1, 0xff      # (memset only; delay slot)
bgtz  $a2, do_fill        # n > 0
nop
ret_null:
jr    $ra
move  $v0, $zero
```

The `n <= 0` case falls through into the same `return NULL` the null-pointer case
uses. Standard C `memset` returns `dst` unconditionally. Anything relying on the
BIOS return value to chain calls would behave differently.

### Copy direction

`bcopy` and `memcpy` copy strictly forward, one byte at a time, with the store in
the branch delay slot and a `-1` displacement because the pointer has already
advanced. Neither handles overlap.

`memmove` selects the direction:

```
sltu  $at, $a1, $a0        # src < dst
beqz  $at, forward
addu  $v0, $a1, $a2        # src + n
sltu  $at, $a0, $v0        # dst < src + n
beqz  $at, forward
```

Backward copy only when `src < dst && dst < src + n`, which is exactly the
overlapping case where a forward copy would corrupt the source.

### Byte-at-a-time throughout

None of these use word-sized transfers even when both pointers are aligned. On
real hardware they are also being fetched uncached from ROM, so a bulk copy
through `A0(2Ah)` is slow on both counts. That is a property of the reference
implementation, not a requirement — see the spec for what we do about it.

## `memcmp` and `bcmp` result

Both return `a[i] - b[i]` at the first differing byte, using `lbu`, so the
comparison is unsigned-byte and the result is a signed difference in
`[-255, 255]`. `0` when the ranges are equal, when `n <= 0`, or when either
pointer is `NULL`.

`bcmp` and `memcmp` have byte-identical bodies apart from their addresses; they
appear to be the same source compiled twice, which is why both exist.
