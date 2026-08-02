# Specification: The Program Loader

Derived from [`docs/analysis/57-loader-and-the-last-slots.md`](../analysis/57-loader-and-the-last-slots.md)
§3 and [`58-program-loader.md`](../analysis/58-program-loader.md).

Four A0 slots that turn a filename into a running program. It is the first group built
**entirely on functions this project already has** — `open`, `read`, `close`, `memcpy`,
`toupper`, `strcat`, `flushCache` and `printf` — so it adds no hardware surface at all.

It also **corrects `docs/analysis/55` §2a** (`LOAD-1`), which called two of these the
critical sections.

## LOAD-1: Four slots

| Slot | Name here | What |
| --- | --- | --- |
| `A0(41h)` | `psxLoadHeader` | read a file's sixty-byte header into a caller's structure |
| `A0(42h)` | `psxLoad` | the same, plus the program, plus `flushCache` |
| `A0(43h)` | `psxExec` | run a loaded program, and come back |
| `A0(51h)` | `psxLoadExec` | do all of it by name, and **never return** |

A-functions, so **ROM-resident** — and they have to be, because `psxExec` swaps `$sp` and
`$gp` and a relocation would put its saves somewhere the program can move.

`A0(40h)`, `A0(4Fh)`, `A0(50h)`, `A0(52h)` and `A0(53h)` stay on the unimplemented stub:
they are `docs/analysis/51`'s self-calling slots.

**`A0(41h)` and `A0(51h)` have no caller in the image**; `A0(42h)` and `A0(43h)` do,
including the boot's own launch at `0xBFC06BC8`. So this group is both an API and something
the reference itself runs on.

### LOAD-1a: The file work crosses through the B0 vector

The loader is ROM-resident and `open`/`read`/`close` are B-functions in the relocated
kernel, so `SYS-11` forbids a direct call. The reference uses four sixteen-byte thunks at
`0xBFC0D880`; ours uses `CDI-10`'s arrangement — a wrapper per slot holding the inline
`jalr` — for the same reason `psxVectorAddMemCardDevice` does.

**Going through the vector rather than calling by name is also the behaviour**: a program
that has replaced `B0(34h)` sees its own `read` load the next program.

## LOAD-2: The header, and which of it is dead

`psxExec` defines the structure by using it. Sixty bytes:

| Offset | Field | Read by |
| --- | --- | --- |
| `0x00` | `pc0`, the entry point | `psxExec` |
| `0x04` | `gp0` | `psxExec` |
| `0x08`, `0x0C` | `t_addr`, `t_size` | `psxLoad` |
| `0x10`, `0x14` | `d_addr`, `d_size` | **nothing** |
| `0x18`, `0x1C` | `b_addr`, `b_size` | `psxExec` |
| `0x20`, `0x24` | `s_addr`, `s_size` | `psxExec` |
| `0x28`-`0x38` | `$sp`, `$fp`, `$gp`, `$ra`, `$s0` | `psxExec`, written and read back |

**`d_addr` and `d_size` are dead** and are reproduced as dead: the structure has them
because the file format does, and a PS-EXE's data has to live inside its text as far as this
loader is concerned. Ours declares them and reads them nowhere.

## LOAD-3: `psxLoadHeader` — one sector for sixty bytes

```
psxLoadHeader(filename, exec):
    fd = psxOpen(filename, 1)
    if (fd < 0) return 0
    ok = readHeader(fd, exec)
    psxClose(fd)
    return ok != 0 ? 1 : 0

readHeader(fd, exec):
    if (psxRead(fd, kHeaderSector, 0x800) < 0x800) return 0
    psxMemcpy(exec, kHeaderSector + 0x10, 0x3C)
    return 1
```

- **The signature is never checked.** Any file at least `0x800` bytes long yields a header,
  and `LOAD-4` then obeys whatever it says. Reproduced: refusing a bad signature would
  reject files the reference loads.
- **A short read fails; a long one is not checked**, because `read` cannot report more than
  it moved. `>= 0x800` is the whole test.
- **`mode` is `1`**, the bit `project-state` records as tested by nothing anywhere. This
  group is the only caller in the image that supplies it and it still means nothing.
- `psxClose`'s result is discarded.

### LOAD-3a: The sector buffer is a fixed object, so two loads cannot overlap

The reference reads into a fixed kernel address and copies out of it. Ours is a
ROM-resident file-scope buffer, which is the same single object with the same consequence:
a second load while a first is in progress destroys the first's header.

That is an observable property of the interface, not an implementation detail, so it is
reproduced rather than fixed with a caller-supplied buffer.

## LOAD-4: `psxLoad` — and it validates nothing

`psxLoadHeader`'s body, plus, before the close:

```
    psxRead(fd, exec->t_addr, exec->t_size)      # result discarded
    psxClose(fd)
    psxFlushCache()
    return 1
```

- **The destination and the length come out of the file.** Nothing checks either — not
  against RAM's size, not against the kernel, not against this group's own buffer. A header
  claiming `t_addr = 0` overwrites the exception vectors.
- **The program read's result is discarded and the answer is `1` either way.** A file whose
  header is fine and whose body is short loads partially and reports success. Only
  `readHeader`'s failure is reported at all.
- **`flushCache` is between the read and the return**, and it has to be: `read` writes RAM
  and leaves the instruction cache alone. Same hazard as `CDF-19a`, one layer up.

All three are reproduced. The first two are `HEAP-0`'s observable side — a caller can see
exactly which bytes moved and what was returned — and the third is load-bearing.

## LOAD-5: `psxExec` — a call, not a jump

```
psxExec(exec, arg1, arg2):
    save $s0, $ra, $sp, $fp, $gp into exec[0x38], [0x34], [0x28], [0x2C], [0x30]
    if (exec->b_size != 0):
        for (n = b_size; n > 0; n -= 4) *p++ = 0     # from b_addr
    if (exec->s_addr != 0):
        $sp = $fp = exec->s_addr + exec->s_size
    $gp = exec->gp0
    exec->pc0(arg1, arg2)
    restore $ra, $sp, $fp, $gp, $s0 from exec
    return 1
```

- **It returns.** A program that returns from its entry point comes back here, the five
  registers are restored and the answer is `1`. `LOAD-6c` depends on this.
- **The saves live in the caller's header**, not on a stack, so a nested `psxExec` on the
  same structure destroys the outer one's return path.
- **Only `$s0` of the eight saved registers is preserved.** `$s1`-`$s7` are left wherever
  the program left them and the caller inherits that.
- **The BSS loop is by words and checks no alignment**: a `b_size` that is not a multiple
  of four zeroes up to three bytes past the end, and `b_addr`'s alignment is not checked
  either. `HEAP-0` — the overwrite is an observable result, so ours does the same word
  loop rather than a byte-exact one.

### LOAD-5a: Target-only, and why it is the whole of it

Everything about `psxExec` except the BSS loop is register manipulation that C cannot
express: writing `$sp`, `$fp` and `$gp`, calling through a word out of memory, and getting
the three back afterwards. It is therefore **assembly**, in its own file, and `tests/`
cannot reach it — `CHAIN-7`'s split, taken as far as it goes.

What `tests/` does cover is the BSS zeroing and the header layout, through a helper the
assembly calls.

## LOAD-6: `psxLoadExec` — and it does not return

```
psxLoadExec(filename, stackbase, stackoffset):
    normaliseName(filename)                         # LOAD-6a
    saved = (g_execStackBase, g_execStackOffset)
    psxExitCriticalSection()                        # LOAD-6b
    if (psxLoad(name, &g_execHeader) == 1):
        g_execStackBase = stackbase; g_execStackOffset = stackoffset
        psxExec(&g_execHeader, 1, 0)
    else:
        psxPrintf(<our "no executable" message>)

    psxPrintf(<our "running the boot file" message>, g_bootFileName)
    psxExitCriticalSection()
    if (psxLoad(g_bootFileName, &g_execHeader) == 1):
        g_execStackBase, g_execStackOffset = saved
        psxExec(&g_execHeader, 1, 0)
    psxPrintf(<our "no boot file" message>)
    forever: ;                                      # LOAD-6d
```

### LOAD-6a: The name is uppercased after the device prefix, and `";1"` is appended

Everything up to the first `':'` is copied verbatim; the `':'` and everything after it goes
through `toupper`. Then, if the result contains no `';'`, `";1"` is appended.

**A name with no `':'` anywhere is never uppercased.** The prefix loop stops on the
character *after* the one it stored, so with no `':'` to find it swallows the whole name
and the `toupper` loop gets only the terminator: `"prog.exe"` becomes `"prog.exe;1"` and
not `"PROG.EXE;1"` (`docs/analysis/58` §6a). Reproduced — it decides what filename reaches
`open`.

That is an ISO 9660 version suffix, and it is why a name like `cdrom:\PSX.EXE` finds
`PSX.EXE;1`. **It is applied whatever the device is**, so a memory card path gets one too —
and `DIR-9`'s `"bu"` filenames are patterns, so the appended `';'` is a literal character in
a name that cannot contain one. Reproduced; it is what a caller observes.

### LOAD-6b: Two `ExitCriticalSection`s with no matching enter

Neither is paired. `CDF-16` recorded the CD file system doing the same; this is a second,
unrelated instance, so it is a habit rather than a slip. The effect is to guarantee
interrupts are on before a program runs, whatever the caller had arranged. Reproduced.

### LOAD-6c: The boot file runs whether or not the caller's program loaded

Both paths converge. So what a caller gets is: its program runs and returns, a line naming
the boot file is printed, and the boot file runs. **There is no way to ask for only the
first.**

`stackbase`/`stackoffset` apply to the caller's program, and the *saved* pair is restored
for the boot file, so the two deliberately run with different stacks.

### LOAD-6d: It ends in a spin, and the epilogue is unreachable

The reference's last instruction is `b .`. The register restores and `jr $ra` after it
cannot be reached, which makes this the fourth function in the image that never returns —
after `A0(3Ah)`, `ioabort` and `A0(A1h)`.

Unlike those three it is a deliberate spin rather than a slot that calls itself: interrupts
still run and the machine simply never makes progress. Ours spins the same way, with the
loop marked volatile so it survives being obviously pointless.

**Nothing in this project may call `psxLoadExec`**, for the same reason `CARD-7c` existed:
a self-test step that reaches it never comes back.

### LOAD-6e: The boot file's name is a variable this group only reads

`psxLoadExec` and the boot both read it and nothing analysed writes it
(`docs/analysis/58` §7). Ours is a ROM-resident pointer with a default of an empty string,
so the fallback path reports "no boot file" rather than loading something arbitrary — and
the spec records that the reference's writer has not been found.

## LOAD-7: The message texts are ours

Three diagnostics, one of which carries the boot file's name. **The calls are reproduced
with their argument lists** and the words are ours (`docs/clean-room-policy.md` rule 3,
`PAD-4a` and `GPU-4a`'s precedent).

## LOAD-8: What verifies it

- **`tests/`** covers `psxLoadHeader` and `psxLoad` against a scripted file — the short
  read, the unchecked signature, the discarded body result, `flushCache`'s position —
  plus `LOAD-6a`'s name normalisation in every case (`:` present and absent, `;` present
  and absent, an empty name) and `LOAD-5`'s BSS zeroing including the unaligned tail.

  **It does not cover `psxLoadExec` itself.** `LOAD-6d` says it never returns, so a test
  that called it would not come back — `LOAD-6b`'s two unpaired exits and `LOAD-6c`'s
  unconditional fallback are verified by reading and by nothing else. `psxExec` is
  `LOAD-5a`'s assembly and is stubbed so the translation unit links.
- **`checkimage.py`** pins the four slots (`LOAD-1`) and enforces ROM residency.
- **The self-test** does **not** run any of them. `psxLoad` needs a file whose first sector
  is a header, which the self-test's disc does not have, and `psxExec` jumps to it;
  `psxLoadExec` never returns (`LOAD-6d`). The group is verified by `tests/` and
  `checkimage` alone, and this requirement says so rather than leaving the gap unexplained.

## Requirements summary

| ID | Requirement |
| --- | --- |
| LOAD-1 | Four A0 slots, ROM-resident. Corrects `docs/analysis/55` §2a. |
| LOAD-1a | The file work crosses through the B0 vector, which is also the behaviour. |
| LOAD-2 | The sixty-byte header, and that `d_addr`/`d_size` are dead. |
| LOAD-3 | `psxLoadHeader`: one sector for sixty bytes, no signature check. |
| LOAD-3a | The sector buffer is one fixed object; two loads cannot overlap. |
| LOAD-4 | `psxLoad` validates nothing and reports only the header's failure. |
| LOAD-5 | `psxExec` is a call, not a jump, and saves five registers in the header. |
| LOAD-5a | It is assembly, and `tests/` cannot reach it. |
| LOAD-6 | `psxLoadExec`. |
| LOAD-6a | The name is uppercased after the prefix and gets `";1"`. |
| LOAD-6b | Two unpaired `ExitCriticalSection`s. |
| LOAD-6c | The boot file runs unconditionally. |
| LOAD-6d | It ends in a spin; nothing here may call it. |
| LOAD-6e | The boot file's name has no writer that has been found. |
| LOAD-7 | The three message texts are ours. |
| LOAD-8 | `tests/` and `checkimage` only; the self-test cannot reach this group. |
