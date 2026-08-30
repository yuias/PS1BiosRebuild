# Specification: String Functions

Derived from `docs/analysis/06-string-functions.md`. Pure functions, so this group
is host-tested like the memory primitives.

## STR-1: Slots and signatures

| Slot | Name | Signature |
| --- | --- | --- |
| `A0(15h)` | `strcat` | `char* (char* dst, const char* src)` |
| `A0(16h)` | `strncat` | `char* (char* dst, const char* src, int32_t n)` |
| `A0(17h)` | `strcmp` | `int32_t (const char* a, const char* b)` |
| `A0(18h)` | `strncmp` | `int32_t (const char* a, const char* b, int32_t n)` |
| `A0(19h)` | `strcpy` | `char* (char* dst, const char* src)` |
| `A0(1Ah)` | `strncpy` | `char* (char* dst, const char* src, int32_t n)` |
| `A0(1Bh)` | `strlen` | `int32_t (const char* s)` |
| `A0(1Ch)` | `index` | `char* (const char* s, int32_t c)` |
| `A0(1Dh)` | `rindex` | `char* (const char* s, int32_t c)` |
| `A0(1Eh)` | `strchr` | `char* (const char* s, int32_t c)` |
| `A0(1Fh)` | `strrchr` | `char* (const char* s, int32_t c)` |
| `A0(20h)` | `strpbrk` | `char* (const char* s, const char* accept)` |
| `A0(21h)` | `strspn` | `int32_t (const char* s, const char* accept)` |
| `A0(22h)` | `strcspn` | `int32_t (const char* s, const char* reject)` |
| `A0(23h)` | `strtok` | `char* (const char* s, const char* delim)` |
| `A0(24h)` | `strstr` | `char* (const char* haystack, const char* needle)` |

## STR-2: `index`/`strchr` and `rindex`/`strrchr` are the same function

`A0(1Ch)` and `A0(1Eh)` must resolve to one implementation, as must `A0(1Dh)` and
`A0(1Fh)`. The reference has byte-identical bodies at both addresses; one
implementation referenced from two slots is the same observable behaviour and
avoids the two drifting apart.

## STR-3: Comparison is signed

`strcmp` and `strncmp` compare characters as **`signed char`** and return their
difference. `strcmp("\x80", "\x01")` is negative.

This is the opposite of the memory group, where `memcmp`/`bcmp` compare as
unsigned bytes (`MEM-6`). The two groups must not share a comparison helper.

The character-search functions match on the low byte of `c`, so
`strchr(s, 0x141)` finds `'A'`.

## STR-4: Null handling

| Function | Behaviour |
| --- | --- |
| `strcat`, `strncat`, `strcpy`, `strncpy` | either pointer null → `nullptr` |
| `strlen` | `s == nullptr` → `0` |
| `index`, `rindex`, `strchr`, `strrchr` | `s == nullptr` → `nullptr` |
| `strcmp`, `strncmp` | both null → `0`; `a` null → `-1`; `b` null → `+1` |
| `strspn`, `strcspn`, `strpbrk`, `strstr` | **no check** |
| `strtok` | `s == nullptr` is the API's "continue"; `delim` gets **no check** |

`strcmp`/`strncmp` return exactly `±1` for the one-sided null cases, not a
character difference.

The four functions with no check must not gain one. A caller passing `nullptr`
faults on real hardware, and a BIOS that instead returned a value would let code
proceed with a result the console never produced.

## STR-5: `n` is signed

As in the memory group, `n` is `int32_t` and `n <= 0` means "do nothing":
`strncmp` returns `0`, `strncat` appends nothing, `strncpy` copies and pads
nothing. `strncpy` and `strncat` still return `dst`.

## STR-6: `strncpy` pads, `strncat` terminates

`strncpy` zero-fills the destination up to `n` when the source is shorter, and does
**not** append a terminator when the source is `n` or more characters long —
standard C behaviour.

`strncat` copies at most `n` characters and always writes a terminator.

## STR-7: `strspn` / `strcspn`

`strspn` returns the length of the initial run of characters that **are** in
`accept`. `strcspn` returns the length of the initial run of characters that are
**not** in `reject`. Both return a count, never a pointer.

## STR-8: Reproduce two reference defects

The reference implementations of `strpbrk` and `strstr` are wrong with respect to
C. Both are reproduced.

The reasoning: the goal is to run software that ran on the retail console. That
software was built and tested against these behaviours, so matching them cannot
regress anything, while diverging could. There is no plausible way for code to
depend on the *correct* behaviour, since the correct behaviour was never available.

### STR-8a: `strpbrk` returns `s` when nothing matches

- `s` is the empty string → `nullptr`
- some character of `s` is in `accept` → pointer to the first such character
- otherwise → **`s`**, not `nullptr`

### STR-8b: `strstr` is wrong in three ways

1. **No backtracking.** The haystack cursor advances by one on a mismatch,
   resuming from the mismatch position rather than from one past the start of the
   failed candidate. `strstr("aab", "ab")` returns `nullptr` even though the match
   exists at index 1.
2. **Single-character needles report the wrong position.** The recorded match
   start is only assigned on the path taken when the needle has more characters
   left, so a one-character needle never updates it and the function returns the
   start of the haystack. `strstr("Xa", "a")` returns `"Xa"`, not `"a"`.
3. **An empty needle returns `nullptr`**, where C returns `haystack`.

Defect 2 matters more than it looks: `strstr(s, ".")`-style single-character
searches are common, and the function reports "found" with a pointer to the wrong
place rather than failing outright.

Do not "fix" either of these. Both are covered by tests that assert the defective
result, so a well-meaning correction fails the build rather than silently changing
compatibility.

## STR-9: `strtok` tokenises a private copy, and reproduces two defects

`A0(23h)` was left on the stub until `docs/analysis/67` established what it does. It is
**not** standard `strtok` and not a variant of one — it is a broken one, and both defects
are reproduced rather than corrected, for `STR-8`'s reason one function along.

```
strtok(s, delim):
    if s != NULL:
        strcpy(buffer, s)                  # STR-9b: no bound
        cur = buffer
    else:
        cur = saved
    start = cur

    while *cur != 0 and *cur is not in delim:   # find the end of the token
        cur += 1
    if *cur == 0 and cur == start:
        saved = cur; return NULL

    while *cur != 0 and *cur equals EVERY character of delim:   # STR-9a
        *cur = 0
        cur += 1
    if *cur == 0 and cur == start:
        saved = cur; return NULL

    *cur = 0                               # STR-9a: unconditional
    cur += 1
    saved = cur
    return start
```

The returned pointer aims **into the copy**, never into the caller's string, and the
caller's string is never modified — which is the first thing about this function that
software could depend on and the standard one does not offer.

### STR-9a: The two defects, and what they do

- **The run-skipping loop's membership test is inverted.** It continues only while the
  character equals *every* character of `delim`, so it runs for a one-character delimiter
  set and can never run for a set of two or more distinct characters.
- **The `NUL` store before the return is unconditional.** When the loop above has already
  consumed the delimiter, the character it overwrites is the first character of the *next*
  token.

Together they give the behaviour `docs/analysis/67` §3a measured on a retail image, which
is the table `tests/` must pin:

| Input | Delimiters | Successive returns |
| --- | --- | --- |
| `"a,b,c"` | `","` | `"a"`, `""`, `NULL`, `NULL` |
| `"a,b,c"` | `",;"` | `"a"`, `"b"`, `"c"`, then past the end |
| `",a"` | `","` | `""`, `NULL`, `NULL` |
| `"abc"` | `","` | `"abc"`, then past the end |

Three consequences worth naming, because a reader will otherwise assume they are ours:

- A single-character delimiter set **loses one character per token after the first**.
- A multi-character set tokenises each separator correctly but **never collapses a run**,
  so consecutive delimiters yield empty tokens.
- **There is no skip-leading-delimiters step**, so a string beginning with a delimiter
  yields an empty first token.
- After the last token, `saved` points **one past the terminator**, so a further call
  tokenises whatever the buffer holds beyond the copy instead of answering `NULL`.

### STR-9b: The buffer is 256 bytes and the saved position sits directly above it

Two objects in kernel `.bss`: a **256-byte** buffer, and the saved-position pointer at
**buffer + 0x100**, in that order and adjacent. The reference's are at `0xA0009030` and
`0xA0009130`; the addresses are not an interface and are not reproduced, but the *layout*
is, and deliberately.

`strcpy` has no length, so an input of 256 characters or more runs off the end. Placing
the pointer immediately above the buffer means the first thing such an input destroys is
`strtok`'s own saved position, exactly as on the reference — and that much reproduces by
construction rather than by arrangement. **What lies beyond the pointer is this project's
kernel and not the reference's**, so an input longer than 260 characters corrupts something
different here. That consequence is not reproduced and is not reproducible; a caller
relying on it was already relying on a specific retail image's data layout.

One consequence is worth naming because it looks like a second defect and is not: the
saved position is stored **after** the tokenising, on top of bytes the copy has just
written there. So an over-long token's tail is the bytes of a pointer, and how much of it
reads as text depends on the machine. `docs/analysis/67` §3b measured exactly this on the
reference — the pointer it read back was a *correct* saved position, because the function
had rewritten what the copy destroyed.

Nothing bounds the copy in ours either. A bound would be a correction, and `STR-8`'s
argument applies: the defect is the contract.

### STR-9c: A first call with `s == NULL`

The reference reads a saved position nothing has written. Ours starts the pointer at the
buffer, so a first call with `s == NULL` tokenises an empty buffer and answers `NULL`
rather than following an arbitrary word. This is an addition, not a reproduction: the
reference's behaviour there is whatever its kernel initialisation happened to leave, which
is not a contract to be faithful to.

## STR-10: ROM residency and host-testability

As with the memory group: these are A-functions, so ROM-resident and uncached, and
they touch no hardware so `tests/` builds them natively.

## Requirements summary

| ID | Requirement |
| --- | --- |
| STR-1 | Fifteen functions at the listed slots with the listed signatures. |
| STR-2 | `index`/`strchr` and `rindex`/`strrchr` share one implementation each. |
| STR-3 | Comparison is signed-char; the memory group's is unsigned. |
| STR-4 | Per-function null handling exactly as tabulated, including the four with no check. |
| STR-5 | `n` is signed; `n <= 0` is a no-op. |
| STR-6 | `strncpy` pads and may not terminate; `strncat` always terminates. |
| STR-7 | `strspn` counts members of the set, `strcspn` counts non-members. |
| STR-8 | `strpbrk` and `strstr` reproduce the reference defects. |
| STR-9 | `strtok` tokenises a private copy; the returned pointer aims into it. |
| STR-9a | Both reference defects are reproduced: the inverted run test and the unconditional `NUL`. |
| STR-9b | A 256-byte buffer with the saved position directly above it; the copy is unbounded. |
| STR-9c | A first call with `s == NULL` answers `NULL` rather than reading an unwritten pointer. |
| STR-10 | ROM-resident, no hardware dependencies. |
