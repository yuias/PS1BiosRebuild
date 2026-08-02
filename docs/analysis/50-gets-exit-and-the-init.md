# Analysis: `gets`, `exit`, and What `C0(12h)` Really Does

The rest of stdio, which `project-state` carried as "smaller than anything above it":
`B0(3Eh)` `gets`, deferred by `CHR-8`; `B0(38h)`, the one slot left unimplemented in the
file-function range; and the `A0(00h)`-`A0(09h)` aliases.

Reading `B0(38h)` led into `C0(12h)`, and **`C0(12h)` corrects a claim in
`docs/spec/39-cdrom-file-system.md`** — see §5. It also closes two of `project-state`'s
open questions and settles that a third does not exist.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4164 0x4304   # B0(3Eh) gets
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3000 0x3060   # B0(38h) exit
tools/romdis.py assets/SCPH-7000.bin $K --range 0x27c0 0x2870   # C0(12h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2870 0x2910   # C0(1Bh)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6aa0 0x6b10   # the thunks C0(12h) uses
tools/dumpvectors.py assets/SCPH-7000.bin --table b0
```

---

## 1. `B0(3Eh)` — a line editor with six control characters

`0x4164`, `gets(buf)`. It loops on `B0(3Ch)` `getchar` and echoes through `B0(3Dh)`
`putchar`, so everything `CHR-2`'s terminal does to the echo happens here too.

```
p = buf
forever:
    c = getchar()
    if (c == 0x08 or c == 0x7F):                       # backspace, delete
        if (p > buf):
            p -= 1
            putchar(0x08); putchar(' '); putchar(0x08)
        continue
    if (c == 0x0A or c == 0x0D):                       # newline, carriage return
        putchar(0x0A)
        *p = 0
        return buf
    if (c == 0x16):                                    # Ctrl-V: take the next literally
        c = getchar()
        if (p < buf + 0x7D): *p++ = c; putchar(c)
        else:                putchar(0x07)
        continue
    if (c == 0x09): c = ' '                            # tab becomes a space
    if ((ctype[c] & 0x97) == 0):                       # not printable
        putchar(0x07)
        continue
    if (p < buf + 0x7D): *p++ = c; putchar(c)
    else:                putchar(0x07)
```

- **The buffer is bounded at 125 characters**, at `buf + 0x7D`, and the terminator goes at
  `buf[0x7D]` — so a caller must supply **126 bytes**. `gets` has no size argument, and this
  is the reference deciding one for it. Every refusal is a `0x07`, so **a full line beeps
  rather than overflowing.**
- **It cannot end.** `getchar` masks to seven bits and ignores the read's result
  (`CHR-6`), so there is no end-of-input to see; the only exit is a `0x0A` or a `0x0D`.
  **`gets` never returns null**, which is the one thing a caller of the real `gets` tests.
- **A tab is stored as a space**, converted before the class test rather than after — which
  matters, because a tab's own class is `0x08` and would have been rejected.
- **`Ctrl-V` bypasses the class test entirely**, so it is the only way to put a control
  character into the buffer, and it echoes it raw.
- **Backspace and delete are the same key**, and both erase on screen with the
  backspace-space-backspace sequence.
- The class mask is `0x97` = upper | lower | digit | punct | `0x80`. `0x80` is
  `project-state`'s inert bit — no table entry sets it — so the accepted set is exactly the
  printable non-space characters **plus the space**, whose entry is `0x18`
  (space | punct) and therefore passes on the punct bit. That the space gets in at all is
  an accident of how the table classifies it.

`gets` is the only in-image caller of `getchar`. Nothing calls `gets`.

## 2. `B0(38h)` — `exit`

`0x3000`, `exit(code)`:

```
for (fd = 0; fd < 16; ++fd) close(fd)
C0(1Bh)([0x8908])                                  # reinstall the console
A0(3Ah)(code)                                      # never returns
```

- **It closes all sixteen descriptors by number**, not by walking the table, so it closes
  free blocks too — `close` reports `EBADF` for those and `exit` ignores every result.
- **It reinstalls the console** with the selector `C0(12h)` stored, which is what `0x8908`
  is for (§3). The effect is `C0(1Bh)`'s: remove `"tty"`, reset `putchar`'s column and the
  flow-control switch, install the selected console again.
- **It ends in `A0(3Ah)`**, and `HEAP-9` established that `A0(3Ah)`'s table entry is the
  four-instruction thunk that calls `A0(3Ah)`. So **`exit` loops forever**, which is the
  fourth member of `48` §1's family being reached from real code.

That last point is evidence for `48` §1's reading rather than against it. A slot that
`exit` hands control to is exactly the kind of slot software is expected to replace: as
shipped it hangs, which is a defensible thing for `exit` to do, and a program that wants
`exit` to mean something patches `A0(3Ah)`.

## 3. `0x8908` and `0x8644`

Both are `project-state` open questions, and both are `C0(12h)`'s.

`C0(12h)` at `0x27C0`, `initFileSystem(console)`:

```
[0x8908] = console                                  # for B0(38h), and for nothing else
[0x140] = 0x8648; [0x144] = 0x2C0                   # the file control block table
[0x150] = 0x6EE0; [0x154] = [0x7200] * 0x50         # the device table
bzero(0x8648, 0x2C0)
post 1
C0(1Bh)(console)
post 2
[0x7480] = 0                                        # DAPI-3's control block
[0x8644] = 0                                        # the card's find mode
A0(96h)                                             # add the CD-ROM device
A0(97h)                                             # add the memory card device
```

- **`0x8908` is the console selector**, written here and read by `B0(38h)` alone. The
  project already had this as `CON-6b`, which stored it "for the eventual `B0(38h)`";
  `project-state`'s open-questions list describing it as "the word after the file table"
  was stale. It *is* immediately after the table — `0x8648 + 0x2C0 = 0x8908` — and that is
  a coincidence of layout, not a meaning.
- **`0x8644` is the memory card's find mode**, `DIR-10`'s, which `C0(1Ah)` sets and
  `C0(1Dh)` reads. `C0(12h)` clears it, so a file-system init puts the card's lookup back
  to "find live entries" whatever a previous caller left it as.
- `[0x7480] = 0` releases the control block `firstfile` allocates once and never frees
  (`DAPI-3`), so `C0(12h)` is the only thing that ever gives it back.
- **The device table's size is a variable**, `[0x7200]`, and it holds `10` — the same count
  `DEV-2` chose for ours.

## 4. `C0(12h)` registers two devices, and does it again every time

The two calls at the end are `A0(96h)` and `A0(97h)`, through kernel thunks at `0x6AA0`
and `0x6AB0`. So **the reference's file-system init registers `"cdrom"` and `"bu"`**.

`AddDevice` does not deduplicate (`DEV-4`), and neither call removes first. So:

- **`C0(12h)` is idempotent for descriptors and not for devices.** `C0(1Bh)` removes
  `"tty"` before installing it, so the console does not accumulate; nothing removes
  `"cdrom"` or `"bu"`, so each call adds two more.
- **Four calls fill the table.** Ten slots, three used by the first call, two more by each
  after it. The reference calls `C0(12h)` once and never notices.

## 5. This corrects `CDF-17`

`docs/spec/39-cdrom-file-system.md` `CDF-17` says, of `A0(96h)`:

> **No thunk anywhere in the reference loads function number `0x96`**, so unlike `"tty"` —
> which `C0(1Bh)` installs — the `"cdrom"` device exists only when software asks for it.

That is wrong, and the way it is wrong is `DEV-2a`'s failure for the fourth time. The
grep behind it covered `tools/romdis.py assets/SCPH-7000.bin` — **the ROM**. The thunk that
loads `0x96` is at `0x6AA0`, in the **relocated kernel**, which that disassembly does not
contain: the kernel has to be disassembled from its own slice at its own VMA.

`docs/spec/23-console-and-init.md` `CON-1` had it right all along and said so — it lists
both `AddDevice` calls and omits them as out of scope, because when it was written neither
driver existed. Both exist now, so the omission has expired.

Two things follow:

- `CDF-17`'s claim, and the "nothing in the reference calls this" comment on `A0(96h)` in
  `src/boot/a0_master.S`, are both wrong and both have to go.
- `psxInitFileSystem` should make the two calls, which means the boot registers `"cdrom"`
  and `"bu"` — and the self-test steps that register them for themselves should stop.

**The lesson is the one `project-state` already records twice.** "Nothing reads it" and
"nothing calls it" are claims about code, and a claim about code is only as wide as the
disassembly behind it. This one was one region short.

## 6. `A0(00h)`-`A0(09h)`, and the functions that are not there

- **`A0(00h)`-`A0(09h)` hold the shared do-nothing stub in the master table**, at
  `0xBFC06FDC`. They are not aliases in ROM; `SYS-7`'s `adjustA0Table` overwrites them at
  install time with `B0(32h)`-`B0(3Bh)`. `CHR-1a` already established the mapping, and this
  confirms what the master table holds before it runs: nothing. A caller reaching one of
  these before the adjuster has run gets `0`.
- **There is no `sprintf` and no `sscanf`.** `project-state` listed them as unread; no A0,
  B0 or C0 slot holds one. `B0(3Fh)` `printf` is the only formatter in the image, and
  `A0(3Fh)` is the same function.

## 7. What this leaves

Settled: `gets` and its six control characters, its 125-character bound and its inability
to end; `B0(38h)` `exit`, and that it ends in `A0(3Ah)`'s loop; `0x8908` and `0x8644`;
`C0(12h)`'s two `AddDevice` calls and the fact that they accumulate; and that the
`A0(00h)`-`A0(09h)` aliases have no ROM behaviour of their own.

Not settled:

- Whether the `0x97` mask's `0x80` bit was meant to admit a class the shipped table never
  assigns. It is inert here as it is in `putchar`.
- `B0(38h)`'s remaining siblings. `B0(00h)`, `B0(01h)`, `B0(12h)`-`B0(16h)`,
  `B0(1Ah)`-`B0(1Fh)`, `B0(21h)`-`B0(23h)`, `B0(2Ah)`, `B0(2Bh)`, `B0(51h)`-`B0(53h)` and
  `B0(5Ah)` are all real functions in the reference and none of them is read. They are not
  stdio and are not this group's.
