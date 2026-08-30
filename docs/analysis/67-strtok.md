# Analysis: `strtok`, and the Buffer It Copies Into

`A0(23h)` is the last string function this project had not characterised.
[`06`](06-string-functions.md) got as far as "it `strcpy`s its input into a fixed buffer
in kernel RAM, and its saved position lives in another global", listed three things it
could not answer, and stopped — which is why `STR-9` left the slot on the stub. This
document answers those three and finds a fourth nobody had asked about.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03764 0xbfc03894   # the function
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc03894 0xbfc03930   # strstr, its neighbour
tools/dumpvectors.py assets/SCPH-1000.bin --compare assets/SCPH-7000.bin | grep 'A0(23h)'
```

**The short version:** the reference's `strtok` is not a variant of the standard one, it
is a broken one. With a single-character delimiter it destroys the first character of
every token after the first, so `strtok("a,b,c", ",")` yields `"a"` and then nothing
usable. Nothing in the image calls it.

---

## 1. The two globals, and the buffer's bound

Both are formed as `lui 0xa001` + a negative offset, so from a base of `0xA0010000`:

| Address | What |
| --- | --- |
| `0xA0009030` | the text buffer — `strcpy`'s destination |
| `0xA0009130` | the saved-position pointer |

They are exactly `0x100` apart, and **nothing in the image touches anything between
them**, which is what bounds the buffer at **256 bytes**. Below it, `0xA0009020` and
`0xA0009024` belong to `qsort` (entry `0xBFC03098`), with an eight-byte gap; above the
pointer there is a sixteen-byte gap and then a global at `0xA0009144`.

That was established by tracking `lui`/`ori`/`addiu` per register across both of

```sh
tools/romdis.py assets/SCPH-7000.bin
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500
```

and computing every load/store's effective address, rather than by grepping for a literal —
the image's data areas produce plausible-looking false hits otherwise. Even done properly it
wants checking: `0xBFC038A8` and `0xBFC038B8` come out of such a scan as buffer accesses and
are not, because the register they use is stale — they are inside `strstr`, working on its
own arguments. **The relocated kernel touches none of this window**; every global here
belongs to ROM-resident library code.

**Nothing bounds the copy.** `A0(23h)` calls `strcpy`, which has no length, so the size
above is the distance to the first thing an over-long input destroys, not a limit the
function enforces. §3b measures what that costs.

## 2. What it does

```
strtok(s, delim):
    if s != NULL:
        strcpy(buffer, s)                  # unbounded
        cur = buffer
    else:
        cur = saved
    start = cur

    # loop 1 -- find the end of the token
    while *cur != 0 and *cur not in delim:
        cur += 1

    if *cur == 0 and cur == start:
        saved = cur
        return NULL

    # loop 2 -- skip a run of delimiters, writing NUL over each
    while *cur != 0 and *cur == every character of delim:
        *cur = 0
        cur += 1

    if *cur == 0 and cur == start:
        saved = cur
        return NULL

    *cur = 0                               # unconditional
    cur += 1
    saved = cur
    return start
```

Two things in that shape are the whole story, and both are defects.

**Loop 2's membership test is inverted.** Loop 1 asks "is `*cur` *any* character of
`delim`", which is right. Loop 2 continues only while `*cur` equals **every** character of
`delim` — it leaves the loop at the first character of the set that does not match. For a
one-character set that reads as "is `*cur` the delimiter", so the loop runs; for a set of
two or more distinct characters it can never run at all.

**The store before the return is unconditional.** Whatever `cur` is pointing at when
control reaches the last block gets a `NUL` written over it. When loop 2 has already
consumed the delimiter, `cur` is pointing at the first character of the *next* token, and
that character is destroyed.

The two combine into the behaviour in §3: a single-character delimiter set takes loop 2
and loses a character per call; a multi-character set skips loop 2 and does not.

## 3. Measured, not read

§2 is surprising enough to be worth checking against the part rather than trusting a
reading of it, so it was. A small program was assembled for the R3000A, wrapped as a
PS-EXE, and side-loaded into a **retail** BIOS running under PCSX-Redux, which reports
every write to the boot status register at `0x1F802041`. The program calls `A0(23h)`
through the `0xA0` vector and posts what comes back: a marker byte, then the returned
pointer's offset from the buffer, then the buffer's own first bytes.

```sh
pcsx-redux -cli -logfile <log> -interpreter \
    -bios assets/SCPH-7000.bin -loadexe <probe>.exe -run
```

`-loadexe` is what makes this cheap: Redux reports `Hijacked shell, loading ...` and jumps
straight to the program, so a retail BIOS runs a program without a licensed disc.

**Anyone repeating this must respect the load delay slot.** MIPS-I does not interlock a
load: the instruction after `lb $t5, 0($t4)` still sees the *old* `$t5`, and `.set
noreorder` stops the assembler inserting the `nop` that hides it. Redux's interpreter
models this faithfully, so a naive dump loop reports every byte one position late and
looks like an off-by-one in the BIOS rather than in the probe. Two of the runs behind this
document had to be repeated for that reason.

### 3a. The results

Tokens are given as the offset of the returned pointer from `0xA0009030`; `--` is `NULL`.
Four calls per case, the first with `s`, the rest with `NULL`.

| Input | Delimiters | Returned | The buffer afterwards |
| --- | --- | --- | --- |
| `a,b,c` | `,` | `+0`, `+3`, `--`, `--` | `61 00 00 00 00 00` |
| `a,b,c` | `,;` | `+0`, `+2`, `+4`, `+6` | `61 00 62 00 63 00` |
| `,a` | `,` | `+0`, `--`, `--`, `--` | `00 00 00` |
| `abc` | `,` | `+0`, `+4`, `+6`, `+8` | `61 62 63 00` |

Read them against §2:

- **`("a,b,c", ",")` returns `"a"` and then an empty string.** The `b` is gone — loop 2
  consumed the first comma and the unconditional store landed on the `b`. The second call
  does the same to the `c`. This is the headline defect.
- **`("a,b,c", ",;")` returns `a`, `b`, `c` correctly**, because loop 2 never runs for a
  multi-character set and each delimiter is treated as a single separator. The cost is at
  the other end: runs of delimiters are never collapsed, so consecutive separators yield
  empty tokens where the standard function skips them.
- **`(",a", ",")` returns an empty string, not `"a"`.** There is no skip-leading-delimiters
  step at all; loop 1 stops on the delimiter at position 0 and the token is what precedes
  it.
- **`("abc", ",")` returns `"abc"` and then does not stop.** After the last token `cur` has
  been advanced *past* the terminator, so `saved` points outside the copied string and
  every later call tokenises whatever the buffer happens to hold. The `+4`, `+6`, `+8`
  above are leftovers from the previous case in the same run.

The returned pointer is always inside the buffer — `0xA0009030` exactly, read out of `$v0`
— so it points into the copy and never into the caller's string, and the caller's string is
never modified. That answers two of [`06`](06-string-functions.md)'s three questions; the
third, the buffer's size, is §1's 256 bytes.

### 3b. The overrun, directly

A 300-character token was passed in, and the neighbourhood read back afterwards:

| Address | Before | After |
| --- | --- | --- |
| `0xA0009130` (saved position) | — | `0xA000915E` |
| `0xA0009134` (the gap) | — | `0x78787878` |
| `0xA0009144` (a neighbour's global) | `0x00000000` | `0x78787878` |

So the copy really does run straight out of its 256 bytes and into whatever follows —
`0x78` is the filler character. `0xA000915E` is the correct saved position for that input
(buffer + 302, one past the terminator, per §3a's last point), which is the subtlety worth
recording: **the saved pointer is overwritten by the copy and then rewritten by the
function before it returns**, so it heals itself. The damage that lasts is above it.

## 4. It is the same function in every image

`A0(23h)`'s body is byte-identical in `SCPH-1000`, `SCPH-7000` and `SCPH-7502` apart from
**one word** — the `jal` to `strcpy`, whose target moved with the rest of the image between
v1.0 and v4.x. The two global addresses are in the unchanged bytes, so they are the same
in all three.

```sh
python3 - <<'EOF'
import pathlib
a = pathlib.Path("assets/SCPH-1000.bin").read_bytes()[0x3754:0x3754 + 0x130]
b = pathlib.Path("assets/SCPH-7000.bin").read_bytes()[0x3764:0x3764 + 0x130]
print([hex(i) for i in range(len(a)) if a[i] != b[i]])
EOF
```

Whatever this function is, it was written once and never revisited — which fits a routine
nothing calls.

## 5. Nothing in the image calls it

No `jal` targets `0xBFC03764`, and no instruction anywhere loads `0x23` into `$t1` to reach
it through the `A0` vector. The one `$t1 = 0x23` in the image is at kernel `0x6C38`, inside
`SYS-8`'s block of cross-vector thunks, and it sets up a jump to `0xB0` — it is `B0(23h)`,
a different table.

```sh
tools/romdis.py assets/SCPH-7000.bin | grep -n 'jal.*fc03764'
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 \
    | grep -nE '\$9, \$zero, 0x23$'
```

`addiu` and `ori` are the only two ways a constant this small reaches a register, so those
greps are exhaustive for a direct call; a number computed at run time would not be found by
them, and nothing suggests one.

That matters for what to do about it. A published slot is a slot software may call, and
whatever called it got this behaviour on every retail machine — so the behaviour is the
contract, and correcting it would make this image the odd one out. `STR-8` is the same
argument already applied to `strpbrk` and `strstr`.

## 6. What this leaves for the specification

- The two defects of §2 are reproducible exactly, and `tests/` can pin them: §3a's four
  cases are the table to write down.
- The buffer must be **256 bytes with the saved-position pointer immediately after it**, so
  that an input of 256 characters or more corrupts the saved position first, as it does
  here. What lies beyond the pointer is this project's kernel and not the reference's, so
  that part of the overrun cannot be reproduced and should not be pretended at.
- The pair costs **260 contiguous bytes of kernel `.bss`, in both build configurations**.
  That is more than the gated build currently has spare, so the group needs room found for
  it before it can land.
- A first call with `s == NULL` reads a saved position nothing has written. The reference
  leaves whatever the kernel's own initialisation left there; this is worth deciding
  deliberately rather than inheriting.
