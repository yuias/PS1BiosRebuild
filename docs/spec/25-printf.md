# Specification: `printf`

Derived from `docs/analysis/28-printf.md`. `A0(3Fh)` and the engine behind it.

Landing this closes the three deferrals that have been accumulating: `DEV-1`'s
`PrintInstalledDevices`, `FD-5a`'s full-table message and `FILE-12`'s `lseek` and
`read`/`write` diagnostics.

## PRN-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(3Fh)` | `printf` | `int32_t (const char* fmt, ...)` |

The engine is internal and takes `(fd, fmt, va_list)`. It is separated because that is how
the reference is built and because it is the only part worth host-testing.

## PRN-2: The conversion set

| Spec | Meaning |
| --- | --- |
| `c` | character |
| `d` `i` | signed decimal |
| `D` | signed decimal, implicitly `l` |
| `o` `O` | octal, `O` implicitly `l` |
| `u` `U` | unsigned decimal, `U` implicitly `l` |
| `x` `X` | hex, lower and upper case |
| `p` | pointer: hex, lower case, no sign |
| `s` | string |
| `n` | store the running count |

Flags `- + space # 0`; width as digits or `*`; precision after `.` as digits or `*`;
length modifiers `h`, `l`, `L`.

### PRN-2a: There is no `%%` case, and it does not need one

`%` is not in the dispatcher. It falls to the default, which emits the character
literally — so `%%` prints `%` by the same route that makes `%q` print `q`.

Anything unrecognised prints itself. **There is no floating point**: `e f g E F G` all
take that path and print their own letter, which is a visible difference from a hosted
`printf` and is what `CVT`'s deferral of `strtod` implies for the output side.

### PRN-2b: `L` is accepted and ignored

The reference sets a flag for it and never reads it. Kept, so a format string carrying
`%Lf` consumes the same characters and produces the same output as the reference.

## PRN-3: The descriptor argument is ignored

The engine takes a descriptor and never uses it: every character goes through `putchar`,
which writes to descriptor 1 by `CHR-3d`.

Reproduced rather than tidied. Both `A0(3Fh)`'s `1` and the engine's parameter are kept,
because removing either would be a guess about a function whose other callers, if any,
have not been read.

## PRN-4: Parsing

```
' '  sign = ' ', only if no sign has been chosen
'+'  sign = '+', unconditionally
'-'  left-align
'#'  alternate form
'0'  zero-pad; does NOT begin the width
'*'  width from the argument; if negative, negate it and set left-align
1-9  width, decimal
'.'  precision: '*' takes an argument, else decimal; a negative value means "none"
h l L  length
```

### PRN-4a: `+` beats a space regardless of order

The space handler only assigns when no sign has been chosen; the `+` handler assigns
unconditionally. So `% +d` and `%+ d` agree. This matches C, and it matches by mechanism
rather than by a check.

### PRN-4b: Digit runs are classified, and bounded

Both the width and the precision loops test `ctype[c] & kCtypeDigit` and guard on
`c < 0x80` first, so a high byte can never index past the classification table's ASCII
half. Ours does the same with a range test, on `CHR-3c`'s reasoning.

## PRN-5: The number conversion

```
if (precision >= 0) drop the '0' flag        # a precision cancels zero-padding
if (value == 0 && precision == 0) emit nothing
else convert least-significant digit first into a buffer filled backwards
if ('#' and octal and the leading digit is not '0') prepend '0'
```

The radix is 10, 8 or 16 and the alphabet is `"0123456789abcdef"`, or the upper-case
alphabet for `%X`.

### PRN-5a: `h` sign-extends before the conversion

The reference loads a `h`-modified argument with a **sign-extended** halfword and then
treats the result as unsigned where the conversion is unsigned. So `%hx` of `(short)-1`
prints `ffffffff`.

C promotes to `int` and converts, giving `ffff`. This is a real difference, it is
observable, and `HEAP-0` says to keep it.

The argument pointer still advances by four either way.

## PRN-6: The field

In order:

1. Leading spaces, when neither `-` nor `0` is set, up to the width.
2. The sign.
3. `0` followed by **the conversion character**, when `#` was given with `x` or `X` and
   the value is non-zero.
4. Zero padding up to the width, when `0` is set and `-` is not.
5. Zero padding up to the precision.
6. The digits or the string.
7. Trailing spaces, when `-` is set.

### PRN-6a: The prefix re-reads the format

Step 3 emits `'0'` and then the character the format pointer is sitting on, not a literal
`'x'`. That is how `%#X` produces `0X` and `%#x` produces `0x` from one code path.

Reproduced as written, because writing it as a literal would need a second branch and
would be a different program with the same output.

### PRN-6b: The precision counts the sign and the prefix

Step 5 pads from the field's **total** — digits plus sign plus any prefix — rather than
from the digit count, and the sign has already been emitted.

So `%.5d` of `-42` gives `-0042`, five characters in total. C specifies the precision as a
minimum number of digits and gives `-00042`.

A genuine departure from C, observable, and kept.

### PRN-6c: The count is the field width, not the characters emitted

Each conversion adds `max(fieldContent, width)` to the running total, and each literal
character adds one. The return value is that total.

## PRN-7: `%s`

```
if (s == null) s = "(null)"
length = precision < 0 ? strlen(s) : min(precision, index of the first NUL within it)
```

A null pointer prints `(null)` rather than faulting — the same convention `CHR-7`'s `puts`
uses with `<NULL>`, and note the two spellings differ.

## PRN-8: `%n`

Stores the running count through the argument: a halfword for `h`, a word otherwise. It
emits nothing and skips the field path entirely.

## PRN-9: `%c`

Goes through the field path with a length of one, so width, `-` and zero-padding all
apply to a single character.

## PRN-10: What is not reproduced

- **The dead second zero-padding loop.** Its counter is set to `-1` immediately before a
  `bltz` guard, so the body is unreachable. Omitted; recorded in the analysis so a later
  reader does not go looking for it.
- **The `divu` breakpoint guard.** The radix is always an immediate, so it cannot fire.
- **The uppercase leak.** `%X` sets the digit alphabet and the end of the conversion loop
  restores it — but a value of `0` with a precision of `0` skips the loop and so skips the
  restore, leaving the next conversion upper-case. Ours restores unconditionally.

  This one is a **deviation, not a simplification**, and is called out rather than
  buried: `printf("%.0X%x", 0, 255)` gives `FF` in the reference and `ff` here. It is
  preserved-by-omission because the reference's behaviour depends on a register left over
  from a skipped loop, which is the kind of thing `HEAP-0` treats as an accident rather
  than a result. If a caller is ever found that depends on it, this is the requirement to
  revisit.

## PRN-11: Portable

Arithmetic, a classification test and a call to `putchar`. `CHR-9` already established
that the character layer needs nothing target-only, so neither does this.

`A0(3Fh)` is ROM-resident and so is the engine, so they can call each other directly; the
engine's calls to `strlen` and `memchr` are ROM-to-ROM as well (`SYS-11`).

## PRN-12: What is deliberately absent

- `sprintf`, `sscanf` and the rest of the family, if the reference has them.
- Floating point, per `PRN-2a`.
- Any interpretation of the descriptor argument, per `PRN-3`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| PRN-1 | `A0(3Fh)`, over an internal `(fd, fmt, args)` engine. |
| PRN-2 | `c d i D o O u U x X p s n`, flags, width, precision, `h l L`. |
| PRN-2a | No `%%` case: unrecognised specs print themselves. No floating point. |
| PRN-2b | `L` is parsed and ignored. |
| PRN-3 | The descriptor argument is ignored; output is always descriptor 1. |
| PRN-4 | Flag, width and precision parsing as tabulated. |
| PRN-4a | `+` beats a space whichever came first. |
| PRN-4b | Digit runs are classified and bounded below `0x80`. |
| PRN-5 | Backwards conversion at radix 10, 8 or 16. |
| PRN-5a | `h` sign-extends first, so `%hx` of `(short)-1` is `ffffffff`. |
| PRN-6 | The seven-step field order. |
| PRN-6a | The `#` prefix re-reads the conversion character. |
| PRN-6b | The precision counts the sign and prefix — `%.5d` of `-42` is `-0042`. |
| PRN-6c | The count adds `max(content, width)` per conversion. |
| PRN-7 | `%s` prints `(null)` for a null pointer. |
| PRN-8 | `%n` stores a word, or a halfword under `h`. |
| PRN-9 | `%c` takes the ordinary field path. |
| PRN-10 | Dead code and the uppercase leak are not reproduced. |
| PRN-11 | Portable; ROM-resident with its callees. |
| PRN-12 | No `sprintf` family, no floating point. |
