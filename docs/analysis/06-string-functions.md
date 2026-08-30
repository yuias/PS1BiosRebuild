# Analysis: String Functions, `A0(15h)`-`A0(24h)`

Reproduce with, for example:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03288 0xbfc03310   # strcmp
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03628 0xbfc03694   # strpbrk
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03894 0xbfc03914   # strstr
```

Slot targets come from `tools/dumpvectors.py assets/SCPH-7000.bin --table a0`.

## Identification

| Slot | Address (v4.0) | Size | Function |
| --- | --- | --- | --- |
| `A0(15h)` | `0xBFC03190` | `0x70` | `strcat(dst, src)` |
| `A0(16h)` | `0xBFC03200` | `0x88` | `strncat(dst, src, n)` |
| `A0(17h)` | `0xBFC03288` | `0x88` | `strcmp(a, b)` |
| `A0(18h)` | `0xBFC03310` | `0xB8` | `strncmp(a, b, n)` |
| `A0(19h)` | `0xBFC033C8` | `0x50` | `strcpy(dst, src)` |
| `A0(1Ah)` | `0xBFC03418` | `0x7C` | `strncpy(dst, src, n)` |
| `A0(1Bh)` | `0xBFC03494` | `0x3C` | `strlen(s)` |
| `A0(1Ch)` | `0xBFC034D0` | `0x44` | `index(s, c)` |
| `A0(1Dh)` | `0xBFC03514` | `0x68` | `rindex(s, c)` |
| `A0(1Eh)` | `0xBFC0357C` | `0x44` | `strchr(s, c)` |
| `A0(1Fh)` | `0xBFC035C0` | `0x68` | `strrchr(s, c)` |
| `A0(20h)` | `0xBFC03628` | `0x6C` | `strpbrk(s, accept)` |
| `A0(21h)` | `0xBFC03694` | `0x68` | `strspn(s, accept)` |
| `A0(22h)` | `0xBFC036FC` | `0x68` | `strcspn(s, reject)` |
| `A0(23h)` | `0xBFC03764` | `0x130` | `strtok(s, delim)` |
| `A0(24h)` | `0xBFC03894` | `0x80` | `strstr(haystack, needle)` |

`A0(19h)` and `A0(15h)` are corroborated independently: the ROM init sequence
calls `0xBFC033C8(&stack_buf, <rom string>)` and then
`0xBFC03190(&stack_buf, <rom string>)`, i.e. copy-then-append into a stack buffer.

### Duplicate bodies

`A0(1Ch)` and `A0(1Eh)` are **byte-identical** over their whole `0x44` bytes, as
are `A0(1Dh)` and `A0(1Fh)` over `0x68`. These are the BSD (`index`, `rindex`) and
ANSI (`strchr`, `strrchr`) names for the same operation, compiled twice.

Detected mechanically rather than by reading:

```sh
python3 - <<'EOF'
# compare the bodies of two slots for equality
EOF
```

The same technique found `bcmp`/`memcmp` duplicated in the memory group.

## Signed comparison — differs from the memory group

`strcmp` and `strncmp` load with **`lb`** (sign-extending) and subtract:

```
lb    $v0, 0($a1)
lb    $v1, 0($a0)
...
lb    $t6, -1($a1)
subu  $v0, $v1, $t6
```

The memory group's `memcmp`/`bcmp` load with `lbu`. So for the same bytes:

- `strcmp("\x80", "\x01")` is **negative** (`-128 - 1`)
- `memcmp("\x80", "\x01", 1)` is **positive** (`128 - 1`)

Reusing one comparison helper for both would be wrong. The character-search
functions (`index`, `strchr`, `rindex`, `strrchr`) also sign-extend their `c`
argument with `sll`/`sra` by 24 before comparing, which reduces to matching on the
low byte.

## Null handling

Unlike the memory group, it is not uniform even in shape.

| Function | Null behaviour |
| --- | --- |
| `strcat`, `strncat`, `strcpy`, `strncpy` | either pointer null → return `NULL` |
| `strlen` | `s == NULL` → return `0` |
| `index`, `rindex`, `strchr`, `strrchr` | `s == NULL` → return `NULL` |
| `strcmp`, `strncmp` | see below |
| `strspn`, `strcspn`, `strpbrk`, `strstr` | **no check at all** |

`strcmp`/`strncmp` have a dedicated three-way path:

```
beqz  $a0, check_equal        # a == NULL
bnez  $a1, normal_path        # a != NULL && b != NULL
check_equal:
bne   $a0, $a1, decide_sign
jr    $ra
move  $v0, $zero              # both NULL -> 0
decide_sign:
bnez  $a0, ...
jr    $ra
addiu $v0, $zero, -1          # a == NULL, b != NULL -> -1
jr    $ra
addiu $v0, $zero, 1           # a != NULL, b == NULL -> +1
```

So the result is `±1`, not a byte difference. `strncmp` shares this exactly.

`strspn`, `strcspn`, `strpbrk` and `strstr` begin with `lb` on their first argument
and will fault on a null pointer. That absence is as much part of the interface as
the checks are: adding one would change what a caller passing `NULL` observes.

## `strspn` vs `strcspn`

The two bodies are identical except for one branch, which is exactly the
distinction:

| | Address | Instruction | Meaning |
| --- | --- | --- | --- |
| `strspn` | `0xBFC036DC` | `beqz $t6, done` | stop when the char was **not** found in the set |
| `strcspn` | `0xBFC03744` | `bnez $t6, done` | stop when the char **was** found in the set |

Both return `$a0 - $v1`, the number of characters consumed. Getting these the wrong
way round would produce two functions that each do the other's job.

## Two defects in the reference

Both are reproduced deliberately; see `docs/spec/04-string-functions.md`.

### `strpbrk` returns `s` when nothing matches

```
lb    $v1, 0($a0)
move  $t2, $a1
beqz  $v1, end
move  $v0, $a0                # $v0 = s, and is only reassigned on a match
...
end:
bne   $v0, $a0, return_v0     # $a0 has advanced, so this is true after a scan
move  $v0, $zero              # only reached when $a0 never advanced
```

`$v0` holds `s` from the start. On a match the function returns early. On no match
the loop advances `$a0` to the terminator, so `$v0 != $a0` and it returns `$v0`,
which is the *original* `s`.

`NULL` therefore comes back only when `s` is the empty string, the one case where
`$a0` never advances.

### `strstr` does not backtrack

The matcher advances the haystack pointer by one on a mismatch, but from the
position where the mismatch occurred rather than from one past where the candidate
match began:

```
loop:
  lb   $t6, 0($v1)             # $v1 = needle cursor
  bne  $t6, $a3, reset         # mismatch
  lb   $t7, 1($v1)
  addiu $v1, $v1, 1
  beqz $t7, return_start       # needle exhausted -> match
  bnez $v0, advance            # already recorded a start?
  move $t2, $a0                # record match start
  addiu $v0, $zero, 1
advance:
  lb   $a3, 1($a0)
  addiu $a0, $a0, 1
  bnez $a3, loop
  move $v0, $zero              # no match
reset:
  move $v1, $a1                # needle cursor back to start
  move $v0, $zero              # forget the recorded start
  b    advance                 # <- does NOT rewind $a0
```

`strstr("aab", "ab")` therefore fails: the candidate at index 0 matches `'a'`, the
mismatch at index 1 resets the needle, and the scan resumes at index 2 — never
retrying index 1, where the match actually is. It returns `NULL`.

An empty needle also returns `NULL` rather than `haystack`, because the first
comparison is against the needle's terminator and mismatches immediately.

There is a third defect in the same function, easy to miss. `$t2` — the recorded
match start — is written in exactly two places: once at `0xBFC038A4` where it is
initialised to `haystack`, and once at `0xBFC038D8` on the
"needle has more characters" path. The `reset` path does not touch it.

So for a **single-character needle**, `$t2` is never updated: the very first
comparison that matches also exhausts the needle, and the function returns the
initialised value. `strstr("Xa", "a")` returns `"Xa"` rather than a pointer to the
`'a'`.

This is worse than the backtracking defect in practice, because it reports success
with a wrong pointer instead of reporting failure.

## `strtok` — not fully characterised

> **Outcome, 2026-08-30:** all three of the questions below are answered in
> [`67`](67-strtok.md), which reads the function properly and then measures it on a retail
> image rather than trusting the reading. The buffer is 256 bytes with the saved position
> directly above it, the returned pointer aims into the copy, and the function is not a
> variant of C's `strtok` but a broken one — it destroys the first character of every token
> after the first when the delimiter set has one character. `STR-9` implements it, defects
> and all. What follows is what was known before that pass and is left as written.

`A0(23h)` is the largest function in the group and is **not** textbook `strtok`.
At `0xBFC03794` it calls `strcpy` (`0xBFC033C8`) into a fixed buffer in kernel RAM,
and its saved-position pointer lives at another kernel RAM global (accessed as
`-0x6ED0($t)` with `$t = 0xA0010000`, i.e. around `0xA0009130`).

That means it copies the input rather than modifying the caller's string in place,
which standard `strtok` does. Consequences not yet established:

- the internal buffer's size, and what happens when the input exceeds it
- whether the returned pointer points into the caller's string or the copy
- how the saved position interacts with a subsequent `s != NULL` call

Implementing this from the standard's description would produce something with the
wrong observable behaviour, so it is left unimplemented pending its own analysis
pass.

## `strncpy` pads

`A0(1Ah)` runs a second loop after the source terminator (`sb $zero, 0($a0)` at
`0xBFC03468`) that zero-fills up to `n`, matching standard `strncpy`. It returns
`dst` and, like C, does not guarantee termination when the source is at least `n`
characters long.
