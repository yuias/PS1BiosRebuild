# Analysis: The Program Loader

`docs/analysis/57-loader-and-the-last-slots.md` §6's first group, in full. Four A0 slots,
one helper, and a sixty-byte header structure that `A0(43h)` defines by using it.

```sh
R="--slice 0 0x80000 --vma 0xBFC00000"
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc039b0 0xbfc03a18   # A0(41h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03a18 0xbfc03aa4   # A0(42h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03aa4 0xbfc03c90   # A0(51h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03c90 0xbfc03cf0   # the header read
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03cf0 0xbfc03d80   # A0(43h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc0d880 0xbfc0d8d0   # the B0 thunks
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc06bb4 0xbfc06be8   # the boot's own launch
```

`57` §3 is the survey of the first three; this document adds `A0(51h)`, the fixed
addresses, and the callers.

---

## 1. Four slots and what reaches them

| Slot | Address | What |
| --- | --- | --- |
| `A0(41h)` | `0xBFC039B0` | read a file's header into a caller's structure |
| `A0(42h)` | `0xBFC03A18` | the same, plus the program itself, plus `flushCache` |
| `A0(43h)` | `0xBFC03CF0` | run a loaded program and come back |
| `A0(51h)` | `0xBFC03AA4` | do all of it by name, and **never return** |

Direct callers inside the image:

| Callee | Sites |
| --- | --- |
| `A0(42h)` | two inside `A0(51h)`, one in the boot at `0xBFC06BC8`, one more |
| `A0(43h)` | two inside `A0(51h)`, one in a wrapper at `0xBFC0D5E8` |
| `A0(41h)`, `A0(51h)` | **none** — they exist for software, through the vector |

**The boot's own launch is `A0(42h)`**, at `0xBFC06BC8`, called with the same two fixed
addresses `A0(51h)` uses. So the loader is not shell-only: the image runs its own program
through it.

The file work goes through four sixteen-byte thunks at `0xBFC0D880`, because the loader is
ROM-resident and the file functions are not (`SYS-11`):

| Thunk | Slot |
| --- | --- |
| `0xBFC0D880` | `B0(3Dh)` |
| `0xBFC0D890` | `B0(32h)` `open` |
| `0xBFC0D8A0` | `B0(36h)` `close` |
| `0xBFC0D8B0` | `B0(34h)` `read` |
| `0xBFC0D8C0` | not a thunk — `$a0 = 2; syscall`, which is `ExitCriticalSection` |

`B0(3Dh)`'s thunk sits with the other three and **no loader function calls it**. Recorded,
unread.

## 2. The fixed addresses

Everything here is at an absolute address in the kernel's data area rather than in a
caller's memory:

| Address | What |
| --- | --- |
| `0xA000B070` | the `0x800`-byte header sector buffer (§3) |
| `0xA000B080` | `+0x10` into it — where the sixty-byte structure starts |
| `0xA000B870` | the header structure `A0(51h)` and the boot both load into |
| `0xA000B890` | `stackbase` for the next `Exec` |
| `0xA000B894` | `stackoffset` for the next `Exec` |
| `0xA0009144`, `0xA0009148` | where `A0(51h)` saves the previous two across a program |
| `0xA000B8B0` | the boot file's name, read by `A0(51h)` and by the boot |

**Two loads cannot overlap**, because both the sector buffer and `A0(51h)`'s header are
single fixed objects.

## 3. `A0(41h)` — the header only

```
A0(41h)(filename, exec):
    fd = open(filename, 1)
    if (fd < 0) return 0
    ok = readHeader(fd, exec)
    close(fd)
    return ok != 0 ? 1 : 0

readHeader(fd, exec):                     # 0xBFC03C90
    n = read(fd, 0xA000B070, 0x800)
    if (n < 0x800) return 0
    memcpy(exec, 0xA000B080, 0x3C)        # A0(2Ah)
    return 1
```

- **A whole `0x800` sector is read to get sixty bytes**, and the signature at the start of
  it is **never checked**. Any file at least `0x800` bytes long produces a header, and what
  the header then says is obeyed (§4).
- **`mode` is `1`**, which `project-state`'s open questions record as the bit nothing
  anywhere tests. So the loader is the only caller in the image that supplies it and it
  still means nothing.
- **A short read fails and a long one is not checked.** `read` cannot report more than it
  moved, so `>= 0x800` is the whole test.
- `close`'s result is discarded, and `A0(41h)` returns `1` or `0` — a real result, unlike
  most of the GPU's.

## 4. `A0(42h)` — the header and the program

The same open, the same `readHeader`, then:

```
    read(fd, exec[0x08], exec[0x0C])      # t_addr and t_size, straight out of the file
    close(fd)
    flushCache()                          # A0(44h)
    return 1
```

Three things worth stating plainly:

- **The destination address and the length come out of the file.** Nothing validates
  either — not against RAM's size, not against the kernel, not against the loader's own
  buffers. A header claiming `t_addr = 0` and a large `t_size` overwrites the exception
  vectors and the tables.
- **The program read's result is discarded and the function returns `1` regardless.** Only
  `readHeader`'s failure is reported. A file whose header is fine and whose body is short
  loads partially and reports success.
- **`flushCache` is between the read and the return**, which is what makes the loaded code
  executable — a `read` writes RAM and leaves the instruction cache alone, the same
  hazard `CDF-19a` records one layer down.

## 5. `A0(43h)` — `Exec`, and the header it defines

```
A0(43h)(exec, arg1, arg2):
    exec[0x38] = $s0;  exec[0x34] = $ra
    exec[0x28] = $sp;  exec[0x2C] = $fp;  exec[0x30] = $gp
    if (exec[0x1C] != 0):                          # b_size
        for (n = b_size; n > 0; n -= 4) *p++ = 0   # from exec[0x18]
    if (exec[0x20] != 0):                          # s_addr
        $sp = $fp = exec[0x20] + exec[0x24]
    $gp = exec[0x04]
    exec[0x00]($a0 = arg1, $a1 = arg2)             # jalr, not jr
    restore $ra, $sp, $fp, $gp, $s0 from exec
    return 1
```

| Offset | Field | Used by |
| --- | --- | --- |
| `0x00` | `pc0` | `A0(43h)` |
| `0x04` | `gp0` | `A0(43h)` |
| `0x08`, `0x0C` | `t_addr`, `t_size` | `A0(42h)` |
| `0x10`, `0x14` | `d_addr`, `d_size` | **nothing** |
| `0x18`, `0x1C` | `b_addr`, `b_size` | `A0(43h)` |
| `0x20`, `0x24` | `s_addr`, `s_size` | `A0(43h)` |
| `0x28`-`0x38` | `$sp`, `$fp`, `$gp`, `$ra`, `$s0` | `A0(43h)`, both ways |

- **`Exec` returns.** It is `jalr`, and the five saved registers are restored afterwards, so
  a program that returns from its entry point comes back and `A0(43h)` answers `1`. That is
  what makes `A0(51h)`'s fallback path (§6) reachable at all.
- **The saves live in the caller's header**, not on a stack, so a nested `Exec` on the same
  structure destroys the outer one's return path. `A0(51h)` uses one fixed header for both
  of its `Exec` calls and gets away with it only because the first one has already returned.
- **The BSS loop is by words and does not check alignment.** `n` starts at `b_size` and
  drops by four while the pointer rises by four, so a `b_size` that is not a multiple of
  four zeroes up to three bytes past the end. `b_addr` is not checked for alignment either.
- **`d_addr`/`d_size` are dead.** No function in this group reads them; a PS-EXE's data
  segment has to be part of its text.
- **Only `$s0` is saved of the eight saved registers.** `$s1`-`$s7` are not, so a program
  that returns leaves them wherever it left them and `A0(43h)`'s caller inherits that.

## 6. `A0(51h)` — `LoadExec`, which does not return

`0xBFC03AA4`, and the largest of the four.

```
A0(51h)(filename, stackbase, stackoffset):
    # 6a: normalise the name into a stack buffer
    copy filename up to and including the first ':'
    then toupper() the rest of it                       # A0(25h)
    if the result contains no ';':
        strcat(buffer, ";1")                            # A0(15h)

    # 6b: run it
    saved = ([0xA000B890], [0xA000B894])                # to 0xA0009144/0xA0009148
    ExitCriticalSection()
    if (A0(42h)(buffer, 0xA000B870) == 1):
        [0xA000B890] = stackbase;  [0xA000B894] = stackoffset
        A0(43h)(0xA000B870, 1, 0)                       # and it comes back
    else:
        printf(<"no executable file">)

    # 6c: then the boot file, always
    printf(<"executing the boot file %s">, [0xA000B8B0])
    ExitCriticalSection()
    if (A0(42h)([0xA000B8B0], 0xA000B870) == 1):
        [0xA000B890], [0xA000B894] = saved
        A0(43h)(0xA000B870, 1, 0)
    printf(<"no boot file">)
    forever: ;                                          # 6d
```

### 6a. The name is uppercased after the device prefix, and `";1"` is appended

The prefix is copied verbatim and everything after it is passed through `toupper`. Then,
if there is no `';'` anywhere in the result, `";1"` is appended.

**The prefix loop stores the character it is looking at and stops on the one after it**:

```
c = name[0]
forever:
    *out++ = c
    next = in[1];  in++
    if (next == 0 || next == ':') break
    c = next
```

Two consequences, and the second was found only by implementing it:

- **The `':'` itself is left for the `toupper` loop**, which passes it through unchanged.
  The two loops between them copy the whole name.
- **A name with no `':'` anywhere is swallowed whole by the prefix loop**, so the `toupper`
  loop gets only the terminator — and **such a name is never uppercased**. `"prog.exe"`
  comes out as `"prog.exe;1"`, not `"PROG.EXE;1"`.

The version suffix is appended either way.

That is an ISO 9660 version suffix, and it is why `LoadExec("cdrom:\PSX.EXE")` finds
`PSX.EXE;1` on a disc. It is applied **whatever the device is**, so a memory card path gets
one too — and `DIR-*`'s `"bu"` filenames are patterns (`'?'` matches anything), so a
stray `';'` there is a literal character in a name that cannot contain one.

### 6b. `ExitCriticalSection` with no matching enter

Twice, and neither is paired. `CDF-16` recorded the CD file system doing the same thing;
this is a second instance in unrelated code, so it is a habit rather than a slip. The
effect is to guarantee interrupts are on before a program runs, whatever the caller had
arranged.

### 6c. The fallback is not conditional

**`A0(51h)` runs the boot file whether or not the caller's program loaded**, because §6b's
`Exec` returns. So the sequence a caller gets is:

1. the named program runs and returns,
2. a line is printed naming the boot file,
3. the boot file runs.

There is no way to ask for only the first. The `stackbase`/`stackoffset` arguments apply to
the caller's program and the *saved* pair is restored for the boot file, so the two run with
different stacks by design.

### 6d. It ends in a two-instruction spin

`b .` and a `nop`. The epilogue that follows — the register restores and `jr $ra` — is
**unreachable**, which makes `A0(51h)` the fourth function in this image known not to
return, after `A0(3Ah)`, `ioabort` and `A0(A1h)`.

Unlike those three, this one is a deliberate spin rather than a slot that calls itself: the
machine stays responsive to interrupts and simply never makes progress.

## 7. What this leaves

Settled: all four entry points, the header's whole layout and which fields are dead, the
fixed addresses, the name normalisation, the fallback, and that two of the four never
return anything to anyone.

Not settled:

- ~~**`B0(3Dh)`**, whose thunk sits with the loader's three and which none of them
  calls.~~ Closed by `docs/analysis/61-boot-tail.md` §10: it is ROM `printf`'s
  character sink.
- ~~**Who writes `[0xA000B8B0]`**, the boot file's name.~~ Closed by `61` §3: the
  `SYSTEM.CNF` parser's `BOOT` line, or the two default paths that `strcpy`
  `"cdrom:PSX.EXE;1"` over it.
- ~~**The fourth `A0(42h)` caller and the `Exec` wrapper at `0xBFC0D5E8`**~~ Closed by
  `61` §3 and §9: the caller is the boot tail, and the wrapper is `0xBFC0D570` — the
  `0xBFC0D950`/`0xBFC0D960` work is `SystemError('D', 0x38B)` arms around a CD handshake
  that no unmodified boot takes, then `EnterCriticalSection` before `Exec`.
- Whether `mode = 1` means anything to any device. Still nothing tests bit `0x01`.
