# Specification: Character I/O

Derived from `docs/analysis/27-character-io.md`. `B0(3Ah)`-`B0(3Fh)` and the A0 slots
`C0(1Ch)` publishes them under.

`printf` emits one character at a time through `B0(3Dh)`, so this is its prerequisite —
and `B0(3Dh)` is where the terminal behaviour lives, not in `printf`.

## CHR-1: Slots

| Slot | Name | Signature | Also published as |
| --- | --- | --- | --- |
| `B0(3Ah)` | `getc` | `int32_t (int32_t fd)` | `A0(08h)` |
| `B0(3Bh)` | `putc` | `int32_t (int32_t c, int32_t fd)` | `A0(09h)` |
| `B0(3Ch)` | `getchar` | `int32_t ()` | `A0(3Bh)` |
| `B0(3Dh)` | `putchar` | `int32_t (int32_t c)` | `A0(3Ch)` |
| `B0(3Fh)` | `puts` | `void (const char* s)` | `A0(3Eh)` |

`B0(3Eh)` `gets` is **not** here (`CHR-8`), so `A0(3Dh)` keeps the unimplemented stub.

### CHR-1a: The A0 slots need no new code

`SYS-7`'s `adjustA0Table` already copies `B0(32h)`-`B0(3Bh)` to `A0(00h)`-`A0(09h)` and
`B0(3Ch)`-`B0(3Fh)` to `A0(3Bh)`-`A0(3Eh)`. The mapping is two contiguous ranges, which
the analysis confirms against the reference, so filling the B0 slots publishes the A0 ones
with no change to the adjuster.

Note the shift: `A0(3Eh)` is `puts`, not `putchar`. The names only line up after it.

## CHR-2: The column counter

`putchar` keeps a column position in an ordinary kernel variable, cleared by `C0(1Bh)`
(`CON-4`) along with the console.

It is the only state in this group, and it is what makes `putchar` a terminal rather than
a one-byte `write`.

## CHR-3: `putchar(c)`

```
if (c == '\t'):
    do { putchar(' ') } while (column % 8 != 0)
    return
if (c == '\n'):
    putchar('\r')
    column = 0
    write(1, &c, 1)
    return
if (ctype[c] & 0x97) column += 1
write(1, &c, 1)
```

### CHR-3a: A tab is expanded and never written

It becomes spaces up to the next multiple of eight, and **at least one** — the loop tests
after the first space, so a tab at a column that is already a multiple of eight still
emits one. The `'\t'` byte never reaches `write`.

### CHR-3b: A newline is CRLF

`'\r'` first, emitted through `putchar` so it takes the general path. `ctype['\r']` is
`kCtypeSpace`, which the mask rejects, so the carriage return does not advance the column
— then the column is reset and the `'\n'` is written.

### CHR-3c: The advance mask is exactly "printable"

The reference tests `ctype[c] & 0x97` — `upper | lower | digit | punct | 0x80`. Checked
against all 256 entries of the reference table, that selects exactly `0x20`-`0x7E`.
Space is `kCtypeSpace | kCtypePunct`, so it advances, which is what terminates `CHR-3a`'s
loop; `0x7F` is control and does not.

Two things follow, and both were worth checking rather than assuming:

- `0x80` is a `ctype` bit `docs/spec/05` never named and nothing else tests. **No entry
  anywhere in the table sets it**, so it contributes nothing at all.
- **No entry in `0x80`-`0xFF` sets any of the mask's bits either.** So `CVT-2a`'s
  deviation — we classify the high half as zero and the reference does not — is invisible
  here. `putchar` behaves identically across the whole byte range.

The range test is therefore not an ASCII-only approximation of the table, as most such
substitutions are. It agrees on all 256 values.

### CHR-3d: Output is always descriptor 1

An immediate, not the caller's choice and not looked up. `putchar` cannot be redirected.

### CHR-3e: The signed remainder is not reproduced

The reference computes `column % 8` with the compiler's signed sequence, including the
correction for a negative dividend. The column only increments or resets to zero, so it
cannot be negative; reproducing the correction would be reproducing codegen. `column % 8`
on an unsigned counter is exactly equivalent.

## CHR-4: `getc(fd)`

```
char c;
if (read(fd, &c, 1) > 0) return (int8_t)c;
return -1;
```

### CHR-4a: `0xFF` is indistinguishable from failure

The byte is sign-extended, so a data byte of `0xFF` returns `-1` — the same value as the
read failing. Preserved: it is an observable result, and narrowing it would change what a
caller reading binary sees.

## CHR-5: `getchar()`

```
char c;
read(0, &c, 1);
return (int8_t)(c & 0x7F);
```

**Not `getc(0)`.** Two differences, both preserved:

- The mask is `0x7F`, so the result is never negative and `-1` never comes back.
- The read's result is **not checked**, so at end of input it returns whatever the
  uninitialised stack byte held.

### CHR-5a: The uninitialised read is bounded, not reproduced

Returning stack garbage is undefined behaviour, so `HEAP-0` says do not reproduce it.
Ours reads a zero-initialised local, so a failed read yields `0`. The difference is
visible only on a path where the reference's answer is meaningless anyway.

The **missing check** is reproduced — `getchar` still cannot report end of input. Only the
garbage is not.

## CHR-6: `putc(c, fd)`

```
write(fd, &c, 1)
```

Character first, descriptor second — the opposite of `fputc`.

### CHR-6a: It does not go through `putchar`

No tab expansion, no CRLF, no column tracking. `putc(c, 1)` and `putchar(c)` produce
different output for `'\t'` and `'\n'`, and only one of them moves the column. They are
not two spellings of one function.

## CHR-7: `puts(s)`

```
if (s == 0) s = "<NULL>"
while ((c = *s++) != 0) putchar(c)
```

- **No trailing newline.** Unlike C's `puts`, and callers that want one send it.
- **A null pointer prints `"<NULL>"`** rather than faulting.
- It goes through `putchar`, so it does get `CHR-3`'s handling.

### CHR-7a: No return value

The reference leaves `$v0` holding whatever the last `putchar` returned, and for an empty
string, whatever the caller passed in. Declared `void` here rather than returning an
arbitrary value: a caller cannot use it either way, and `HEAP-0` covers the difference —
what is in `$v0` on return is not an observable *result*, it is an unset register.

## CHR-8: `gets` is deferred

`B0(3Eh)` is an interactive line editor — it loops on `getchar` and branches on six
control characters, echoing as it goes. Nothing in this group or in `printf` calls it.

Deferred to its own pass, the way `strtok` was, and for the same reason: specifying it
properly means settling six control-character cases and their interaction with `CHR-2`'s
column, and guessing at any of them would be worse than the stub. `STR-9` is now what that
pass looks like when it happens — read the function, then reproduce what it does.

## CHR-9: Portable except the write

Everything here is arithmetic, a table lookup and a call to `write`, all of which
`tests/` already builds. There is no new target-only part: `write` is `psxWrite`, whose
dispatch is already split out by `FILE-13`.

So a host test drives `putchar` by installing a recording device on descriptor 1, which is
what makes `CHR-3`'s expansion observable without a target.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CHR-1 | Five `B0` slots; `B0(3Eh)` stays on the stub. |
| CHR-1a | The A0 aliases come free from `SYS-7`; `A0(3Eh)` is `puts`. |
| CHR-2 | A column counter, cleared with the console. |
| CHR-3 | `putchar` expands tabs, emits CRLF, and tracks the column. |
| CHR-3a | A tab becomes at least one space and is never written. |
| CHR-3b | `'\n'` emits `'\r'` first and resets the column. |
| CHR-3c | The advance mask selects exactly `0x20`-`0x7E`, on all 256 entries. |
| CHR-3d | `putchar` always writes to descriptor 1. |
| CHR-3e | The signed remainder is codegen, not behaviour. |
| CHR-4 | `getc` returns the sign-extended byte, or `-1`. |
| CHR-4a | A byte of `0xFF` is indistinguishable from failure. |
| CHR-5 | `getchar` masks `0x7F` and ignores the read's result. |
| CHR-5a | Its uninitialised read yields `0` here; the missing check is kept. |
| CHR-6 | `putc(c, fd)` writes one byte, character argument first. |
| CHR-6a | `putc` is not `putchar` — none of the terminal behaviour applies. |
| CHR-7 | `puts` has no trailing newline and prints `"<NULL>"` for null. |
| CHR-7a | `puts` returns nothing. |
| CHR-8 | `gets` is deferred to its own pass. |
| CHR-9 | No new target-only part. |
