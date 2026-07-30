# Analysis: Character Classes and Numeric Conversion

Covers `A0(0Ah)`, `A0(0Ch)`-`A0(12h)`, `A0(25h)`, `A0(26h)` and the ROM character
classification table they all share.

Reproduce with, for example:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02738 0xbfc02918   # strtol
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02ea0 0xbfc02f18   # toupper/tolower
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc022c0 0xbfc02320   # todigit
```

## Identification

| Slot | Address (v4.0) | Size | Function |
| --- | --- | --- | --- |
| `A0(0Ah)` | `0xBFC022C0` | `0x2D0` | `todigit(c)` |
| `A0(0Bh)` | `0xBFC02590` | `0x20` | `atof(s)` — forwards to `A0(32h)` with a null endptr |
| `A0(0Ch)` | `0xBFC025B0` | `0x188` | `strtoul(s, endptr, base)` |
| `A0(0Dh)` | `0xBFC02738` | `0x1E0` | `strtol(s, endptr, base)` |
| `A0(0Eh)` | `0xBFC02918` | `0x1C` | `abs(n)` |
| `A0(0Fh)` | `0xBFC02934` | `0x1C` | `labs(n)` — byte-identical to `A0(0Eh)` |
| `A0(10h)` | `0xBFC02950` | `0x1A0` | `atoi(s)` |
| `A0(11h)` | `0xBFC02AF0` | `0x20` | `atol(s)` — forwards to `A0(10h)` unchanged |
| `A0(12h)` | `0xBFC02B10` | `0x40` | `atob(s, out)` |
| `A0(25h)` | `0xBFC02EA0` | `0x3C` | `toupper(c)` |
| `A0(26h)` | `0xBFC02EDC` | `0x3C` | `tolower(c)` |

`A0(0Eh)`/`A0(0Fh)` are byte-identical, like `index`/`strchr` in the string group —
`abs` and `labs` coincide on a 32-bit target.

`strtoul` versus `strtol` was settled by looking for negation: `A0(0Dh)` contains a
`negu` and a `'-'` comparison, `A0(0Ch)` contains neither. `A0(10h)` also has both,
so it is a signed parser too.

## The character classification table

All of these read one shared table. It lives at **`0xBFC0DDB0`** in v4.0, and the
entry for character `c` is at **`base + 1 + c`**.

The `+1` is not an accident. It makes index `-1` valid, so `EOF` has its own slot
at `base + 0` — the same layout BSD's `_ctype_` uses.

### Extent

The table occupies `0xBFC0DDB0`-`0xBFC0DEAF`, `0x100` bytes: the `EOF` slot plus
entries for `0x00`-`0xFE`.

`0xBFC0DEB0` — where the entry for `c == 0xFF` would be — is the first byte of the
string `"dw"`, followed by `"0x01(%08x)\n"` and `"GPU_sync(FG)"`. So a lookup for
`0xFF` reads unrelated string data. The accessors mask with `andi 0xff` and index
unconditionally, so this is reachable.

### Bit meanings

Established from the code that tests them, not assumed:

| Bit | Meaning | Established by |
| --- | --- | --- |
| `0x01` | upper case | `tolower` tests it before adding `0x20` |
| `0x02` | lower case | `toupper` tests it before subtracting `0x20` |
| `0x04` | digit | `todigit` tests it before subtracting `'0'` |
| `0x08` | white space | `strtol`/`strtoul`/`atoi` skip leading characters with it |
| `0x10` | punctuation | table contents (`!`-`/`, `:`-`@`, `[`-`` ` ``, `{`-`~`) |
| `0x20` | control | table contents (`0x00`-`0x1F`, `0x7F`) |
| `0x40` | hex digit | table contents (`A`-`F`, `a`-`f`) |
| `0x80` | unknown | set only for entries at or above `0x80` |

`todigit` also tests `flags & 0x03`, i.e. "upper or lower", to decide a character is
a letter.

### ASCII entries are derivable

For `0x00`-`0x7F` the contents follow a small set of rules exactly — verified by
generating the table from the rules and comparing all 128 entries:

| Range | Flags |
| --- | --- |
| `EOF` slot | `0x00` |
| `0x00`-`0x08`, `0x0E`-`0x1F`, `0x7F` | `0x20` control |
| `0x09`-`0x0D` | `0x08` space |
| `0x20` (the space character) | `0x18` space + punct |
| `0x21`-`0x2F`, `0x3A`-`0x40`, `0x5B`-`0x60`, `0x7B`-`0x7E` | `0x10` punct |
| `0x30`-`0x39` | `0x04` digit |
| `0x41`-`0x46` | `0x41` upper + hex |
| `0x47`-`0x5A` | `0x01` upper |
| `0x61`-`0x66` | `0x42` lower + hex |
| `0x67`-`0x7A` | `0x02` lower |

The space character carrying `punct` as well as `space` is mildly unusual — BSD
pairs `space` with a separate "blank" bit instead — but it is consistent across all
three reference images.

### Entries `0x80`-`0xFE` are unresolved

93 of those 127 entries are non-zero, and the combinations are not coherent under
the bit meanings above: `0x92` has upper, lower, digit **and** space all set, which
no single character can be.

They are byte-identical across `SCPH-1000`, `SCPH-7000` and `SCPH-7502`, so they are
not adjacent unrelated data that happened to land there — or at least, if they are,
the neighbouring module is the same in all three builds. Whether this range encodes
some non-ASCII classification (the BIOS is of Japanese origin, so a Shift-JIS lead
or trail byte scheme is a candidate) or is simply unused padding that the accessors
can nonetheless reach has not been established.

Our table classifies `0x80`-`0xFF` as `0x00`; see the spec for why.

## `todigit`

```
c = (signed char)c
flags = ctype[c & 0xff]
if (flags & 0x04) return c - '0'
if (flags & 0x03) return tolower(c) - 0x57
return 0x0098967F
```

`0x57` is 87, so `'a'` → 97 - 87 = 10 and `'z'` → 35. The sentinel `0x0098967F` is
decimal **9999999**, returned for anything that is neither a digit nor a letter.

The sentinel choice matters: the parsers test `todigit(c) < base` as an *unsigned*
comparison, so any value larger than the base terminates the scan. 9999999 exceeds
every legal base, and so does every letter value above the base.

## `toupper` / `tolower`

```
toupper:  c = (signed char)c; if (ctype[c & 0xff] & 0x02) c = (signed char)((c & 0xff) - 0x20); return c
tolower:  c = (signed char)c; if (ctype[c & 0xff] & 0x01) c = (signed char)((c & 0xff) + 0x20); return c
```

Both sign-extend on entry and again after adjusting, so the result for a high byte
is a **negative** value: `tolower(0xE1)` returns `-31`, not `225`.

## `strtol` — substantially non-standard

Reading the disassembly in order:

### 1. Null string

`s == NULL` returns `0` immediately, without touching `endptr`.

### 2. Leading white space

Characters with the space flag are skipped.

### 3. A run of minus signs, each toggling the sign

```
addiu $v0, $zero, 0x2d       # '-'
bne   $v0, $a0, past_sign
sltiu $at, $s3, 0x2          # (delay slot)
loop:
lb    $a0, 1($s0)
addiu $s0, $s0, 1
beq   $v0, $a0, loop
negu  $s4, $s4               # delay slot -- runs every iteration
```

The `negu` sits in the loop's delay slot, so it executes once per iteration
including the final non-taken one. Each `'-'` therefore flips the sign:

- `"-5"` → `-5`
- `"--5"` → `+5`
- `"---5"` → `-5`

Standard `strtol` stops at the first sign and would report no conversion for
`"--5"`.

There is no `'+'` handling at all.

### 4. Base normalisation

```
if (base < 2 || base >= 0x25) base = 0;    # 0x25 = 37, so 2..36 survive
if (base == 0) base = 10;
```

An out-of-range base silently becomes 10. There is no "base 0 means auto-detect"
behaviour — base 0 is simply another out-of-range value that becomes 10.

### 5. Prefixes override the caller's base

```
if (*p == '0') {
    p++;
    if (*p == 'B' || *p == 'b') { p++; base = 2;  }
    else if (*p == 'X' || *p == 'x') { p++; base = 16; }
    /* else: the '0' stays consumed and base is unchanged */
} else if (toupper(*p) == 'O') {
    p++; base = 8;
}
```

Three deviations here:

- **`0b` selects binary.** C has no binary prefix.
- **A leading `O` or `o` selects octal**, consuming that character. `"O777"` parses
  as 511. C has no such form; octal is `0777`.
- **A bare leading `0` does not select octal**, and the prefix applies regardless of
  the base the caller passed. C only honours `0x` when the base is 0 or 16.

### 6. Accumulation, no overflow detection

```
multu $s2, $s3                # acc * base
mflo  $s2
addu  $s2, $s2, $s1           # + digit
```

Low word only, so overflow wraps silently. There is no clamp to `LONG_MAX` or
`LONG_MIN`, and no `errno` to set.

Curiously the function computes `0xFFFFFFFF / base` and stores it on the stack, then
never reads it — the makings of an overflow check that was not finished. The
`break 0x7` guarding that division is likewise unreachable, because `base` was
forced into `2..36` beforehand.

### 7. `endptr` is written unconditionally

```
addiu $s0, $s0, -1
sw    $s0, 0($t5)
```

`endptr` is not checked for null, so passing `NULL` faults. Note also that when no
digits are consumed, `endptr` points at the first non-digit **after** the white
space, sign and prefix were consumed — it does not rewind to `s` the way standard
`strtol` does for a failed conversion.

## `strtoul`

Same structure with the sign step absent, and an unsigned result.

## `atoi` and `atol`

`atoi` is its own `0x1A0`-byte parser rather than a call into `strtol`. Its constant
pool contains `'-'`, `'0'`, `'B'`, `'b'`, `'X'`, `'x'` and `10` — but **not `'O'`**.

So `atoi` has the sign-run behaviour and the `0b`/`0x` prefixes, but not the
`O`-means-octal form. Implementing it as `strtol(s, &tmp, 10)` would therefore be
wrong for an input like `"O777"`, which `strtol` reads as octal and `atoi` reads as
zero.

`atol` is a bare forwarder to `atoi` with no argument changes.

## `atob`

```
atob(s, out):
    long v = strtol(s, &end, 10);
    *out = v;
    return end;
```

It returns the end pointer, not a success flag, and writes through `out`
unconditionally, so a null `out` faults.
