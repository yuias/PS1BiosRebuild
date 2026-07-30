# Analysis: Character I/O

`B0(3Ah)` through `B0(3Fh)`, the eight-column terminal behaviour `putchar` implements, and
the A0 aliases `C0(1Ch)` publishes them under. `printf` outputs one character at a time
through `B0(3Dh)`, so this is what has to exist before it can.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3ff0 0x4024   # getchar
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4024 0x406c   # getc
tools/romdis.py assets/SCPH-7000.bin $K --range 0x406c 0x4134   # putchar
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4134 0x4164   # putc
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4164 0x4304   # gets
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4304 0x4360   # puts
tools/romdis.py assets/SCPH-7000.bin $K --range 0x540 0x598     # C0(1Ch)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d880 0xbfc0d890   # printf's thunk
```

## Identification

| Slot | Address | Function |
| --- | --- | --- |
| `B0(3Ah)` | `0x4024` | `getc(fd)` |
| `B0(3Bh)` | `0x4134` | `putc(c, fd)` |
| `B0(3Ch)` | `0x3FF0` | `getchar()` |
| `B0(3Dh)` | `0x406C` | `putchar(c)` |
| `B0(3Eh)` | `0x4164` | `gets(buf)` — an interactive line editor, **not read** |
| `B0(3Fh)` | `0x4304` | `puts(s)` |

## The A0 aliases are a shift, not a table

`C0(1Ch)` copies fourteen words out of the kernel, and reading them settles the mapping
exactly:

| A0 slots | B0 slots |
| --- | --- |
| `A0(00h)`-`A0(09h)` | `B0(32h)`-`B0(3Bh)` |
| `A0(3Bh)`-`A0(3Eh)` | `B0(3Ch)`-`B0(3Fh)` |

Both runs are contiguous and in order, so `A0(n) = B0(n + 0x32)` for the first and
`A0(n) = B0(n + 0x01)` for the second. There is no per-slot table — the reference copies
two ranges, which is what `SYS-7` already implements by copying from `kB0Table` directly.

Worth stating because the obvious guess is wrong in the second run: `A0(3Eh)` is **`puts`**,
not `putchar`. The names line up only after the shift.

Implementing `B0(3Ah)`-`B0(3Fh)` therefore publishes six A0 slots as a side effect, with
no change to `adjustA0Table`.

## `B0(3Dh)` `putchar(c)` — a terminal, not a wrapper

The interesting one. It keeps a **column counter** at `0x8910` — the variable
`docs/analysis/26` listed as cleared by `C0(1Bh)` and read by nothing, now accounted for.

```
putchar(c):
    if (c == '\t'):
        do { putchar(' ') } while (column % 8 != 0)
        return                          # the tab itself is never written
    if (c == '\n'):
        putchar('\r')
        column = 0
        write(1, &c, 1)                 # then the '\n'
        return
    if (ctype[c] & 0x97) column += 1
    write(1, &c, 1)
```

Four things:

- **A tab is expanded, not written.** It becomes one or more spaces, at least one, up to
  the next multiple of eight. The `'\t'` byte never reaches `write`.
- **A newline is CRLF.** `'\r'` is emitted first, through `putchar` itself, and it takes
  the general path — `ctype['\r']` is `0x08`, which the mask rejects, so it does not
  advance the column. Then the column resets and the `'\n'` is written.
- **The column advances only for `ctype[c] & 0x97`**, which is
  `upper | lower | digit | punct | 0x80`. Space is `0x18` — punct is set — so a space does
  advance, which is what makes the tab loop terminate.
- **Output is always descriptor 1.** Not the caller's choice, and not the device's: the
  `1` is an immediate.

### Flag bit `0x80` is dead in the ASCII half

The mask includes `0x80`, a `ctype` bit nothing else tests and `docs/spec/05` never named.
Reading the reference's table, no entry in `0x00`-`0x7F` sets it, so over ASCII the mask
behaves as `0x17`. It can only matter in `0x80`-`0xFE`, which `CVT-2a` classifies as zero
here — so a high byte advances the column in the reference and does not in ours. A
one-column difference on a path `CVT-2a` already documents as a deviation.

### The signed remainder is dead too

The loop computes `column % 8` with the compiler's signed-remainder sequence, including
the `-8` correction for a negative dividend. The column only ever increments or resets to
zero, so it cannot be negative. Reproducing the correction would be reproducing codegen,
not behaviour.

## `B0(3Ah)` `getc(fd)`

```
char c;
if (read(fd, &c, 1) > 0) return (int8_t)c;
return -1;
```

The byte is sign-extended, so `0xFF` comes back as `-1` — **the same value as the failure
return**. A caller cannot distinguish end of input from a byte of `0xFF`.

## `B0(3Ch)` `getchar()`

```
char c;
read(0, &c, 1);              # result IGNORED
return (int8_t)(c & 0x7F);
```

Not `getc(0)`, despite the name. Two differences:

- **The mask is `0x7F`, not `0xFF`.** The eighth bit is discarded, so it can never return
  a negative value and never returns `-1`.
- **The read's result is not checked.** On end of input, or on a read that fails outright,
  it returns whatever the uninitialised stack byte held.

## `B0(3Bh)` `putc(c, fd)`

```
write(fd, &c, 1)
```

Arguments in that order — the character first, the descriptor second, which is the
opposite of `fputc`. Returns `write`'s result.

**It does not go through `putchar`**, so none of the terminal behaviour applies: no tab
expansion, no CRLF, no column tracking. `putc(c, 1)` and `putchar(c)` are different
functions with different output.

## `B0(3Fh)` `puts(s)`

```
if (s == 0) s = "<NULL>"
while ((c = *s++) != 0) putchar(c)
```

- **No trailing newline**, unlike C's `puts`.
- **A null pointer prints `"<NULL>"`** rather than faulting. The string is at `0x7210`.
- Goes through `putchar`, so it does get the tab and CRLF handling.
- No meaningful return value: `$v0` is left holding whatever the last `putchar` returned,
  and for an empty string, whatever the caller passed in.

## `B0(3Eh)` `gets(buf)` — not read

An interactive line editor: it loops on `getchar` and branches on `0x08`, `0x09`, `0x0A`,
`0x0D`, `0x16` and `0x7F`, echoing as it goes. About `0x1A0` bytes.

Deliberately left for its own pass. Nothing here or in `printf` calls it, and specifying
an echoing line editor properly means settling six control-character cases and the
interaction with the column counter.

## What this leaves

Settled: five of the six functions, the column counter, the tab and newline expansion, and
the A0 alias mapping.

Not settled:

- `B0(3Eh)` `gets`, above.
- `ctype` flag `0x80`'s meaning, though its effect here is now known.
- What `0x890C` is. `C0(1Bh)` clears it next to the column counter and nothing read so far
  touches it again.
