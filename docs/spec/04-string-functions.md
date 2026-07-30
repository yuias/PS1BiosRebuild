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
| `A0(23h)` | `strtok` | *not implemented; see STR-9* |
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

## STR-9: `strtok` is deliberately unimplemented

`A0(23h)` stays pointed at `syscallUnimplemented`.

The reference is not standard `strtok`: it `strcpy`s the input into a fixed buffer
in kernel RAM and keeps its saved position in another global, so it does not
modify the caller's string the way C's does. Its buffer size, overflow behaviour,
and whether the returned pointer aims into the caller's string or the copy are all
unestablished.

Writing a standard `strtok` here would produce something with observably different
behaviour, which is worse than a slot that returns `-1`. It gets its own analysis
pass.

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
| STR-9 | `strtok` remains unimplemented. |
| STR-10 | ROM-resident, no hardware dependencies. |
