# Specification: Character Classes and Numeric Conversion

Derived from `docs/analysis/07-numeric-conversion.md`. Pure functions, host-tested.

## CVT-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(0Ah)` | `todigit` | `int32_t (int32_t c)` |
| `A0(0Ch)` | `strtoul` | `uint32_t (const char* s, char** endptr, int32_t base)` |
| `A0(0Dh)` | `strtol` | `int32_t (const char* s, char** endptr, int32_t base)` |
| `A0(0Eh)` | `abs` | `int32_t (int32_t n)` |
| `A0(0Fh)` | `labs` | `int32_t (int32_t n)` |
| `A0(10h)` | `atoi` | `int32_t (const char* s)` |
| `A0(11h)` | `atol` | `int32_t (const char* s)` |
| `A0(12h)` | `atob` | `char* (const char* s, int32_t* out)` |
| `A0(25h)` | `toupper` | `int32_t (int32_t c)` |
| `A0(26h)` | `tolower` | `int32_t (int32_t c)` |

`A0(0Bh)` (`atof`) is out of scope: it forwards to `A0(32h)` (`strtod`), which needs
software floating point. That is its own group.

`abs` and `labs` share one implementation, as `index`/`strchr` do in the string
group.

## CVT-2: The character classification table

One table backs `todigit`, `toupper`, `tolower` and the three parsers.

Layout: the entry for character `c` is at `base + 1 + c`, so index `-1` (`EOF`) has
its own slot. Flag bits:

| Bit | Meaning |
| --- | --- |
| `0x01` | upper case |
| `0x02` | lower case |
| `0x04` | digit |
| `0x08` | white space |
| `0x10` | punctuation |
| `0x20` | control |
| `0x40` | hex digit |

Contents for `EOF` and `0x00`-`0x7F` must match the table in
`docs/analysis/07-numeric-conversion.md`, which is generated from rules rather than
transcribed. The space character carries `space | punct`, matching the reference.

### CVT-2a: `0x80`-`0xFF` classify as zero — a deviation

The reference has non-zero entries for most of `0x80`-`0xFE` whose meaning is not
established: the flag combinations are self-contradictory under the bit assignments
above. It also reads one byte past its table for `c == 0xFF`, landing in string data.

Our table classifies `0x80`-`0xFF` as `0x00`, i.e. no class. This is a deliberate
deviation, chosen over the alternatives:

- Copying the reference bytes verbatim would put 128 bytes of unexplained data in the
  source, which the clean-room policy rules out and which nobody could maintain.
- Guessing a Shift-JIS or other scheme would be inventing behaviour.

The observable effect is confined to non-ASCII input: `todigit(0x92)` returns the
sentinel here where the reference returns `0x62`. Nothing can reasonably depend on
that, since the reference value is a classification no character can actually have.

Revisit if the range's purpose is established.

## CVT-3: `todigit`

```
c is narrowed to signed char
if digit  -> c - '0'                 (0..9)
if letter -> tolower(c) - 0x57       (10..35)
otherwise -> 9999999
```

The sentinel must be exactly `9999999` (`0x0098967F`). The parsers rely on it: they
test `todigit(c) < base` as an **unsigned** comparison, so the sentinel must exceed
every legal base.

## CVT-4: `toupper` / `tolower`

`toupper` adjusts only when the lower-case flag is set; `tolower` only when the
upper-case flag is set. Both narrow to `signed char` on entry and again after
adjusting, so a high byte comes back **negative**: `tolower(0xE1)` is `-31`.

Characters with no case are returned unchanged.

## CVT-5: `abs` / `labs`

`n < 0` → `-n`, else `n`. Implemented with a wrapping negate, so `abs(INT32_MIN)`
returns `INT32_MIN` rather than trapping.

## CVT-6: `strtol`

In order:

1. `s == nullptr` → return `0`, leaving `endptr` untouched.
2. Skip characters with the white-space flag.
3. **Consume a run of `'-'`, toggling the sign for each one.** `"-5"` → `-5`,
   `"--5"` → `+5`, `"---5"` → `-5`. There is no `'+'` handling.
4. If `base < 2 || base > 36`, set `base = 10`. Base `0` is not "auto-detect"; it is
   just out of range and becomes 10.
5. Apply a prefix, **overriding `base`**:
   - leading `'0'` then `'b'`/`'B'` → base 2
   - leading `'0'` then `'x'`/`'X'` → base 16
   - leading `'0'` then anything else → the `'0'` is consumed, base unchanged
     (a bare leading zero does **not** mean octal)
   - first character `'o'`/`'O'` → base 8, that character consumed
6. Accumulate while `(uint32_t)todigit(c) < (uint32_t)base`, as
   `acc = acc * base + digit`, wrapping on overflow. **No clamping, no error
   reporting.**
7. Write the cursor to `*endptr` **unconditionally** — `endptr` must not be null —
   then return `acc * sign`.

Note on step 7: when no digits are consumed, `endptr` points after the white space,
sign and prefix, not back at `s`. Standard `strtol` rewinds to `s` when no conversion
happens; this does not.

## CVT-7: `strtoul`

`strtol` without step 3, returning an unsigned result. Prefix and base handling are
identical.

## CVT-8: `atoi` / `atol`

`atoi` behaves like `strtol` with base 10 **except that it has no `'o'`/`'O'` octal
form**. `"O777"` is `0` to `atoi` and `511` to `strtol`.

It must therefore not be implemented as a call to `strtol`.

`atol` forwards to `atoi` unchanged.

## CVT-9: `atob`

```
atob(s, out):
    v = strtol(s, &end, 10)
    *out = v
    return end
```

Returns the end pointer, not a status. `out` is written unconditionally and must not
be null.

## CVT-10: ROM residency and host-testability

ROM-resident A-functions with no hardware access, so `tests/` builds them natively.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CVT-1 | Ten functions at the listed slots; `abs`/`labs` share an implementation. |
| CVT-2 | One classification table, `base + 1 + c` layout, flag bits as tabulated. |
| CVT-2a | `0x80`-`0xFF` classify as zero — a documented deviation. |
| CVT-3 | `todigit` returns `0..35` or exactly `9999999`. |
| CVT-4 | `toupper`/`tolower` narrow to signed char; high bytes come back negative. |
| CVT-5 | `abs` wraps rather than traps on `INT32_MIN`. |
| CVT-6 | `strtol` as specified, including the sign run and the base-overriding prefixes. |
| CVT-7 | `strtoul` is `strtol` without sign handling. |
| CVT-8 | `atoi` has no octal `'O'` form and is not a wrapper over `strtol`. |
| CVT-9 | `atob` returns the end pointer and writes through `out`. |
| CVT-10 | ROM-resident, no hardware dependencies. |
