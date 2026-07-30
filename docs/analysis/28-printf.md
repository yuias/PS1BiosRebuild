# Analysis: `printf`

`A0(3Fh)` and the engine behind it — 718 instructions, the largest single function read in
this project. It is what the deferred diagnostics in `DEV-1`, `FD-5a` and `FILE-12` are
waiting for.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc018e0 0xbfc01920   # A0(3Fh)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc00da0 0xbfc018dc   # the engine
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d880 0xbfc0d890   # its output thunk
```

## `A0(3Fh)` is a wrapper

Nine instructions. It spills `$a1`-`$a3` into its own frame and calls the engine with
descriptor `1`, the format, and a pointer to the spilled arguments:

```
printf(fmt, ...) { return vprintf(1, fmt, &varargs); }
```

So the engine is a `vfprintf`, and the descriptor it is handed is **ignored** — see
`PRN-3` below.

## Register roles in the engine

Worth writing down first; the rest is unreadable without it.

| Register | Holds |
| --- | --- |
| `$18` | the format pointer |
| `$19` | the varargs pointer |
| `$17` | flags |
| `$21` | field width |
| `$6` | precision, `-1` for none |
| `$20` | the sign character to emit, `0` for none |
| `$22` | the digits/string pointer |
| `$23` | its length |
| `$fp` | the `ctype` table, at `0xBFC0DDB0` |
| `sp+0x1DC` | the digit alphabet pointer, **and** the top of the conversion buffer |
| `sp+0x224` | the running output count — the return value |

`$7`-`$13` and `$ra` are loaded with the constants `'*' 'D' '2' '-' ' ' '#' '+' '0'` and
reloaded after every call, which is what makes the disassembly so repetitive.

## Flags

| Bit | Set by |
| --- | --- |
| `0x01` | `l`, and implicitly by `D`, `O`, `U` |
| `0x02` | `L` |
| `0x04` | `h` |
| `0x08` | `#` |
| `0x10` | `-`, and by a negative `*` width |
| `0x20` | `0` |
| `0x40` | internal: emit the `0x` prefix |

`0x02` (`L`) is set and never read — there is no floating point here.

## The conversion set

The dispatcher is a **binary search over the character**, not a jump table.

| Spec | Meaning |
| --- | --- |
| `c` | character |
| `d` `i` | signed decimal |
| `D` | signed decimal, long |
| `o` | octal; `O` is octal, long |
| `u` | unsigned decimal; `U` is unsigned decimal, long |
| `x` | lower-case hex; `X` is upper-case hex |
| `p` | pointer — hex, lower case, no sign |
| `s` | string |
| `n` | store the count so far |
| anything else | the character is emitted literally |

`%%` is not a case: it falls to the default and emits `%`. A `NUL` inside a spec ends the
format and returns.

No floating point. `e f g E F G` all fall through to the default and print themselves.

## Parsing

```
flags, width, precision reset
loop:
  c = *++fmt
  ' '  -> sign = ' ' if no sign chosen yet
  '+'  -> sign = '+'                       (unconditional, so '+' beats ' ')
  '-'  -> flags |= 0x10
  '#'  -> flags |= 0x08
  '0'  -> flags |= 0x20                    (does NOT start the width)
  '*'  -> width = *args++; if negative, negate it AND fall into '-'
  1-9  -> width = decimal digits
  '.'  -> precision: '*' takes an argument, else decimal digits;
          a negative result becomes -1, i.e. "no precision"
  h l L -> flags
  otherwise -> a conversion, below
```

The digit loops classify with `ctype[c] & 0x04` and guard on `c < 0x80`, so a high byte
never indexes past the ASCII half.

A negative `*` width setting left-alignment is done by *falling through* into the `-`
handler — one instruction, and it happens to match C.

## The number conversion

```
if (precision >= 0) flags &= ~0x20          # a precision cancels '0'
if (value == 0 && precision == 0) length = 0
else repeat { *--buf = digits[value % radix]; value /= radix } while (value)
if (# flag && radix == 8 && *buf != '0') *--buf = '0'
digits pointer := lower-case table          # restored, see PRN-6
length = bufferTop - buf
```

`radix` is `10`, `8` or `16`; `digits` is `"0123456789abcdef"` at `0xBFC0DD60`, or
`"0123456789ABCDEF"` at `0xBFC0DD7C` for `%X`.

The `divu` carries the compiler's `break 0x7` guard, unreachable because the radix is
always an immediate.

## Emitting a field

In this order:

1. **Leading spaces**, only when neither `-` nor `0` is set, until the width is reached.
2. **The sign**, if any.
3. **`0` then the conversion character**, when flag `0x40` is set. Not a literal `'x'` —
   it re-reads `*fmt`, which is why `%#X` gives `0X` and `%#x` gives `0x`.
4. **Zero padding to the width**, only when `0` is set and `-` is not.
5. **Zero padding to the precision.**
6. **The digits or the string.**
7. **Trailing spaces**, when `-` is set.
8. `count += max(fieldWidth, width)`.

### The precision counts the sign

Step 5 pads from the **total** — digits plus the sign plus any `0x` prefix — up to the
precision, and the sign has already been emitted at step 2. So `%.5d` of `-42` gives
`-0042`: five characters in total, not five digits.

C specifies the precision as a minimum number of *digits*, so this is a real difference
and not a rounding of one.

### A dead loop

The instruction before the second zero-padding loop sets its counter to `-1` and the loop
is `bltz`-guarded, so the body is unreachable. Nothing is lost by omitting it; it is
recorded so a later reader does not go looking for what it did.

## `%s`

```
s = *args++
if (s == 0) s = "(null)"
if (precision < 0) length = strlen(s)
else                length = min(precision, memchr(s, 0, precision) ? index : precision)
```

`memchr` and `strlen` are called directly — both are ROM-resident A-functions and so is
this, so no vector is needed (`SYS-11`).

A null pointer prints `(null)`, from `0xBFC0DD74`.

## `%n`

Stores the running count through the pointer argument: a word for `l` and for the default,
a halfword for `h`. It emits nothing and does not go through the field path.

## `%c`

The character is placed in the conversion buffer with length 1 and takes the ordinary
field path, so width and left-alignment apply to it.

## Length modifiers

`l` selects a word. `h` uses **`lh`** — a *sign-extended* halfword — and still advances
the argument pointer by four.

So `%hx` of `(short)-1` formats `0xFFFFFFFF`, not `0xFFFF`: the sign extension happens
before the conversion treats the value as unsigned. C would promote to `int` and then
convert, giving `0xFFFF`.

`L` sets a flag nothing reads.

## Two things that are not established

- **The descriptor argument is ignored.** The engine takes one and every `putchar` it
  makes goes to descriptor 1 (`CHR-3d`). Whether the argument is vestigial or whether
  another caller passes something else is not visible from here — `A0(3Fh)` is the only
  caller read.
- **`%X` followed by a zero-valued conversion.** The digit table is restored to lower case
  at the end of the conversion loop, but a value of `0` with a precision of `0` skips that
  loop entirely — and so skips the restore. `printf("%.0X%x", 0, 255)` would emit `FF`.
  The path is real; whether anything reaches it is another matter.

## What this leaves

Settled: every conversion, every flag, the padding order, the counting, and the two
places the behaviour departs from C.

Not settled:

- `sprintf`/`sscanf` and the rest of the family, if they exist.
- What the descriptor argument is for.
- `0xBFC02CC0` and `0xBFC03494` are assumed to be `memchr` and `strlen` from their use
  here; neither was disassembled.
