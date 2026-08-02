# Analysis: The Boot Tail — SYSTEM.CNF, the Shell, and Exec

What the reference does between the end of `docs/analysis/04`'s ordered init and the boot
file's first instruction. This closes `04`'s "not yet characterised" list, `58` §7's "who
writes `[0xA000B8B0]`", `57` §7's `B0(3Dh)`, and `57` §4's question about who sizes the
kernel heap — and it finds **four real A0 functions the table survey missed** (§8).

Reproduce with:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06954 0xbfc06ca4  # the tail itself
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06ca4 0xbfc06e40  # A0(A0h) warm boot
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06680 0xbfc06784  # A0(9Fh)/(9Dh)/(9Ch), A0(B2h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc008a0 0xbfc00da0  # the SYSTEM.CNF interpreter
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06f28 0xbfc07200  # re-setup, error stop, shell, PIO
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04610 0xbfc04850  # the three table allocators
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d550 0xbfc0da00  # thunks, pre-Exec handshake
tools/dumpvectors.py assets/SCPH-7000.bin                           # every slot identity cited
xxd -s $((0xdd00)) -l $((0x70))  assets/SCPH-7000.bin               # parser keys and formats
xxd -s $((0xdf80)) -l $((0x380)) assets/SCPH-7000.bin               # banners, names, defaults
```

Thunk identities used throughout, each four instructions at the named address
(`--range 0xbfc0d550 0xbfc0da00` and `0xbfc0dae0 0xbfc0dc10` show all of them):

| Thunk | Slot | Our name |
| --- | --- | --- |
| `0xBFC0D880` | `B0(3Dh)` | `psxPutchar` |
| `0xBFC0D890` | `B0(32h)` | `psxOpen` |
| `0xBFC0D8A0` | `B0(36h)` | `psxClose` |
| `0xBFC0D8B0` | `B0(34h)` | `psxRead` |
| `0xBFC0D8C0` | `syscall(2)` | ExitCriticalSection |
| `0xBFC0D950` | `A0(A1h)` | SystemError — self-calling, hangs (`51` §2a) |
| `0xBFC0D960` | `syscall(1)` | EnterCriticalSection |
| `0xBFC0D9A0` | `B0(18h)` | `kernelSetDefaultExitFromException` |
| `0xBFC0D9B0` | `B0(08h)` | `psxOpenEvent` |
| `0xBFC0D9C0` | `B0(0Ch)` | `psxEnableEvent` |
| `0xBFC0DAE0` | `B0(00h)` | `psxKernelMalloc` |
| `0xBFC0DB40` | `C0(08h)` | kernel heap init (`04` had this one) |
| `0xBFC0DBF0` | `A0(A2h)` | `psxEnqueueCdIntr` |

Named library helpers, all confirmed against the dumped A0 table rather than guessed:
`0xBFC02240` = `A0(13h)` `setjmp`, `0xBFC0227C` = `A0(14h)` `longjmp`, `0xBFC03310` =
`A0(18h)` `strncmp`, `0xBFC03418` = `A0(1Ah)` `strncpy`, `0xBFC03494` = `A0(1Bh)`
`strlen` — which closes the "taken to be `strlen`, not disassembled" entry — `0xBFC02EA0`
= `A0(25h)` `toupper`, `0xBFC02B50` = `A0(2Ah)` `memcpy`, `0xBFC033C8` = `A0(19h)`
`strcpy`, `0xBFC03190` = `A0(15h)` `strcat`, `0xBFC01920` = `A0(44h)` `FlushCache`,
`0xBFC03A18` = `A0(42h)` `Load`, `0xBFC03CF0` = `A0(43h)` `Exec`.

---

## 1. The staged abort protocol

The whole tail is written against one jump buffer, and it is the **I/O abort buffer**:

- `A0(B2h)` `ioabort` is `0xBFC06700`, and it is two instructions of setup around
  `A0(14h)` `longjmp(0xA000B980, code)` (`--range 0xbfc06700 0xbfc06728`). `28`'s reading
  of `ioabort` as a `longjmp` is confirmed, and the buffer's address is established:
  **`0xA000B980`**.
- Before every stage, the boot calls `A0(13h)` `setjmp(0xA000B980)` again. A non-zero
  return — anything in that stage aborted — goes to `0xBFC06FA4` with a **literal stage
  number**, not the `longjmp` value.
- `0xBFC06FA4(code)` writes POST `0x0F` and calls `A0(A1h)('B', code)` — `0x42` is `'B'`
  — which is one of the self-calling slots, so **every boot-stage failure is POST `0x0F`
  followed by an infinite loop** (`51` §2a).

The stage numbers, in the order the `setjmp`s execute:

| Code | Stage guarded |
| --- | --- |
| `0x385` | the shell call (§4) |
| `0x399` | the PIO shell check after `CdInit` (§5) |
| `0x386` | the "BOOTSTRAP LOADER" banner |
| `0x387` | `open("cdrom:SYSTEM.CNF;1", 1)` |
| `0x38F` | `read` of the file into `0xA000B070` |
| `0x390` | parsing it (§6) |
| `0x391` | the no-file default path |
| `0x388` | the kernel table re-setup (§7) |
| `0x389` | zeroing user RAM and loading the boot file |
| `0x38A` | `Load` returned 0 — reported directly, not via `setjmp` |
| `0x38B` | `Exec`, and also the pre-`Exec` handshake — that one as `'D'`, not `'B'` (§9) |
| `0x38C` | `Exec` **returned** — reported directly, after printing `"End of Main"` |

## 2. Where `04` stopped

`04`'s ordered sequence ends at `C0(00h)(1)`. Its five uncharacterised calls resolve as:

| Address | Is | Established by |
| --- | --- | --- |
| `0xBFC0D9A0` | `B0(18h)` thunk | the four-instruction shape, slot number `0x18` |
| `0xBFC02B50` | `A0(2Ah)` `memcpy` | dumped A0 table |
| `0xBFC04610` | allocate + publish the **exception chain table** | §7 |
| `0xBFC04678` | allocate + publish the **event descriptor table** | §7 |
| `0xBFC0472C` | allocate + publish the **PCB and TCB table** | §7 |

and the "copy of a 12-byte configuration block" is the **default boot configuration**
(§6). The "warm-reset path at `0xBFC06CD4`" is inside `A0(A0h)` (§8).

## 3. The sequence, from POST 7

Continuing `04`'s listing from `0xBFC06954` ($cnf = "cdrom:SYSTEM.CNF;1" and
$exe = "cdrom:PSX.EXE;1", both built on `0xBFC06784`'s stack by `strcpy`+`strcat` from
ROM constants at `0xBFC0E1A8`/`0xBFC0E130`/`0xBFC0E1B0`/`0xBFC0E140`):

```
SPU main/reverb volumes = 0
setjmp -> 0x385
post(7)
shell()                              # 0xBFC06FF0, §4
post(8)
I_MASK = 0; I_STAT = 0
A0(54h)                              # CdInit, 0xBFC073A0
setjmp -> 0x399
if pioMatch(0x1F000004):             # 0xBFC070AC, §5
    pioShell()                       # 0xBFC07148: two printfs, call [0x1F000000]
printf(<"\nBOOTSTRAP LOADER Type C Ver 2.1   03-JUL-1994...">)
setjmp -> 0x386
post(9)
setjmp -> 0x387
fd = B0(32h)($cnf, 1)                # open
if fd >= 0:
    printf(<"setup file    : %s">, $cnf)
    setjmp -> 0x38F
    n = B0(34h)(fd, 0xA000B070, 0x800)   # read
    if n != 0:
        [0xA000B070 + n] = 0             # NUL-terminate
        B0(36h)(fd)                      # close
        setjmp -> 0x390
        parse(0xA000B070, 0xA000B940, 0xA000B8B0)   # 0xBFC008A0, §6
    else:
        memcpy(0xA000B940, 0xBFC0E14C, 0xC)         # defaults
        strcpy(0xA000B8B0, $exe)
else:
    setjmp -> 0x391
    [0x00000180] = 0                     # clear the argument string
    memcpy(0xA000B940, 0xBFC0E14C, 0xC)
    strcpy(0xA000B8B0, $exe)
setjmp -> 0x388
kernelSetup()                        # 0xBFC06F28, §7
printf(<"boot file     : %s">, [0xA000B8B0])
setjmp -> 0x389
clearUserRam()                       # 0xBFC0D850: zero 0xA0010000 .. $sp
if A0(42h)(0xA000B8B0, 0xA000B870) == 0:    # Load, header to 0xA000B870
    error(0x38A)
printf(<"EXEC:PC0(%08x)  T_ADDR(%08x)  T_SIZE(%08x)">, pc0, t_addr, t_size)
[0xA000B890] = [0xA000B948]          # header +0x20 s_addr = configured stack top
[0xA000B894] = 0                     # header +0x24 s_size = 0
printf(<"              S_ADDR(%08x)  S_SIZE(%08)">, [0xA000B948], 0)
EnterCriticalSection()
setjmp -> 0x38B
preExec(0xA000B870, 1, 0)            # 0xBFC0D570, §9 -- ends in A0(43h) Exec
printf(<"End of Main\n">)
error(0x38C)                         # POST 0x0F, SystemError('B', 0x38C), hangs
```

Worth noting:

- **The boot file's name is written at exactly three sites** — the parser's `BOOT` line
  handler, and the two `strcpy(0xA000B8B0, "cdrom:PSX.EXE;1")` default paths. That closes
  `58` §7. `A0(51h)` reads the same word, so a program that calls `LoadExec` re-runs
  whatever the boot decided (or whatever software wrote there since).
- **User RAM is zeroed before the load** — `0xBFC0D850` stores zero words from
  `0xA0010000` up to the current `$sp`, through the uncached alias. A program cannot see
  leftovers of the previous one below the boot's stack.
- The `S_ADDR` line's second conversion is **`%08)`** — no conversion letter. With
  `printf`'s "an unrecognised spec prints its own letter" behaviour (`25`), it prints the
  `)` after width-padding; the `S_SIZE` value that was passed is never printed.
- `Exec` is entered **inside a critical section**, but not the one the boot opens: the
  `EnterCriticalSection` at `0xBFC06C48` is immediately undone by the wrapper's own
  unconditional `ExitCriticalSection`, which re-enters before `A0(43h)` (§9). The
  handshake — when it runs at all — runs with interrupts enabled.
- "End of Main" is not an exit path: the epilogue after `error(0x38C)` is unreachable,
  making this the same never-returns shape `04` recorded for `0xBFC06784`.

## 4. The shell — copied out of ROM, called, and it returns

`0xBFC06FF0`:

```
memcpy(0x80030000, 0xBFC18000, 0x67FF0)
A0(44h)()                            # FlushCache
(0x80030000)($a0)                    # jalr
```

The GUI shell is a **416 KiB program stored at ROM `0xBFC18000`**, copied to
`0x80030000` and called like a function between POST 7 and POST 8, on every boot. It
returns — the disc boot happens in ROM code afterwards, not in the shell.

Two consequences for this project:

- The blob is artwork and program together, and `docs/clean-room-policy.md` rule 3
  forbids reproducing it. A boot that skips straight from POST 7 to POST 8 is the
  deviation to specify.
- The argument the shell receives is whatever `$a0` happens to hold at the call site —
  the literal `7` left over from `post(7)`. `0xBFC06FF0` itself passes its `$a0` through
  faithfully, so the sloppiness is the caller's.

## 5. The two PIO hooks

Two routines compare a ROM string against Expansion 1 and call through a pointer on a
match. The string is `"Licensed by Sony Computer Entertainment Inc."` at `0xBFC0E288`;
the compare succeeds only if every byte matches and the probe's own copy ends first.

| | Compared at | Called on match | When |
| --- | --- | --- | --- |
| pre-boot | `0x1F000084` | `[0x1F000080]` | first-stage init `0xBFC06EC4`, between POST `0x0F` and `0x0E` — before the kernel exists |
| shell | `0x1F000004` | `[0x1F000000]` | after `CdInit`, before the BOOTSTRAP banner |

The shell-hook path (`0xBFC07148`) prints `"PIO SHELL for PlayStation(tm)"` and then the
cartridge's own string at `0x1F000004` before jumping in. Neither hook's return value is
examined.

The first-stage init also resolves `04`'s last loose end there: after the pre-boot hook,
`[0xA000B9B0] = 0` (in the `jal 0xBFC06784` delay slot) — so the **console selector that
`C0(12h)` receives is zeroed after the hook ran**, and the setter ROM exports for it
(§10's `0xBFC06FE4`) only has effect on the warm-boot path, which does not clear it.

## 6. SYSTEM.CNF

The file is read into the shared file buffer at `0xA000B070` (`57` §3a's buffer), at most
`0x800` bytes, NUL-terminated at the byte count `read` returned. The parser
(`0xBFC008A0(buf, cfg, name)`) then makes **four independent line-oriented passes**, one
per key:

```
cfg[0..2] = 0;  name[0] = 0;  [0x00000180] = 0
findValue(buf, &cfg[0], "TCB")       # 0xBFC00944
findValue(buf, &cfg[1], "EVENT")
findValue(buf, &cfg[2], "STACK")
findBoot (buf, name, 0x180, "BOOT")  # 0xBFC00B7C
```

`findValue`, established line by line from `--range 0xbfc00944 0xbfc00b7c`:

- A key matches when `strncmp(line, key, strlen(key)) == 0` at the start of the buffer or
  immediately after a `'\n'`. **Prefix match** — a line starting `"TCBX"` matches `"TCB"`.
- After the key: skip characters whose classification flag (`0xBFC0DDB0`, the shared
  `ctype` table) has `0x08` (space), require **`'='`**, skip `0x08` again.
- The value is parsed as **hexadecimal, unconditionally** — flag `0x04` digits and flag
  `0x40` letters, the letters through `toupper` then `- 0x37`. There is no `0x` prefix
  handling and no decimal mode: `TCB = 10` means sixteen TCBs.
- The first match wins: the value is stored, `"%s\t%08x\n"` is printed, and the function
  returns. **A malformed match also returns** — a matched key whose `'='` is missing
  abandons the whole pass, so a later well-formed line for the same key is never seen.
- A line that does not match is skipped to its `'\n'`; the scan ends at the buffer's NUL.

`findBoot` scans the same way, requires the same `'='`, and then splits the rest of the
line: the token up to the first `0x08`-flagged character is NUL-terminated and copied to
`0xA000B8B0` with `strcpy`; everything after that separator is copied to **`0x00000180`**
with `strncpy(0x180, rest, 0x80)`. It prints `"BOOT =\t%s\n"` and `"argument =\t%s\n"`.
So a `BOOT` line's argument survives to the program **as a string in low memory at
`0x180`, at most `0x80` bytes** — `Exec` is still called with `(header, 1, 0)`, and the
argument is not passed through `argc`/`argv`.

When the file cannot be opened, or reads as zero bytes, the defaults come from ROM
`0xBFC0E14C`, twelve bytes copied over `0xA000B940`:

| Word | Default | Meaning (established in §7) |
| --- | --- | --- |
| `[0xA000B940]` | `0x00000004` | TCB count |
| `[0xA000B944]` | `0x00000010` | event descriptor count |
| `[0xA000B948]` | `0x801FFF00` | the loaded program's stack top |

Note the order mismatch the parser hides: the *file's* `TCB` value lands in `cfg[0]` =
`[0xA000B940]` and `EVENT` in `[0xA000B944]` — the same slots the defaults use, so the
two sources agree slot for slot.

## 7. The kernel's tables are carved from the kernel heap

`0xBFC06F28` — the routine `A0(9Ch)` also calls, printing **`"KERNEL SETUP!"`** first —
re-runs the table setup with whatever `[0xA000B940]`-`[0xA000B948]` now hold:

```
printf(<"KERNEL SETUP!\n">)
C0(08h)(0xA000E000, 0x2000)          # kernel heap: 8 KiB, uncached, at 0xE000
chainTable(4)                        # 0xBFC04610
C0(01h)(0)                           # per 04's listing
C0(0Ch)(3)
eventTable([0xA000B944])             # 0xBFC04678
tcbTable(1, [0xA000B940])            # 0xBFC0472C
C0(00h)(1)
cdEvents()                           # 0xBFC071A0
```

The same sequence already ran once inside the ordered init with the defaults freshly
copied — so on a boot with a `SYSTEM.CNF`, **every kernel table is allocated twice**, and
the first allocation is garbage the heap init throws away when `C0(08h)` re-runs.

The three allocators, each calling `B0(00h)` through the `0xBFC0DAE0` thunk:

- **`0xBFC04610(n)`** — `B0(00h)(n * 8)`, `A0(28h)` `bzero` over it, publish base at
  `[0x100]` and size-in-bytes at `[0x104]`. With `n = 4`: the exception chain table.
- **`0xBFC04678(n)`** — prints `"Configuration : EvCB\t0x%02x\t\t"`, `B0(00h)(n * 0x1C)`,
  publish `[0x120]`/`[0x124]`, and set every descriptor's status word (`+0x04`) to `0` —
  free, matching `EVT`'s init value.
- **`0xBFC0472C(1, n)`** — prints `"TCB\t0x%02x\n"`, publishes `[0x10C] = 4` and
  `[0x114] = n * 0xC0` **before** allocating, then `B0(00h)(4)` for the PCB and
  `B0(00h)(n * 0xC0)` for the TCB table, zeroes both, sets **every TCB status to
  `0x1000`** (free — `THR-6`'s value, confirmed at its source), TCB 0's to `0x4000`
  (running), `PCB[0] =` TCB 0, and publishes `[0x108]`/`[0x110]`.

This settles `57` §4 (restated in `59`): **the ROM boot sizes the kernel heap**, at
`0xA000E000` + `0x2000`, and the kernel's own tables are its only boot-time tenants.
`59`'s "nothing in the image calls any of the three" is **wrong** — see §10.

`cdEvents()` (`0xBFC071A0`) is the CD plumbing's arm-up: `A0(A2h)`, then five
`B0(08h)` `OpenEvent(0xF0000003, spec, 0x2000, 0)` for specs `0x10`, `0x20`, `0x40`,
`0x80`, `0x8000`, handles stored at `0xA000B9B8`-`0xA000B9C8`, then `B0(0Ch)`
`EnableEvent` on each — the same five-event shape the CD file system opens for itself
(`49` §9).

## 8. Four real functions the survey missed

`57` counted "seven remaining real functions". The dumped A0 table says four more slots
hold real, distinct code — all four are this group's furniture, and all four sit on our
unimplemented stub today:

| Slot | Address | Is |
| --- | --- | --- |
| `A0(9Ch)` | `0xBFC06750` | **SetConf**: store `(evcb, tcb, stack)` args into `[0xA000B944]`/`[0xA000B940]`/`[0xA000B948]`, run §7's `kernelSetup()`, return |
| `A0(9Dh)` | `0xBFC06728` | **GetConf**: read the same three words back through caller pointers |
| `A0(9Fh)` | `0xBFC06680` | **SetMem**: RAM_SIZE register bits, see below |
| `A0(A0h)` | `0xBFC06CA4` | **warm boot**: the whole tail again, minus the disc |

`A0(9Fh)(mb)` reads `0x1F801060`, clears bits `0x700` (`and` with `0xFFFFF8FF`), writes
it back as-is for `mb == 2` or with `0x300` set for `mb == 8`, stores `mb` into the
low-memory word **`[0x00000060]`** — an ABI word this project has not recorded before — and prints
`"Change effective memory : %d MBytes"`. Any other argument prints
`"Effective memory must be 2/8 MBytes"` and **changes nothing** — there is no error
return; none of the four writes `$v0` deliberately.

`A0(A0h)` is `04`'s "warm-reset path": SPU quiet, `SR &= ~0x402`, relocate the kernel,
reinstall both tables and the vectors, `C0(1Ch)`, `C0(07h)`, `I_MASK = 0`, `I_STAT = 0`,
`C0(12h)([0xA000B9B0])`, banner, POST 6, then §7's allocations **inlined** — without the
`"KERNEL SETUP!"` banner and without `cdEvents()` — then `"boot file     : %s"`,
`CdInit`, zero user RAM, `Load([0xA000B8B0])`, `Exec` — **reusing the configuration and
boot-file name still in RAM, without re-reading `SYSTEM.CNF`**. Stage numbers `0x386`,
`0x389`, `0x38A`, `0x38B`, `0x38C` recur; the CNF stages do not. Nothing in either
region calls it: it exists for software, through the vector.

## 9. The pre-`Exec` handshake, and the flag nobody sets

`0xBFC0D570(header, 1, 0)` wraps `Exec`:

```
ExitCriticalSection()
if [0xA000DFFC] != 0:
    if step(0x1E) < 0: A0(A1h)('D', 0x38B)     # 0xBFC0D72C
    if step(0x1A) < 0: A0(A1h)('D', 0x38B)     # 0xBFC0D7BC
EnterCriticalSection()
A0(43h)(header, 1, 0)                           # Exec
```

The two steps drive the **CD-ROM register file directly** — through four pointers at ROM
`0xBFC0E620`, which hold `0x1F801800`-`0x1F801803` — writing index bytes, an interrupt
acknowledge `0x1F`, and command bytes `0x1E` and `0x1A` (`45`'s command numbering applies
to those). But `[0xA000DFFC]` is **read at this one site and written by nothing in the
ROM or the kernel** (grep both disassemblies for `-0x2004(` and `0xDFFC`), so on any boot
this ROM performs by itself the handshake is skipped, `Exec` follows the
`EnterCriticalSection` directly, and the error arm is dead. Presumably the shell or a
debug unit sets the flag; establishing that needs the shell, which rule 3 keeps closed.

One oddity recorded as seen: the handshake's helper at `0xBFC0D600` ends by storing `3`
to **address `0x00000000`** (`sw $8, 0x0($zero)` in a loop delay slot). No reading is
offered.

## 10. Corrections to earlier documents

- **`59` "Not settled" first bullet is wrong twice.** "No `jal` in the ROM or the
  relocated kernel targets `0x113C`, `0x1174` or `0x1408`" is true and beside the point:
  the ROM boot calls `C0(08h)` through the `0xBFC0DB40` thunk at three sites
  (`0xBFC0690C`, `0xBFC06F44`, `0xBFC06D38`) and `B0(00h)` through `0xBFC0DAE0` from all
  three table allocators. The kernel heap is initialised and used **on every boot**, and
  everything `59` derived from "inert unless software initialises it" falls with it. The
  lesson is `CDF-17`'s with a new face: **a grep for direct calls misses calls made
  through the published vectors** — the thunks load a slot number, not an address.
- **`57`'s "seven remaining real functions" were eleven.** §8's four slots hold real code
  the survey never visited; they are absent from `51`'s self-calling list (correctly) and
  from every implemented group. The headline "every real function in every table is
  implemented" was wrong from the day it was written.
- `04`'s open list: all five calls characterised (§2), the warm-reset caller identified
  as the published `A0(A0h)` (§8). `58` §7's `[0xA000B8B0]` writer found (§3). `57` §7's
  `B0(3Dh)`: it is ROM `printf`'s character sink — `0xBFC00DA0`, the engine `A0(3Fh)`
  wraps, emits every character through the `0xBFC0D880` thunk, from eleven call sites
  all inside the engine (grep the ROM disassembly for `jal` to `0xBFC0D880`).

## 11. Identified addresses

| Address | Contents |
| --- | --- |
| `0x00000060` | RAM size in megabytes, written by `A0(9Fh)` |
| `0x00000180` | the `BOOT` line's argument string, `0x80` bytes max |
| `0xA000B070` | shared file buffer (`57` §3a), `SYSTEM.CNF` lands here |
| `0xA000B870` | the boot file's header, `s_addr`/`s_size` patched at `+0x20`/`+0x24` |
| `0xA000B8B0` | the boot file's name (`58` §7, closed) |
| `0xA000B940`/`44`/`48` | TCB count, event count, stack top — `SYSTEM.CNF` or defaults |
| `0xA000B980` | the I/O abort `jmp_buf`; re-armed per boot stage |
| `0xA000B9B0` | console selector, `C0(12h)`'s argument; zeroed after the pre-boot hook |
| `0xA000B9B8`-`C8` | the five CD event handles `0xBFC071A0` opens |
| `0xA000DFFC` | pre-`Exec` handshake flag; no writer in ROM or kernel |
| `0xBFC0E14C` | the 12-byte default configuration |
| `0xBFC0E620` | four pointers: `0x1F801800`-`0x1F801803` |
| `0xBFC18000` | the shell: `0x67FF0` bytes, run at `0x80030000` |
| `0xBFC06FA4` | boot-stage error stop: POST `0x0F`, `A0(A1h)('B', code)`, hang |
| `0xBFC06FD4`/`FDC`/`FE4` | return `-1` / return `0` / set `[0xA000B9B0]` — exported trio, no `jal` caller; `0xBFC06FDC` appears in a pointer table at `0xBFC0E300` |

## 12. What this leaves

- **The `0xBFC0D600`-`0xBFC0D7BC` handshake internals** — the byte protocol behind steps
  `0x1E` and `0x1A`, and the stray store to address 0. Unreachable until something writes
  `[0xA000DFFC]`; read it if that writer ever matters.
- **Who sets `[0xA000DFFC]`** — presumed the shell, which rule 3 keeps unread.
- **The pointer table at `0xBFC0E300`** containing `0xBFC06FDC` and two unread routines
  (`0xBFC078A4`, `0xBFC079F8`) — likely a device's entry points; whichever document owns
  those addresses should claim it.
- **What consumes `[0x00000180]`** — the argument is published for the program;
  whether anything in the image reads it back is not established here.
- **`0xBFC02CC0`**, still taken to be `memchr` from `printf`'s use and still unread —
  `0xBFC03494`'s half of that entry is closed (`strlen`, by table).
