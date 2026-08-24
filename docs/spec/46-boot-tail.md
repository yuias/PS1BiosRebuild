# Specification: The Boot Tail

Derived from [`docs/analysis/61-boot-tail.md`](../analysis/61-boot-tail.md), with
[`04`](../analysis/04-rom-init-sequence.md) for the sequence it extends and
[`58`](../analysis/58-program-loader.md) for the loader it ends in.

This is the group that makes the image do its job: after it, the boot reads `SYSTEM.CNF`
off the disc, sizes the kernel's tables from it, loads the boot file and runs it. It also
implements the four A0 slots `61` §8 found missing — `A0(9Ch)` SetConf, `A0(9Dh)`
GetConf, `A0(9Fh)` SetMem and `A0(A0h)` warm boot — because all four are this flow's
entry points.

## TAIL-1: Placement and flow

The tail is **ROM-resident** (`psxBootTail`, `src/boot/boot_tail.cpp`) and `kernelInit`
ends by calling it instead of halting — through a register jump, because `jal` cannot
cross the region boundary (`SYS-11`). It never returns.

```
psxBootTail(warm):
    arm -> stop                        # TAIL-4; the reference's stage 0x385
    post(7)
    psxBootShell()                     # TAIL-2, as amended by SHELL-1
    post(8)
    cdInit()                           # TAIL-5: A0(54h), assembled from its parts
    # the PIO shell hook would run here TAIL-3
    printf(<our bootstrap banner>)
    arm -> stop                        # 0x386
    post(9)
    if not warm:
        readSystemCnf()                # TAIL-6, TAIL-7, TAIL-8
    arm -> stop                        # 0x388
    kernelSetup()                      # TAIL-9
    printf(<"boot file %s">, name)
    arm -> stop                        # 0x389
    clearUserRam()                     # TAIL-10
    launch()                           # TAIL-11, TAIL-12
```

Our boot runs the tail **after the self-test**, so the POST ladder gains `0x07`, `0x08`,
`0x09` after `0xF8`. The reference emits them before its CNF read too; only the
self-test's position between `0x06` and `0x07` is ours (SELF-6's "last" now means "last
before the tail").

## TAIL-2: No shell — deviation, and the half of it that had to come back

The reference copies `0x67FF0` bytes from ROM `0xBFC18000` to `0x80030000`, flushes the
cache and calls it between POST 7 and POST 8, and it returns (`61` §4). The blob is
program and artwork together, and `docs/clean-room-policy.md` rule 3 forbids reproducing
it. **The menu, the memory card manager, the CD player and every pixel of it stay
unimplemented.**

This requirement originally said "ours writes POST 7 and POST 8 with nothing in between",
and closed with "nothing downstream of this deviation changes". **The second half was
wrong**, and only an emulator with an empty drive could show it: the shell is also what
holds the boot until a disc is present, and TAIL-5's `CdInit` runs against an empty drive
without it. `docs/analysis/63-shell-disc-probe.md` measures the contract and
[`48-boot-shell.md`](48-boot-shell.md) specifies the slot's contents; the call is
`psxBootShell()` and the flow above is amended to show it.

The mistake is worth keeping rather than deleting. It is `DEV-2a`'s family again: the
deviation was assessed by reading what the tail does *after* the shell returns, which is
where the disc boot lives, and not by asking what the shell does *before* it returns.

## TAIL-3: No PIO hooks — deviation

The reference compares `"Licensed by Sony Computer Entertainment Inc."` against
Expansion 1 twice — `0x1F000084`/`[0x1F000080]` before the kernel exists,
`0x1F000004`/`[0x1F000000]` after CdInit — and calls through the pointer on a match
(`61` §5). **Ours performs neither compare.** Two reasons: the probe string is the
reference's own sentence, which the clean-room policy's "no original strings" rule
covers; and no environment this project runs in populates Expansion 1, so the compare
could only ever fail — the deviation is unobservable everywhere the image can be tested.

## TAIL-4: The staged abort protocol

`A0(B2h)` `ioabort` is a `longjmp` through `psxIoAbortBuf` (`ABORT-2`), and `61` §1
established that the reference re-arms **that same buffer** with `setjmp` before every
boot stage. Ours does the same: at each `arm -> stop` point, `psxSetjmp(psxIoAbortBuf)`
— a direct call; both are ROM-resident, and the arming frame is `psxBootTail`'s own,
which lives until `Exec` (ABORT-4a's constraint) — and a non-zero return goes to
`bootStop()`.

`bootStop()` writes **POST `0x0F`** and spins. The reference passes a stage number
(`0x385`-`0x399`, `61` §1's table) to `A0(A1h)('B', code)`, which is a self-calling slot:
its observable behaviour is POST `0x0F` followed by no progress, and that is what ours
reproduces. The stage numbers appear here as comments only — no path in the reference
ever surfaces them.

`kernelInit`'s existing single arm (ABORT-4, halt `0xFD`) covers everything before the
tail and is unchanged; the tail's first re-arm supersedes it from POST 7 on.

## TAIL-5: The CdInit call is load-bearing, twice over — and assembled from parts

The reference calls `A0(54h)` after POST 8 (`61` §3). Two drafts of this requirement
were wrong, and both failures were on a CPU:

1. **It cannot be skipped as redundant with `C0(12h)`.** The `"cdrom"` device's init
   hook is a stub (CDF-16); nothing before the tail arms the drive. And
   `psxCdFsOpenEvents`' unpaired `ExitCriticalSection` (CDF-13's quirk) is what
   guarantees interrupts are enabled before the boot's first CD transfer — the boot
   arrives here with whatever interrupt state the code before it left, and nothing
   else in the tail turns interrupts on before the drive needs them. The reference's
   boot leans on the same accident, which is presumably why the "exits a critical
   section it never entered" defect could never have been noticed from behaviour.
2. **It cannot be a direct `A0(54h)` call either, on this emulator.** `psxCdFsInit`
   retries `A0(95h)` until it answers non-zero, each retry re-issues `Init`, and from
   a cold drive the completion never lands inside any attempt's poll window
   (`docs/emulator-harness.md` §5a-ii; found when the first `PSX_SELF_TEST=OFF` build
   wedged at POST 8 — every earlier run had inherited a drive the self-test's step 16
   had already initialised).

So the tail assembles `A0(54h)` out of its parts, exactly as the self-test's step 17
does: one discarded `psxCdInitDriver`, CDC-4c's completion rule — the first command the
driver **accepts** proves the `Init` landed — that command's own INT3, and
`psxCdLoadVolume`, whose result is not examined. Both waits are bounded by step 17's limit
and end in `bootStop()`. On the console both shapes converge; the drive ends in the same
state.

`psxCdFsOpenEvents` — the events, the chain nodes and the interrupt-enabling `ExitCS` —
**was part of this list and is not any more**. `SHELL-3` moves it into the shell, which now
runs first on every boot, because calling it in both places would leak five event
descriptors (CDF-18c). The interrupt-enable it carries still lands before the first CD
transfer; it lands earlier.

### TAIL-5a: The failure arm, corrected

This requirement used to end its `psxCdLoadVolume` sentence with "a drive with no readable
disc fails here, the CNF open then fails, and the default boot file's load turns that into
POST `0x0F`". **That is true of a disc the drive cannot read and false of a drive with no
disc at all**, and the difference was invisible from here: `tools/runimage.py` mounts a
disc on every run (`docs/emulator-harness.md` §5a-i), so "no readable disc" was the only
case this project could reach.

Measured against an emulator that can present an empty drive, the boot does not fail here —
it **hangs**, in `waitForDrive`, which is unbounded on purpose and returns on the driver's
done or error event and on nothing else (`docs/analysis/63` §1, §6). POST `0x0F` is never
reached.

`SHELL-1`'s wait is what fixes it, by ensuring this code is never entered without a disc,
which is the ordering the reference has always had.

## TAIL-6: Reading `SYSTEM.CNF`

```
readSystemCnf():
    arm -> stop                                  # 0x387
    fd = B0(32h)("cdrom:SYSTEM.CNF;1", 1)        # through the vector, LOAD-1a's shape
    if fd >= 0:
        printf(<"setup file %s">, name)
        arm -> stop                              # 0x38F
        n = B0(34h)(fd, buffer, 0x800)
        if n != 0:
            buffer[n] = 0
            B0(36h)(fd)
            arm -> stop                          # 0x390
            psxParseSystemCnf(buffer, config, bootName)
            return
    else:
        arm -> stop                              # 0x391
        [0x180] = 0
    config = defaults; strcpy(bootName, "cdrom:PSX.EXE;1")
```

- **Mode `1`**, the bit nothing tests (LOAD-3's).
- The buffer is the tail's own `0x800`-byte object. The reference reuses the loader's
  shared sector buffer at `0xA000B070` (`57` §3a); ours is separate because the sharing
  is unobservable — the CNF content is dead before the first header read — and a
  separate object keeps the parser host-testable. Recorded, not hidden.
- **The zero-byte-read path applies the defaults but does not clear the argument at
  `[0x180]`** — only the parser and the open-failed path clear it (`61` §6). On that path
  the argument is whatever the word held, which at power-on is uninitialised RAM.
  Reproduced.
- A failed `close` is ignored; the reference never looks at it.

## TAIL-7: The parser

`psxParseSystemCnf(buffer, config, name)` is portable (`src/lib/system_cnf.cpp`) and
reproduces `61` §6 exactly:

- Entry: `config[0..2] = 0`, `name[0] = 0`, the byte at `[0x180]` = 0.
- Four independent passes over the buffer: `"TCB"` → `config[0]`, `"EVENT"` →
  `config[1]`, `"STACK"` → `config[2]`, then `"BOOT"`.
- A key matches by **`strncmp` at line start** — the start of the buffer or the byte
  after a `'\n'` — so it is a **prefix** match: a line starting `"TCBX"` matches `"TCB"`.
- After the key: skip characters whose `ctype` flag has `0x08`, require **`'='`**, skip
  `0x08` again. **A matched line that fails this abandons the whole pass** — a later,
  well-formed line for the same key is never seen. Reproduced; it is what the reference's
  shared epilogue does.
- Values are **hexadecimal, always**: accumulate while the flag has `0x04` or `0x40`,
  digits as `c - '0'`, letters as `toupper(c) - 0x37`. No prefix handling, no decimal:
  `TCB = 10` is sixteen TCBs.
- The first match wins; the pass stores, prints `<key, value>` (TAIL-11's wording rule)
  and returns.
- `"BOOT"`: the token up to the first `0x08`-flagged character becomes `name`; the rest
  of the line goes to **`[0x180]`** with `strncpy`'s semantics and bound `0x80` — so a
  trailing `'\r'` stays in the argument, a line of `0x80`-plus leaves it unterminated,
  and a shorter one is NUL-padded. Both are printed. Only the first `BOOT` line acts.
  The argument travels to the program **only** as that low-memory string — `Exec` still
  gets `(header, 1, 0)`.
- **One deviation inside the split** (HEAP-0's rule): on a line whose token reaches the
  line end without a space — an LF-only file's `BOOT=name` — the reference's token scan
  runs past the line into whatever follows, unbounded, until some space-flagged byte
  turns up to take a NUL. Ours stops the token at the line end and leaves the argument
  empty: the reference's effect is an unbounded scan and a stray store, which is the
  class of defect this project does not reproduce.

`0x180` is an ABI address the same way `0x140`/`0x150` are: it is where a shipped
program looks for its boot argument. Recorded in project-state §3's table by this group.

## TAIL-8: The defaults

From the reference's ROM constant (`61` §6), applied when the file cannot be opened or
reads zero bytes:

| `config` word | Value | Meaning |
| --- | --- | --- |
| `[0]` | `4` | TCB count |
| `[1]` | `0x10` | event descriptor count |
| `[2]` | `0x801FFF00` | the program's stack top |

and the boot file's name becomes `"cdrom:PSX.EXE;1"`.

## TAIL-9: `kernelSetup` — the tables come from the kernel heap

```
kernelSetup():
    EnterCriticalSection()
    C0(08h)(0xA000E000, 0x2000)              # psxSysInitMemory, through the vector
    chain = B0(00h)(4 * 8);        bzero;  [0x100] = chain;  [0x104] = 0x20
    events = B0(00h)(config[1] * 0x1C);     [0x120] = events; [0x124] = bytes
        every descriptor status = 0x0000     # free, EVT-2's value
    [0x10C] = 4;  [0x114] = config[0] * 0xC0
    pcb = B0(00h)(4);  tcbs = B0(00h)(config[0] * 0xC0);  bzero both
        every TCB status = 0x1000            # free, THR-6's value
        tcbs[0].status = 0x4000;  pcb[0] = &tcbs[0]
    [0x108] = pcb;  [0x110] = tcbs
    initSyscallHandler(); initInterruptNodes(); initDefaultInterrupts()
    psxEnqueueCdIntr(); psxCdFsOpenEvents()
    ExitCriticalSection()
```

- This is the reference's `0xBFC06F28` minus its `"KERNEL SETUP!"` banner wording
  (TAIL-11) and run **once**, not twice: our static tables (THR-2, EVT-2) are the
  first pass the reference performs with the defaults, and this is the second. Every
  kernel reader follows the published pointers (`psxThreadTable()` reads `[0x110]`), so
  repointing is complete.
- **The wipe is the behaviour.** Re-carving closes every event and empties every chain,
  exactly as the reference's does; what survives is what the reference re-registers —
  the syscall node, the timer and VBLANK nodes, the default interrupt node, the CD's two
  chain nodes and its five events (`cdEvents()`, `61` §7, which is our
  `psxCdFsOpenEvents`). The re-registration goes through the vector — `C0(01h)`,
  `C0(00h)`, `C0(0Ch)` — as the reference's does, but with **our priorities and order**:
  the reference passes chain numbers `0`, `3` and `1` where our specs put all three at
  priority 0 and rely on DEFI-7a's registration order. A recorded deviation carried
  over from specs 13/14/19, not a new one; the negative test in project-state §4 is why
  the order is not free.
- `[0x10C]` (process control block size) joins the published words; the reference has
  always written it and our static init never did.
- The **critical section is ours** — the reference runs this with whatever interrupt
  state it has. At carve time the chain table is momentarily empty, and an interrupt
  then would walk a table being replaced; the reference survives on luck (nothing is
  due), ours makes it explicit. Unobservable from software: nothing can run during it.
- The heap sits at `0xA000E000`-`0xA000FFFF`, above the kernel's BSS. A link-script
  assertion (`__bss_end <= 0xE000`) turns a future collision into a build failure.
- `SetConf` (TAIL-13) runs the same function, which is why it is factored.

## TAIL-10: User RAM is zeroed before the load

`clearUserRam()` stores zero words from `0xA0010000` up to the current `$sp` masked into
kseg1 (`$sp | 0xA0000000`), exactly the reference's `0xBFC0D850`. The program cannot see
what ran before it; the kernel (below `0x10000`), the heap (`0xE000`, inside the kernel
region) and the boot stack (above `$sp`) survive.

## TAIL-11: Loading and launching

```
launch():
    if psxLoad(bootName, header) == 0:       # direct call: both ROM-resident, and the
        bootStop()                           # reference jals the address too (61 §3)
    printf(<pc0, t_addr, t_size>)
    header.s_addr = config[2];  header.s_size = 0
    printf(<s_addr line>)                    # its size conversion is "%08)" -- see below
    ExitCriticalSection()
    EnterCriticalSection()
    psxExec(header, 1, 0)
```

- **Wording**: every diagnostic in this group reproduces the reference's call — its
  position and its argument list — with our own words (LOAD-7, PAD-4a). One exception in
  kind: the reference's `S_ADDR` line ends in a conversion spec with no letter, `%08)`,
  so the `s_size` argument is passed and never printed (`61` §3). Ours reproduces the
  broken spec, because "the size is never printed" is the observable behaviour and
  spec 25's `printf` already defines what a letterless spec does.
- The `ExitCriticalSection`/`EnterCriticalSection` pair is the reference's `Exec`
  wrapper (`0xBFC0D570`) with its CD handshake omitted: the handshake is gated on
  `[0xA000DFFC]`, which nothing in the ROM or the kernel writes (`61` §9) — dead on
  every boot the image can perform. Deviation recorded. The net effect is kept: **the
  program is entered inside a critical section**, and it is the program's own job to
  enable interrupts.
- The stack patch is what makes `SYSTEM.CNF`'s `STACK` mean anything: `psxExec` takes
  `$sp` from `s_addr + s_size` (LOAD-5).

## TAIL-12: Return is an error

If `Exec` returns, the tail prints its end-of-program line (our words, the reference's
`"End of Main"` position) and calls `bootStop()` — the reference's `0x38C`. The code
after that is unreachable, which keeps `04`'s "the boot path never returns" true.

## TAIL-13: `A0(9Ch)` SetConf and `A0(9Dh)` GetConf

```
A0(9Ch)(evcb, tcb, stack):                   A0(9Dh)(evcbOut, tcbOut, stackOut):
    config[1] = evcb                             *evcbOut  = config[1]
    config[0] = tcb                              *tcbOut   = config[0]
    config[2] = stack                            *stackOut = config[2]
    kernelSetup()                                return    # $v0 untouched
```

The argument order is the reference's: `$a0` is the **event** count, `$a1` the TCB
count, `$a2` the stack top — note it does not match the `config` word order, exactly as
in the reference. Neither writes a return value.

## TAIL-14: `A0(9Fh)` SetMem

`SetMem(mb)` reads the RAM_SIZE register `0x1F801060`, clears bits `0x700`, and:

- `mb == 2`: writes the cleared value back, stores `2` to **`[0x00000060]`**, prints the
  change line.
- `mb == 8`: writes the cleared value with `0x300` set, stores `8` to `[0x60]`, prints
  the change line.
- anything else: prints the refusal line and **changes nothing** — no register write, no
  `[0x60]` store, and no error return; the function has no return value at all.

`[0x60]` joins project-state §3's ABI table: the RAM size in megabytes, read by shipped
software.

## TAIL-15: `A0(A0h)` warm boot

`A0(A0h)` re-boots the machine **without re-reading `SYSTEM.CNF`**, reusing the
configuration, boot-file name and `[0x180]` argument still in RAM — which is what makes
it useful: software can store a new boot name (or call SetConf) and warm-boot into it.

Ours: quiet the SPU, `SR &= ~0x402`, then enter `reset.S` at stage 5 with **`$a0 = 1`**.
Stage 5 zeroes the BSS, rebuilds the stack, relocates the kernel and reinstalls the
syscall interface; `kernelInit` receives the flag and passes it to the tail, which skips
`readSystemCnf()` (TAIL-1). The flag travels in a register precisely so that RAM never
holds it: a cold boot cannot be mistaken for a warm one at power-on.

Consequences, each recorded as a deviation from the reference's `0xBFC06CA4`:

- The warm path re-runs everything from stage 5 on, self-test excepted (below) — so it
  re-emits POST `0x03`-`0x06` where the reference re-emits only its banner and POST 6.
- `C0(12h)` runs with our fixed dummy-console selector, as on every boot. The
  reference's warm path honours `[0xA000B9B0]`, but that word's only writer is an
  exported setter nothing reachable calls (`61` §11), so no testable behaviour differs.
- **The self-test does not run on the warm path.** The reference has no self-test at
  all; re-running ours would re-drive every device and hide the warm path's one job
  behind twenty-one steps.

### TAIL-15a: The configuration survives relocation

`config`, the boot name and nothing else live in a **`.persist` section** — placed after
the BSS, excluded from stage 5's zeroing loop and from the kernel image copy, and inside
the `< 0xE000` assertion. At power-on it is uninitialised, which is safe: every cold
boot writes all of it (TAIL-6/TAIL-8) before anything reads it, and the warm entry is
only reachable through `A0(A0h)`, by which time a cold boot has filled it.

## TAIL-16: The boot file's name is published to the loader

`psxBootFileName()` (LOAD-6e) returns the persist name buffer instead of the empty
placeholder it has carried since the loader group. `A0(51h)`'s unconditional fallback
(LOAD-6c) therefore now loads the disc's boot file, which is what the reference's does —
LOAD-6e's "nothing analysed writes it" was `58` §7's open debt, and `61` §3 paid it.

## TAIL-17: Verification

| Layer | Covers |
| --- | --- |
| `tests/` | the parser, completely: prefix match, malformed-abandons-pass, hex accumulation, first-match-wins, the BOOT split, the argument bound, the defaults |
| `checkimage.py` | `A0(9Ch)`, `A0(9Dh)`, `A0(9Fh)`, `A0(A0h)` pinned; ROM residency |
| `bios.ld` | `__bss_end` and `.persist` below `0xE000` |
| `runimage.py` | **the acceptance**: the self-test ISO gains a `SYSTEM.CNF` and a boot PS-EXE that writes POST `0xAA` and spins; the expected trace becomes `... 0xF8, 0x07, 0x08, 0x09, 0xAA` — the image boots software |

`runimage.py` mounts a disc on every run, so the trace above is also what constrains
`SHELL-6`: the shell's probe must find that disc on its first attempt and leave this
trace unchanged. The empty-drive path it exists for is gated elsewhere (`SHELL-8`).

Not covered, recorded: the warm path (`A0(A0h)`) runs on no CPU — a self-test step
cannot re-boot the machine it is testing, and the acceptance program would loop if it
warm-booted. SetConf/GetConf/SetMem are host-testable in their logic only; their slots
are pinned and their table wiring is the same `SELF-9`-shaped gap as `KMEM-8`'s.
