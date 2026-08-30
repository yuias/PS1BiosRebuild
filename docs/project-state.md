# Project State and Working Method

Read this first when picking the project up. It records where the implementation stands,
how the work is done, what the verification does and does not cover, and what is next.

`README.md` is the front door for building. [`docs/emulator-harness.md`](emulator-harness.md)
is the front door for running. This is the working document.

> **Where the work is right now:** between groups, with nothing half-done — and **the
> image does its job: it boots software off a disc, a commercial title included, and it
> now waits for one instead of hanging when the drive is empty** (`docs/spec/48`). The
> boot tail (`docs/spec/46-boot-tail.md`) reads `SYSTEM.CNF`, sizes the kernel's tables
> from it, zeroes user RAM, loads the boot file and runs it; `tools/runimage.py`'s trace
> ends at POST `0xAA`, written by a program the image loaded off an ISO, and Tales of
> Phantasia (SLPS-01770) boots to its own library init on a `-DPSX_SELF_TEST=OFF` build
> (§5.1).
>
> **Every real function in every table is implemented bar two** — `strtod` and `atof`,
> which §5 defers by choice because they need software floating point. That sentence used
> to be unqualified and was wrong: `docs/analysis/65` found twenty-one slots holding
> functions this project already had and had never published, `docs/analysis/66` found
> `A0(B4h)` unread, and both landed (`docs/spec/50`, `docs/spec/51`). `strtok` was the
> third until `docs/analysis/67` read it. What is left is `docs/analysis/51`'s reserved
> stubs, the reference's null slots, `C0(09h)` and those two.
>
> The tree is clean and all five verification layers pass: `cmake --build build`,
> `ctest --test-dir build-tests` (33/33), `tools/runimage.py build/bios.bin` —
> twenty-two self-test steps to `0xF9`, then the boot itself to `0xAA` — and
> `tools/runshell.py build-nost/bios.bin`, which boots with an empty drive, puts a disc in
> and requires the boot to carry on. **On a display the image now says what it is while it
> waits**: three lines at 256x240 carrying the project, the ROM version and the commit it
> was built from (`docs/spec/49`).
>
> **Read §3's "The kernel is four bytes from its heap" before adding anything to the
> self-test.**

---

## 1. Where it stands

| Table | A function | The reference's do-nothing | A stub returning `-1` | Total |
| --- | --- | --- | --- | --- |
| A0 | 123 | 46 | 23 | 192 |
| B0 | 68 | — | 26 | 94 |
| C0 | 23 | 5 | 2 | 30 |

`tools/checkimage.py` prints this on every build — it did not until `docs/spec/50`
landed, and the "100 of 192" this table used to carry had drifted from what the tree
held. `git log --oneline` shows the order things landed.

The middle column is `ALIAS-4`: slots the reference fills with its own two-instruction
`jr $ra; move $2, $zero`. Ours answer `0` there, as the reference does. The last column
is `SYS-6`'s and `HEAP-9`'s: slots the reference crashes or hangs on, plus the three
functions §5 defers.

### Working

- **Boot**: reset stub, memory controller, cache init, kernel relocation, POST codes.
- **The self-test** (`docs/spec/18-boot-self-test.md`): **twenty-two steps, POST `0xE0`
  to `0xF9`**, and `tools/runimage.py` turns them into a pass/fail gate in a few seconds.
  It proves on a CPU that threads, syscalls, events, root counters and interrupts work;
  that a file can be opened, written and closed through a device on both dispatch paths;
  that a whole memory card read, a whole CD-ROM command and a file read off an ISO 9660
  disc all reach real hardware; that `exit` unwinds; that both controller ports are polled
  from the frame interrupt; that the GPU answers a reset and a sync; that twenty
  A-functions of the library run through the A0 vector; and that the published aliases
  hold real code after the install (`ALIAS-6`). §4's table lists what each layer
  covers and what it misses.
- **The boot screen** (`docs/spec/49-boot-screen.md`): a display init, a framebuffer clear
  and three lines of the project's own glyphs, drawn once before the wait. The first thing
  in the image to drive a GPU transfer on a CPU, and the first to reach the font through
  its vector.
- **The boot shell's slot** (`docs/spec/48-boot-shell.md`): the boot holds at POST 7,
  polling the drive with `GetID`, until a disc is there. The reference's own program in
  that slot is a menu and artwork and stays unimplemented; what it owes the boot is the
  wait, and that is what ours reproduces. Without it the tail's `CdInit` met an empty
  drive and hung in a wait that is unbounded on purpose.
- **Syscall dispatch**: the A0/B0/C0 trampolines, tables and the ABI-fixed addresses.
- **Library functions**: memory primitives, string functions, character classes, numeric
  conversion, the heap allocator, `rand`, sorting/searching, `setjmp`/`longjmp`.
- **Exceptions**: entry saves the interrupted thread into its TCB, walks the four handler
  chains, and returns through `ReturnFromException`. Chain nodes can be registered and
  removed.
- **Syscalls**: `syscall` works. Critical sections, thread switching and `ChangeTh`. An
  unrecognised exception stops with POST `0xFE` rather than looping.
- **Interrupts**: the timer and VBLANK nodes acknowledge their sources, so a machine with a
  timer running keeps executing. `C0(0Ch)`'s default node covers all eleven `I_STAT`
  sources — CD-ROM, DMA, GPU, SPU, SIO, PIO and the controller/memory-card line included —
  reporting each as an event without claiming the exception.
- **Root counters**: the three counters can be configured, read, reset, started and
  stopped, and `ChangeClearRCnt` sets whether the handler acknowledges a source. This is
  what makes a timer startable at all — `C0(00h)` masks everything and never re-enables it.
- **Events and threads**: descriptors and TCBs can be allocated, released and have their
  state changed.
- **The device table** (`B0(47h)`/`B0(48h)`): devices can be registered and removed, with
  their init and deinit hooks called. The first piece of the file abstraction.
- **The file control block table** (`docs/spec/21-file-descriptor-table.md`): sixteen
  `0x2C`-byte blocks, the allocator `open` will draw from, the bounds-checking lookup all
  six other file functions funnel through, and the shared `errno` word — plus `B0(54h)`
  `_get_errno` and `B0(55h)` `_get_error`. The first group since the string library with
  no target-only part except the publication below.
- **The file functions** (`docs/spec/22-file-functions.md`): `open`, `lseek`, `read`,
  `write`, `close`, `ioctl` and `isatty`, plus `C0(16h)`'s sync broadcast and the
  filename resolver. Every one ends in a device-supplied entry point, so none of them can
  succeed until a device exists -- but the dispatch itself now runs on a CPU.
- **The console** (`docs/spec/23-console-and-init.md`): `A0(99h)` registers a `"tty"`
  whose sixteen entry points all return 0, `C0(1Bh)` installs it, and `C0(12h)` runs the
  whole file-system init. `kernelInit` calls it, so the machine now boots with `stdin` on
  descriptor `0` and `stdout` on `1`, and `open("tty00:")` succeeds.
- **Character I/O** (`docs/spec/24-character-io.md`): `getc`, `putc`, `getchar`,
  `putchar` and `puts`, published under six A0 slots as well. `putchar` is a terminal --
  it expands tabs to an eight-column stop, sends CRLF and tracks a column. `gets` landed
  later, with `docs/spec/40-gets-and-exit.md`.
- **`printf`** (`docs/spec/25-printf.md`): the full conversion set, flags, width,
  precision and the length modifiers, over `putchar`. With it, the three diagnostics
  `DEV-1`, `FD-5a` and `FILE-12` deferred are now emitted, and `B0(49h)`
  `PrintInstalledDevices` exists.
- **The table publications** (`FD-2b`, `DEV-2a`): the file control block and device
  tables are advertised at `0x140`/`0x144` and `0x150`/`0x154`, the same way low memory
  already advertises the TCB and event tables. Write-only — the kernel's own lookups use
  their own base, so repointing either word moves nothing.
- **The console ring buffer** (`docs/spec/26-console-ring.md`): `_circputc`, `_circgetc`
  and the `_cdevinput` line discipline, plus `_ioabort` as a slot rather than a copy of
  its format string. The kernel calls none of them — they are the half of the serial
  console that lives in the kernel, and they are what the driver's `read` pops from.
- **The serial console** (`docs/spec/27-serial-console.md`): `A0(98h)` and the driver
  behind it — an **SCN2681 DUART at `0x1F802020`**, not the SIO port. Polled from end to
  end: `open` configures a channel at 9600 baud, `read` drains the receiver through the
  line discipline into a ring, `write` spins on the transmitter, and a BREAK steps the
  baud rate down and says so. `C0(1Bh)`'s selector `1` installs it, which closes the one
  place our `C0(1Bh)` used to differ from the reference.
- **The I/O abort path** (`docs/spec/28-io-abort.md`): `A0(B2h)` is a `longjmp`, so
  `ioabort` does not return. `kernelInit` arms the buffer and halts with POST `0xFD` if
  anything unwinds to it — a file table with no free block, a ring popped empty, or a
  device handed a direction it does not have.
- **The card request queue** (`docs/spec/29-card-request-queue.md`): `InitCard`,
  `StartCard`, `StopCard`, the three `_card_*` requests, and the state readers. A request
  records itself and sets a pending bit; a channel takes one request at a time.
- **The card scheduler and watchdog** (`docs/spec/30-card-scheduler.md`): the driver's
  VBLANK chain node. It acknowledges the frame interrupt — which is what `StartCard`'s
  `ChangeClearRCnt(3, 0)` takes away from the timer node — undelivers all five card
  events every frame, alternates the serviced channel, and abandons a transfer that has
  not finished within one frame.
- **The card transfer driver** (`docs/spec/31-card-transfer-driver.md`): the second chain
  node, on the controller port's interrupt. It runs one protocol step per interrupt and
  turns the step's answer into "keep going", "done" or "stop" — releasing the port,
  reporting through one of five events, and leaving a cause of death in the channel's
  state byte.
- **The card protocol** (`docs/spec/32-card-protocol.md`): the three state machines —
  read, write and info — one step per interrupt, with the sector payload as steps rather
  than as the routine the reference patches into its own exception entry (`PROTO-7`).
  The memory card is now complete as far as the transport goes: a request queued through
  `_card_read` is scheduled, driven byte by byte and reported. **The self-test drives all
  140 steps of a read against a real card** (`PROTO-11`, `CARD-7d`) -- one protocol step
  per interrupt, the payload, the checksum and the report.
- **The memory card's directory** (`docs/spec/33-card-directory.md`): the `"bu"` device,
  its `open`, `close` and `deinit`, the two directory transfers, the name lookup and the
  five A0 slots the whole thing is built on. A filename now resolves to a memory card:
  `open("bu00:NAME", mode)` reads the header, reuses or reloads a fifteen-entry cache,
  and either finds a file or claims blocks for one and writes the directory back. The
  self-test opens a name on a real card, so the header and directory are read over the
  transport rather than timed out (`DIR-14`).
- **The memory card's `read` and `write`** (`docs/spec/34-card-file-io.md`): a file offset
  becomes a card frame by walking the chain, transfers are chunked by block, and a frame
  the card refuses is retired into the broken-frame list with its data moved to a spare.
  The `"bu"` device is the first to set `kPsxDeviceBlock`, so `FILE-8`'s block arithmetic
  finally runs against something. Both the synchronous and the asynchronous paths are
  implemented; only the write's completion case is taken on symmetry (`FIO-7d`).
- **The asynchronous card API** (`docs/spec/36-card-async-api.md`): the eight operation
  codes the five outcome slots dispatch on, `A0(ACh)`'s interrupt-driven directory load,
  `A0(AFh)`'s write test and `A0(55h)`/`A0(70h)`. With it the memory card is complete: no
  entry point of it is on a stub. It also **corrects two guesses** -- `FIO-7d`'s write
  completion and `DIR-4f`'s fifth-outcome spec, neither of which was what the reference
  does.
- **The directory API** (`docs/spec/35-directory-api.md`):
  `FILE-14`'s seven reserved device entry points turned out to be reached by eight `B0`
  slots — `B0(40h)`-`B0(46h)` and `B0(59h)` — so the group is both layers: the
  dispatchers, and the card's `delete`, `undelete`, `firstfile`, `nextfile`, `rename` and
  `format` behind them. A card can now be listed, a file deleted and brought back, and a
  blank card formatted.
- **The CD-ROM's interrupt plumbing** (`docs/spec/37-cdrom-interrupts.md`): the first
  group of `docs/analysis/43-cdrom-survey.md`'s three. Two chain nodes on **chain `0`**,
  the drive's five-way interrupt dispatch, the DMA's sector countdown, and the
  per-node acknowledge switch.
- **The CD-ROM's command interface** (`docs/spec/38-cdrom-commands.md`): group 2, both
  halves at once. The six A0 slots, the busy token and its sequences, and all five
  interrupt causes -- which fills `CDI-9`'s stub. **The self-test drives a real drive
  through an `Init` and a `GetStat` on a CPU** (`CDC-17`): the project's first device
  transaction with nothing of ours standing in for the part.
- **The CD-ROM's file system** (`docs/spec/39-cdrom-file-system.md`): group 3, both
  halves. The `"cdrom"` device -- `open`, `close`, `read`, `firstfile`, `nextfile` and
  `chdir` -- over an ISO 9660 volume read the ordinary way: the primary volume descriptor
  at LBA `0x10`, the type-L path table, a forty-entry directory cache and a wildcard
  lookup. Ten A0 slots, three of which publish device entry points raw. `tests/` drives
  every entry point against an ISO image built in memory, and **the self-test opens and
  reads a file off a real disc in the emulator** (`CDF-20a`) -- `tools/makeiso.py` builds
  one and `tools/runimage.py` mounts it.
- **`gets`, `exit`, and the init's two devices**
  (`docs/spec/40-gets-and-exit.md`): the rest of stdio. `B0(3Eh)` is a line editor with
  six control characters, a 125-character bound and a beep for everything it refuses --
  `CHR-8`'s deferral, closed. `B0(38h)` closes all sixteen descriptors by number,
  reinstalls the console and hands off to `A0(3Ah)`. And `C0(12h)` now registers `"cdrom"`
  and `"bu"`, which is what the reference does and what `CDF-17` denied.
- **The controller pad** (`docs/spec/41-controller-pad.md`): `B0(12h)`-`B0(16h)`, and the
  restructure they force. There is **one chain node**, shared with the memory card, so it
  moved out of `src/lib/card.cpp` into `src/lib/port_node.cpp` and its handler is now
  `pad; acknowledge; card`. Both ports are polled every frame over the real SIO registers,
  `B0(16h)` folds them into one word, and **the self-test polls both ports from the frame
  interrupt on a CPU** (step 19, POST `0xF5`). It also pays `CARD-7d`'s debt: the port
  reset clears the new-card flag, which four groups of card code did not.
- **The GPU** (`docs/spec/42-gpu.md`): `A0(46h)`-`A0(4Eh)`, the last group §5 item 4 had.
  Nine entry points, one sync everything funnels through, and **no state at all** — the
  first driver group here that keeps not one variable. Both rectangle paths, the linked
  list, the abort and the status read. **The self-test resets the GPU, reads `GPUSTAT`
  back and syncs, all through the A0 vector on a CPU** (step 20, POST `0xF6`).
- **The program loader** (`docs/spec/43-program-loader.md`): `A0(41h)`, `A0(42h)`,
  `A0(43h)` and `A0(51h)` — a filename becomes a running program. The first group built
  entirely on functions this project already had, so it adds no hardware surface at all.
  `psxExec` is assembly, because it writes `$sp`, `$fp` and `$gp` and calls through a word
  out of memory.
- **The kernel's own allocator** (`docs/spec/44-kernel-allocator.md`): `B0(00h)`,
  `B0(01h)` and `C0(08h)` -- a second heap with nothing in common with
  `docs/spec/06`'s but the word "malloc". Next fit with a rover, lazy forward-only
  coalescing, and a `free` that is one instruction of work. Fully portable: the first
  group since the file control block table with no target-only part at all.
- **The boot tail** (`docs/spec/46-boot-tail.md`): after the self-test, the boot does
  what the reference's does — `CdInit` (whose unpaired `ExitCriticalSection` is what
  turns interrupts on for the first CD transfer, TAIL-5), `SYSTEM.CNF` read and parsed
  (hex-only values, first match wins, the `BOOT` argument published at `0x180`), the
  kernel's chain/event/TCB tables **re-carved from the kernel heap** with the configured
  counts and republished, user RAM zeroed to `$sp`, and the boot file loaded and
  `Exec`'d inside a critical section. Failures are the reference's: POST `0x0F` and no
  progress. **`A0(9Ch)` SetConf, `A0(9Dh)` GetConf, `A0(9Fh)` SetMem and `A0(A0h)` warm
  boot** are implemented with it — the warm path re-enters `reset.S` stage 5 with its
  flag in `$s0`, so RAM never holds it, and reuses the persist block (`.persist`,
  outside the zeroed BSS) instead of re-reading the disc.
- **The Shift-JIS font** (`docs/spec/45-shift-jis-font.md`): `B0(51h)` and `B0(53h)`, a
  Shift-JIS code to the address of its glyph. **The reference's glyphs are 104 KB of
  bitmap artwork, which `docs/clean-room-policy.md` rule 3 forbids reproducing**, so the
  interface is reproduced over a font of our own: `tools/makefont.py` builds the two
  blocks at build time from a vendored, freely-licensed BDF (`licenses/README.md`).
- **Event delivery**: the state machine is complete. `DeliverEvent` broadcasts to every
  matching enabled descriptor, either marking it or calling its callback; `WaitEvent`
  blocks until a delivery arrives; `UnDeliverEvent` cancels one. The syscall fault path
  and all four interrupt nodes notify for real, so a timer tick is observable — by
  callback, by polling `TestEvent`, or by blocking in `WaitEvent`.

- **The published aliases** (`docs/spec/50-published-aliases.md`): `A0(5Bh)`-`A0(6Eh)`
  reach the three device drivers' entry points, `A0(6Fh)` clears a control block's error
  word and `C0(13h)` opens the standard descriptors. Seventeen of the nineteen were
  already implemented and simply unpublished, which is the group's whole point — and the
  reason to read a table for what it *holds* rather than for what is missing from it.
- **`A0(B4h)`** (`docs/spec/51-system-info.md`): fifteen indices over the identification
  block at `0xBFC00100`, which is now a struct with the reference's offsets rather than
  two loose strings. The cold boot writes `[0x60]`/`[0x64]`/`[0x68]` for it, which this
  project had never done.

### Not working

- **Drivers for the remaining non-timer sources.** `C0(0Ch)` reports every `I_STAT` bit as
  an event, and three of them now have a driver behind them: the controller port (bit 7),
  which the memory card's transport and the pad's poll both claim; the CD-ROM (bit 2),
  which its own driver claims; and the GPU, which `A0(46h)`-`A0(4Eh)` configure along with
  DMA channel 2. What is left reported and not driven is the rest of the DMA channels,
  the SPU and the PIO — and **the image has no surface for any of them**, so this is a
  fact about the reference rather than a gap in the reimplementation.
- **The DUART, and only the DUART.** It is not emulated here, so the serial console's
  register sequence is verified against a fake in `tests/` and by nothing else. Everything
  else has come off this list: `CDC-17` runs a whole CD-ROM command against the emulator's
  drive, and `CARD-7d` a whole 140-step memory card read against a real card.
- **The SPU, and it never will be.** The image has no SPU surface at all: no address in
  `0x1F801C00`-`0x1F801E80` appears anywhere in it (`docs/analysis/55` §1). There is
  nothing to implement, so this is a fact rather than a gap.

---

## 2. How the work is done

One group of related functions at a time, in five steps. Every group so far has followed
this and it is worth keeping.

1. **Analyse from the ROM.** Disassemble with `tools/romdis.py`, work out what the code
   does, and write it up in `docs/analysis/NN-*.md`. Every claim names the command that
   reproduces it. Record what is *not* established rather than guessing.
2. **Specify.** Write `docs/spec/NN-*.md` with numbered requirements (`MEM-1`, `STR-8`,
   `EXC-3`, …). State behaviour and rationale, not code. Deviations from the reference get
   their own requirement saying what and why.
3. **Implement** from the spec, citing requirement IDs in comments where the reason is not
   obvious from the code.
4. **Test.** Host-native tests in `tests/` for anything portable; a static check in
   `tools/checkimage.py` for anything that is not; and, for anything that only exists at
   run time, a step in the boot self-test that `tools/runimage.py` gates on.
5. **Pin the slot** in `checkimage.py`'s `PINNED_A0_SLOTS` / `PINNED_B0_SLOTS` /
   `PINNED_C0_SLOTS`, so wiring a function to the wrong number fails the build.

Commits are split: one `docs:` commit for the analysis and spec, one `feat:` for the
implementation and tests.

### Established conventions

| ID | Convention |
| --- | --- |
| `HEAP-0` | Reproduce defects whose effect is an **observable result**; do not reproduce defects whose effect is **undefined behaviour**. Stated in `docs/spec/06-heap-and-random.md` and used everywhere since. |
| `JMP-6`, `EXC-9`, `WAIT-3a` | What `tests/` cannot reach, `checkimage.py` decodes out of the built image instead — register save offsets, `rfe` placement, `jmp_buf` layout, and that `WaitEvent`'s spin still contains a load. |
| `DEV-2a`, `FD-2b` | A table's own users are the wrong place to learn who advertises it. Both requirements claimed their table had no low-memory pointer, having read only the functions that consume it; `C0(12h)` publishes both. Read the initialiser too. |
| `DIR-4a`, `FILE-2a` | The same again, twice more, and both were load-bearing. `PROTO-8` called five A0 slots "read by nothing" having read only the driver that calls them; they are the card file system's completion flags. `FILE-2a` called `open`'s third argument a leftover register; it is `mode`, and the memory card reads a block count out of it. **"Nothing reads it" is a claim about code that does not exist yet.** |
| `FIO-7d`, `DIR-4f` | **Structural symmetry is a hypothesis, not evidence.** `FIO-7d` implemented the asynchronous write's completion as the read's, on the argument that the two paths mirror each other everywhere else. All three of its claims were wrong (`AOP-4`), and `DIR-4f`'s invented event spec for the fifth outcome was wrong too. Mark what is taken on symmetry, and read it before anything is built on it — which is what `FIO-7d` did, and is why this cost one group rather than three. |
| `CHAIN-2a`, `CARD-7d` | **A deferred open question is a debt, and the group it was deferred to has to pay it.** The card's `StartCard` calls a routine `docs/analysis/32` recorded as "what is this, group 2's" — and group 2 never came back. Nothing configured the controller port, so no transfer could clock a byte, and `DIR-14` recorded the symptom as an emulator limitation for four groups. Underneath it, the chain table's stride disagreed between the C++ and the assembly, which only a caller using a chain other than `0` could ever notice. **Neither was reachable by any layer below the emulator**, and the host stub for the chain table encoded the same mistake as the code. |
| `CDF-17`, `STD-5` | **A grep is only as wide as the disassembly under it.** `CDF-17` claimed no thunk anywhere calls `A0(96h)`, from a grep over `tools/romdis.py assets/…` — the **ROM**. The thunk is in the relocated kernel, which has to be disassembled from its own slice at its own VMA, and `C0(12h)` has called `A0(96h)` and `A0(97h)` all along. `CON-1` had said so years of commits earlier. Same family as `DEV-2a` and `PROTO-8`: when writing "nothing calls this", name the disassembly the claim covers. |
| `CARD-7d`, `CARD-8` | **Adjacency is not ownership, and two half-answers in one document do not check each other.** `docs/analysis/33` recorded `0x74C0` twice — as `_new_card`'s flag, and, four paragraphs later, as "the pad driver's, because a dozen writers sit in the pad's address range". Same word; the second note argued from layout and won, so `CARD-7d` left the port reset's clear out. The dozen writers are the card's own protocol machines. When two notes name one address, reconcile them before either becomes a requirement (`docs/analysis/54` §4). |
| `ABORT-3` | **A `jr $ra` is not evidence that a function returns.** `ioabort`'s was believed for three groups running, and the call before it turned out to be a `longjmp`. Read what a function calls, not only how it ends — the same failure as `DEV-2a`, one level down. |
| `SELF-9a` | **An inline-assembly call must declare every register the callee destroys as an output.** Fourteen vector helpers across `src/` passed `$a0`-`$a3` as `"r"` inputs, so the compiler could reuse a register the call had clobbered. It went unnoticed for the whole project because it only bites when the allocator happens to reuse one, and the symptom moves when unrelated code is added nearby. |
| `CHAIN-7`, `EVT-8`, `THR-8`, `SYSC-12`, `IRQ-8`, `DLV-7`, `RCNT-10` | Split the target-only part (a low-memory address read, a hardware register, an `rfe`) into its own translation unit so the logic stays portable and `tests/` substitutes a stub. Keeps test hooks out of the logic. |

### Layout

```
src/boot/     ROM-resident: reset path, and A-functions (ROM-resident, uncached)
src/kernel/   relocated kernel: B/C-functions, exception entry, the target-only shims
src/lib/      portable logic, built by both the target and tests/
tests/        host-native tests, plus stubs for the target-only accessors
```

`PSX_ROM_UNIT` (`include/psx/rom_section.hpp`) places a **whole file** in ROM, and goes
once before the first definition. **A-function files get it; B- and C-function files must
not** — they belong in the relocated kernel. `checkimage` enforces both directions, and has
caught the mistake more than once.

Per-file, not per-function (`SYS-11a`): an attribute cannot reach `namespace {}` helpers or
compiler-generated code, and leaving them behind puts a region boundary inside a group,
which `j`/`jal` cannot cross. `PSX_ROM_TEXT` still exists for a one-off, but prefer the
unit macro.

---

## 3. Facts worth knowing before touching anything

These took the longest to establish and are easy to get wrong from first principles.

### The ABI is addresses, not just signatures

Shipped software calls the vectors directly and patches the tables in place, so the
locations are fixed as firmly as the calling convention:

| Address | Contents |
| --- | --- |
| `0x00000000`, `0x00000080` | exception vectors |
| `0x00000060` | RAM size in megabytes, written by `A0(9Fh)` SetMem |
| `0x000000A0`/`B0`/`C0` | syscall trampolines, 16 bytes each |
| `0x00000100`/`0x104` | exception chain table base / size in bytes (4 chains, 8 bytes each) |
| `0x00000108`/`0x10C` | process control block pointer / size; the PCB's first word is the running TCB |
| `0x00000110`/`0x114` | TCB table base / size **in bytes** |
| `0x00000120`/`0x124` | event descriptor table base / size **in bytes** |
| `0x00000140`/`0x144` | file control block table base / size **in bytes** |
| `0x00000150`/`0x154` | device table base / size **in bytes** |
| `0x00000180` | the `BOOT` line's argument string, `0x80` bytes (TAIL-7) |
| `0x00000200`-`0x4FF` | A0 jump table, 192 entries |
| `0x00000500` | kernel image base |
| `0x00000674` | C0 table, 30 entries |
| `0x00000874` | B0 table, 94 entries |

Calling convention: `$t1` = function number, `jal` to the vector. `$t0` and `$t1` are
destroyed. The dispatcher ends in `jr`, so `$ra` is the original caller's.

### The kernel is linked for kuseg

Base `0x00000500`, not `0x80000500`. Table entries are absolute addresses software reads
back, and the reference publishes them as bare `0x0000xxxx`. The R3000A here has no TLB, so
kuseg is direct-mapped and cached.

### …so kernel and ROM code cannot `j`/`jal` at each other

`j`/`jal` encode a 26-bit word target and take the top four address bits from the current
PC. The kernel runs at `0x00000500`, and is entered during boot through its uncached alias
at `0xA0000500`; ROM is at `0xBFC00000`. No direct jump can cross that.

**The linker does not complain — it wraps the target and carries on.** That is how fifteen
of them shipped undetected through the link script, `checkimage` and the host tests. The
reference has the same constraint and answers it with cross-vector thunks
(`docs/analysis/15-syscall-handler.md`, `0x6A80`); `trampolineA0` already does the right
thing with `lui`/`addiu`/`jr`.

It bites in both directions, and `PSX_ROM_TEXT`'s per-function granularity is why: a
`namespace {}` helper in a ROM-resident file is not marked, so it lands in the kernel and
every call to or from it crosses the boundary. See
[`docs/emulator-harness.md`](emulator-harness.md) §4.

### A TCB *contains* the exception save area

`$k0 = TCB + 8`, register `N` at `N * 4` from there, then EPC/`$hi`/`$lo`/`Status`/`Cause`.
A TCB is a saved thread. That is what makes a switch one pointer store: `ChangeTh` raises a
`syscall`, the verifier repoints the process control block, and `ReturnFromException`
restores from a different TCB.

`$k1` is saved but `$k0` is not — `$k0` is the base register the save sequence is built on.

### Free is not zero everywhere

- Event descriptor free = `0x0000`
- **TCB free = `0x1000`**

A zeroed TCB table has no free entries and `OpenTh` fails forever. This is the trap that
`THR-6` exists for.

### `IEp`, not `IEc`

`ReturnFromException` ends with `rfe`, which pops `IEp` into `IEc`. So the bit that decides
whether a resumed thread has interrupts enabled is `IEp` (`Status` bit 2). The critical
section syscalls use mask `0x404` = `IEp | Im[2]`.

### The boot's interrupts come from a defect

Nothing in the boot deliberately enables interrupts before the disc is read. What does
it is the CD init's unpaired `ExitCriticalSection` — the "exits a critical section it
never entered" quirk (CDF-13, in `psxCdFsOpenEvents`) — which both the reference's tail
and ours lean on (TAIL-5). Skip that call and the first CD transfer of the boot waits
forever for an interrupt that cannot be taken; that is how it was found. And `A0(54h)`
itself cannot be called whole on this emulator — its retry loop re-issues `Init` and
never sees a cold drive's completion — so the tail assembles it from parts, the
self-test's step 17 shape (TAIL-5, `docs/emulator-harness.md` §5a-ii).

### `I_STAT = ~bit` to acknowledge

`I_STAT` bits clear on a written `0` and are preserved by a written `1`. Writing the bit
itself clears every source **except** the one being acknowledged.

### Both the syscall and interrupt paths bypass the chain walk

They call `ReturnFromException` directly. Later nodes are not consulted and the exit buffer
is not used. For interrupts this is correct because only the acknowledged bit is cleared, so
the next exception picks up the next source.

### A sector delivered by DMA is not in the cache

`A0(7Eh)` writes RAM and leaves the cache alone, so a buffer the drive filled has to be read
through the `0xA000xxxx` alias (`CDF-19a`). The reference never has to say so because every
buffer address in its CD file system is a kseg1 one to begin with. A cached read returns
plausible zeroes rather than failing, which is what makes it expensive to find.

### The kernel is a few hundred bytes from its heap

`TAIL-9` puts the kernel heap at `0xE000`-`0xFFFF`, which is the reference's own layout
and not a choice — `C0(08h)(0xA000E000, 0x2000)` is what the boot passes. Everything the
relocator copies has to fit below it, and the link script asserts so
(`__persist_end <= 0xE000`).

**On the gated build, `__persist_end` is `0xDF4C`** — 180 bytes. The self-test is what
fills it: it is kernel-resident, it is the largest single translation unit in the kernel,
and it only exists on the default `-DPSX_SELF_TEST=ON` build. `docs/spec/51`'s step is
already a merged branch rather than its own `if` because a second `fail()` arm did not
fit, and `SINF-5` records that.

The figure has been four bytes and it has been zero: `STR-9`'s 260 bytes of buffer were
refused by the link script outright. What the assert has never done is let one through
silently, which is the point of it.

**Where the region actually goes**, measured off `build/bios.elf.map` and
`build-nost/bios.elf.map` (`0x500`-`0xE000` is 56,064 bytes):

| | shipping | gated |
| --- | --- | --- |
| copied image (code + rodata + initialised data) | 28,640 | 36,432 |
| `.bss` | 16,608 | 19,312 |
| `.persist` | 140 | 140 |
| **free below the heap** | **10,676** | **180** |

**The whole of the difference is the self-test** — 10,496 bytes of it, about 7.6 KB of code
and 2.6 KB of `.bss`, which makes `src/kernel/self_test.cpp` more than twice the size of
the next translation unit in the kernel. Nothing else has grown out of proportion: after it
the largest consumers are the CD file system's directory cache (5.3 KB, all data), the
memory card driver (4.7 KB), the file table (4.3 KB) and the pad driver's patch surface
(2.5 KB, and fixed in size — `PATCH-4`..`8` make every offset in it ABI).

**The kernel proper is not oversized** — it is smaller than the reference's. The reference's
cold boot zeroes `0xA0009000`-`0xA000C160` (`docs/analysis/02`, `0xBFC003A8`), which is the
extent of the globals it expects to find zeroed, so it leaves roughly 7.8 KB below the heap.
Our shipping build ends at `0xB64C`, below that mark. The squeeze is entirely a diagnostic
the reference does not carry, which is why the answer is to move the diagnostic rather than
to shrink the kernel.

Consequences for the next group:

- **Measure before designing anything that lands in the kernel** — a self-test step or a
  library global. Relax the assertion to `0x10000`, build, read `__persist_end` out of
  `build/bios.elf.map`, and put the number back before committing. An overflow that gets
  past the assert shows up at run time as POST `0x0F` right after `0x09`: `.persist` lands
  inside the heap and the boot tail's table carve eats it.
- **The shipping build has room** — about 10 KB. `-DPSX_SELF_TEST=OFF` drops the whole
  unit, so this is a constraint on verification, not on the image that ships.
- **The way out is `SELF-10`'s, and it is no longer hypothetical.** Step 20 is a
  ROM-resident translation unit reached by `jalr` through a `volatile` pointer, which freed
  160 bytes rather than spending any. Any step whose subject is ROM-resident can go the
  same way; step 21, the A-function library, is the obvious next one and is the largest.
- **A test buffer has to justify its size.** `g_libHeap` was 512 bytes against a step that
  never has more than 36 allocated at once; sizing it to what the step asks paid for
  `STR-9`. There is not much of that kind of slack left.

### Reference quirks that are reproduced on purpose

Do not "fix" these; the tests assert them.

- `bcopy(src, dst, n)` vs `memcpy(dst, src, n)` — opposite argument orders.
- `strcmp` compares signed char; `memcmp` compares unsigned byte.
- `bzero`/`memset` return `nullptr` for `n <= 0`, not `dst`.
- `strpbrk` returns `s` when nothing matches; `nullptr` only for an empty subject.
- `strstr` does not backtrack, mis-reports single-character needles, and returns `nullptr`
  for an empty needle.
- `strtol` accepts a run of `'-'` (each toggling the sign), forces an out-of-range base to
  10, and lets `0b`/`0x`/`o` prefixes override the base argument.
- `atoi` is not `strtol` with base 10 — it has no `'o'` octal form.
- `bsearch` probes the low bound instead of the midpoint, so it misses most keys.
- `qsort` silently does nothing when its scratch allocation fails.
- `calloc` lets `n * size` wrap.
- `OpenEvent` leaves the event **disabled**.
- `DeliverEvent` skips an already-delivered descriptor, so **deliveries do not queue** —
  five timer ticks and one are indistinguishable.
- `DeliverEvent` silently ignores any `mode` other than `0x1000` and `0x2000`, after
  matching the descriptor.
- `StartRCnt(3)` unmasks VBLANK **and returns 0** — the I_MASK store sits in the range
  check's branch delay slot, so it happens before the check that decides the result.
- `StopRCnt` has no range check and always returns 1, so it is not `StartRCnt`'s mirror.
- `SetRCnt`'s `mode` bit `0x0001` acts when **clear**, so `mode = 0` is not "no options".
- The default interrupt node reports **Timer 2 under Timer 1's class** (`0xF0000006`), and
  nothing ever delivers `0xF0000007`.
- The default interrupt node's acknowledge clears **nothing** until a source is opted in
  with `SetIrqAutoAck`, because `I_STAT = ~0` preserves every bit.
- `WaitEvent` on an enabled callback-mode event spins forever — `DeliverEvent` never marks
  a callback descriptor delivered, and `WaitEvent` does not check `mode`.
- `longjmp(buf, 0)` returns 0, not 1.
- **Twenty-three slots are implemented by the thunk that calls them**, so calling any of
  them loops forever — nine in A0, thirteen in B0 and one in C0
  (`docs/analysis/51-published-stubs.md`). Two contiguous runs in B0 make them **reserved
  numbers rather than defects**: a table entry cannot be null and has no return value to
  invent, so a thunk to itself is what a reserved slot holds. Ours stay on the
  unimplemented stub, which returns, and `checkimage` pins that.
  **Six are reachable from the image**: `A0(A1h)` from thirteen sites, `A0(3Ah)` from
  `exit` and from a second `exit` in ROM, and `A0(40h)` from the one routine that reports
  on class `0xF0000010` and then stops.
- A `"cdrom"` file's `read` measures **everything** against `0x800` — the length, the
  position and the file's own size — so a one-byte read is an error, and reading past the
  end is `-1` rather than `0`.
- A `"cdrom"` `close` is three instructions and returns `0` without looking at anything.
- **`A0(42h)` validates nothing about what it loads.** The destination address and the
  length come out of the file, and it answers `1` whether or not the program's own read
  worked -- only the header's failure is reported. A header claiming `t_addr = 0`
  overwrites the exception vectors.
- **`A0(41h)`/`A0(42h)` never look at the executable's signature.** Any file at least
  `0x800` bytes long yields a header.
- **`A0(43h)` `Exec` returns**, and saves only `$s0` of the eight saved registers -- into
  the caller's own header rather than onto a stack, so a nested `Exec` on one header
  destroys the outer one's return path.
- **`A0(51h)` runs the boot file whether or not the caller's program loaded**, and then
  spins forever. Its epilogue is unreachable, which makes it the fourth function in the
  image that never returns.
- **`A0(51h)` never uppercases a filename that has no `':'` in it.** The prefix copy stops
  on the character after the one it stored, so with no `':'` to find it swallows the whole
  name -- `"prog.exe"` stays lowercase and only gains `";1"`.
- **`B0(53h)`'s bucket trees do not cover every trail byte**, and the gaps read an
  uninitialised stack byte as the bucket number -- in seven places. `B0(51h)` does not stop
  it, because it range-checks the sixteen-bit code and never looks at the trail byte.
- **The BIOS ships 104 KB of font, a fifth of the ROM, and never draws with it.** Nothing
  in the image calls either font function; the shell does.
- **The kernel's own allocator answers `0` from one failure path and `-1` from another**,
  for the same condition down two branches, so a caller cannot test the result with one
  comparison. Its `free` sets one bit and defers every other piece of work -- no merging,
  no rover update, no validation -- and its block tags use bit 0 to mean **free**, the
  opposite of the obvious reading and of `A0(33h)`'s heap.
- ~~`C0(08h)` is never called by anything in the image~~ — **wrong, and corrected**
  (`docs/analysis/61` §10): the ROM boot calls it through a thunk on every boot, twice
  when a `SYSTEM.CNF` exists, and carves the exception chain, event and TCB tables from
  the heap with `B0(00h)`. The original grep looked for direct `jal`s and missed calls
  through the published vectors.
- **`gets` bounds its line at 125 characters and beeps rather than overflowing** -- the one
  place in the image where a bound is both present and reported. It also **cannot end**:
  `getchar` has no way to report end of input, so only `0x0A` or `0x0D` leaves the loop and
  it never returns null.
- `gets` stores a **tab as a space** and `Ctrl-V` takes the next character verbatim, which
  is the only way to get a control character into the buffer.
- **`exit` ends in `A0(3Ah)`**, which is one of the four self-calling slots, so the
  reference's `exit` hangs. It closes all sixteen descriptors **by number**, free blocks
  included.
- **`C0(12h)` is idempotent for descriptors and not for devices.** It registers `"cdrom"`
  and `"bu"` without removing them first, so each call adds two more entries and a fourth
  call fills the ten-slot table.
- `A0(A6h)` answers `-1` when it cannot ask the drive, and `-1 & 0x10` is the shell-open
  bit -- so **an unanswerable drive is indistinguishable from an open lid**, and all four
  callers respond by reloading the volume (`CDF-4a`).
- The CD's `open` writes the loaded volume's checksum over the file control block's `+0x04`
  — the word `FILE-2a` established as the unit number — and its `read` compares the two, so
  changing the disc between them is caught.
- The CD's `read` transfers **whole sectors** and then reports a byte count **clamped to the
  file's size**, so it writes past the end of the file into the caller's buffer and says it
  did not.
- **`A0(A4h)` tests the lookup's answer against `0` where `open` tests `-1`.** The two
  disagree about the same return value, so "not found" makes `A0(A4h)` read a word from
  below the directory cache and report it as a file's first sector.
- `lookup` tests the directory load's failure against `0`, and the load reports `-1`. An
  unreadable directory therefore falls through to a scan of the **previous** directory's
  cache, which still has its entry count.
- The CD's directory cache is **one sector and forty entries**, and the path table **one
  sector and forty-four directories**. Every one of those limits truncates silently and the
  load still answers success.
- A CD directory entry's name field is twelve bytes with an unused four-byte hole after it,
  so **fifteen characters fit and nothing checks**. ISO 9660 level 1's longest name is
  fourteen; a level 2 disc corrupts its own cache.
- A CD file listing shares its cursor with `open`, exactly as the memory card's does — in
  code that shares nothing with it. The same mistake, made twice.
- `firstfile` starts the cursor at `0` and `nextfile` searches from `cursor + 1`, so **entry
  `0` can never be listed**. On an ISO disc that is the `"."` record.
- A disc change **permanently breaks the CD's listing**: `nextfile` reports it and then
  writes the old volume stamp back over the freshly loaded one, so every later call fails
  the same way.
- `A0(A5h)` returns the sector count it was **asked** for, not the one the driver reported,
  so a short read cannot be observed.
- The CD file system's `init` **exits a critical section it never entered** and its `deinit`
  **enters one it never exits**. Only deinit-then-init balances.
- The CD file system keeps its own error code at `0xA000B9B4`. Six writes, no read anywhere
  in the image — and it is the only failure detail `A0(A4h)`, `firstfile` and `nextfile`
  produce.
- The CD's `+0x40` sets the current directory by storing the string and validating nothing;
  what it returns is whether a disc is readable, not whether the path exists.
- `printf`'s precision counts the **sign**: `%.5d` of `-42` is `-0042`, five characters,
  where C gives `-00042`.
- `%hx` of `(short)-1` is `ffffffff` — the `h` modifier sign-extends before the
  conversion treats the value as unsigned.
- There is no `%%` case and no floating point: an unrecognised spec prints its own
  letter, which is how both `%%` and `%f` behave.
- `%s` prints `(null)` for a null pointer, while `puts` prints `<NULL>`.
- `putchar` expands a tab to the next eight-column stop and **never writes the tab**; a
  tab already at a stop still costs a full eight spaces.
- `putchar('\n')` emits `'\r'` first. `putc` does none of this — it is one `write`.
- `getchar` masks to **seven bits** and ignores the read's result, so it can never report
  end of input and is not `getc(0)`.
- `getc` sign-extends, so a data byte of `0xFF` is indistinguishable from failure.
- `puts` adds **no** newline and prints `"<NULL>"` for a null pointer.
- The dummy console is a `"tty"` that `isatty` **denies** — its flag word is `0x01` and
  `isatty` tests `0x02`. The serial console sets `0x03`. Two devices of the same name
  disagree.
- Writing to the dummy console reports **0 bytes**, so a caller looping until its buffer
  drains never terminates.
- `stdin` and `stdout` are descriptors `0` and `1` by consequence of first fit, not by
  assignment — and `C0(1Bh)`'s `!= 0` guard catches a failing device `open`, not drift.
- `lseek`'s `whence == 2` is accepted and does **nothing** — it reports the current
  position, not the end of the file, and only a fourth value is an error.
- `close` frees the descriptor even when the device's close fails, so a failure loses the
  handle with nothing to retry.
- `read`/`write` rewrite the control block's length **in blocks**, truncating, and the
  caller's byte count is not kept anywhere.
- Every `read` and every `write` first sends `ioctl(_, 0x6602, 0)` to the device of every
  *other* open descriptor.
- A filename's unit number is **hexadecimal**, and it is the trailing hex-digit run of the
  device name — so a device called `"cd"` could not be opened by any filename.
- `ioctl` returns `-1`, `1` and `0`, which do not nest: `< 0` misses a device failure and
  `== 0` misses a bad descriptor.
- A file control block is free when its flags word is **zero** — and `open` assigns its
  `mode` argument straight into that word, so `open(name, 0)` returns a descriptor the
  allocator will immediately hand out again.
- Every descriptor check is `flags == 0`, never `flags & 0x1000`. A block whose `mode`
  never contained the open bit passes all of them.
- `_get_error` on a bad descriptor overwrites `errno` with `EBADF`, destroying the value
  the caller was probably about to read with `_get_errno`.
- `errno` is never cleared on success, so it only means something after a call that
  already reported failure by its return value.
- A full console ring drops the character silently. An empty one is **fatal**: the
  diagnostic is an `ioabort`, which `longjmp`s out of the kernel, so `_circgetc` cannot
  underflow and the file allocator has no "table full" result at all.
- **A `syscall` cannot make progress while an interrupt fires faster than the exception
  path runs.** The interrupt is taken instead of the `syscall`, and `IRQ-6b`'s handler
  resumes without advancing `EPC` past it, so the instruction is retried and preempted
  forever. Found by adding a self-test step after one that left a `0x100`-target timer
  running (`SELF-6`).
- A memory card `read` or `write` **returns the byte count only when the length was a
  whole number of `0x80`-byte frames**. A one-byte read moves a frame, advances the
  position by `0x80` and reports `0` -- the same value it reports for "moved nothing, and
  nothing went wrong".
- **`mode` bit `0x8000` means two unrelated things on one descriptor**: skip the directory
  read at `open`, and take the asynchronous path on `read` and `write`.
- A memory card **filename is a pattern**: `'?'` in it matches any character, and the
  device's `open` passes the caller's name straight through as one. There is no way to
  ask for a literal name.
- A memory card **file's size comes out of `open`'s `mode`** -- the high sixteen bits are
  a block count. `mode` is not only bits.
- **Merely opening a file on a memory card writes to it.** The directory load sends the
  header's own bytes back to frame `0x3F`, unstamped, and ignores whether it worked.
- A directory load whose transfers fail leaves the cache **zeroed rather than freed**, and
  a zeroed entry is not a free one -- so the next create reports "not enough free blocks"
  on a card that is not there.
- The memory card driver is a **VBLANK client**: it takes the frame interrupt's
  acknowledge away from the timer node so that its own node can service one channel per
  frame. A transfer that has not finished by the next frame is abandoned, and that one
  frame is the entire timeout.
- The card driver undelivers all five of its events at the top of every frame, so a
  reader has exactly one frame to notice one. `DeliverEvent` not queueing (`DLV-2`) is
  what forces that.
- An XOFF discards everything typed until the XON, not just what is being printed — the
  same bit gates input and output. Both are matched on seven bits, so `0x93` stops the
  console too.
- The serial console's `write` needs `mode` bit `0x02` and diagnoses "bad function"
  without it, so `write(0, …)` to `stdin` is an abort rather than an error. Bit `0x01`,
  which `stdin` uses, is tested by nothing anywhere.
- A BREAK on the serial line steps the baud rate **down** — 19200, 9600, 4800, 2400,
  1200, 300, 110, then back to 19200 — and prints that it has, through the console it
  has just reconfigured. A `write` polls the receiver, so this can happen in the middle
  of the string being printed.
- The serial `write` leaves the control block's length at `-1`, including for a
  zero-length write, because the decrement is in the loop test's branch delay slot.
- A serial `transmit` gives up after 999 polls and loses the character with no report;
  an XOFF, by contrast, blocks it forever.
- **`rename`'s two control blocks are one control block.** The allocator marks nothing
  (`FD-5`) and nothing between the two calls writes a `flags` word, so both come back as
  the same block — and the second name's unit therefore decides which card the rename
  runs on.
- A memory card **`format` never checks whether a frame was written.** Thirty-six writes,
  thirty-six blocking waits, and every outcome discarded: only the transport refusing a
  request fails it.
- **A file listing shares one cursor with `open`.** `nextfile` resumes after whatever the
  last successful lookup found, so an `open` between two `nextfile` calls moves the
  listing.
- **`delete` commits its continuation entries before the head**, which is create's order
  and the wrong one for a delete: an interruption leaves a live head whose chain runs
  through deleted blocks.
- A failed `delete`, `undelete` or create **frees the file in the cache**, so the file is
  gone rather than left as it was, and the obvious retry cannot work.
- There are **two do-nothing stubs and they disagree**. The shared one returns `0`, which
  every directory-API dispatcher reads as success; the memory card's `+0x40` and `+0x4C`
  use a bare `jr $ra` that returns the caller's own `$v0`, which is never `0` there.
- An asynchronous **write ends with an info handshake** and a **read does not**, so only
  the write advances the control block's position for its final frame.
- **A refused handshake leaves the channel busy for good.** The store that sets the
  waiting code is past the branch, so it runs after the failure path has already cleared
  it, and nothing will ever complete a code with no request behind it.
- The asynchronous reallocation **retires the wrong sector**: it subtracts one from an
  index that already names the frame in flight, so it remaps the frame *before* the one
  the card refused and leaves the bad one mapped.
- **`A0(ACh)` is not `DIR-6`.** The asynchronous directory load frees every deleted file
  — its reachability pass seeds on live heads alone — so one of them leaves undelete
  nothing to find. It also ignores a bad checksum where the synchronous load fails.
- Both asynchronous transfers deliver a **second event whose class is the file
  descriptor number**, alongside the `0xF4000001` one everything else uses.
- **Neither of the GPU's two waits for `GPUSTAT`'s ready bit can fail.** `A0(4Eh)`'s has
  no counter at all -- the one it looks like it has is assigned in a branch delay slot on
  both paths, so the test after it always passes and the timeout report is unreachable --
  and `A0(46h)`'s reports once and then **keeps waiting**, its counter having wrapped. A
  GPU that never reports ready hangs the machine, silently on the `A0(4Eh)` path.
- **`A0(4Bh)` prints three unconditional lines** on every linked-list DMA, and two of its
  register writes sit in those `printf` calls' branch delay slots. Tracing that shipped.
- **`A0(4Bh)` zeroes the whole `DICR`**, which is one register for all seven DMA channels
  -- so a linked-list transfer disables the CD-ROM's DMA interrupt too. `A0(47h)`, doing a
  very similar job, does not touch it.
- **`A0(47h)`'s block count truncates**, so a DMA rectangle whose word count is not a
  multiple of sixteen moves less than it was asked to and reports nothing. `A0(46h)`, doing
  the same job by CPU, moves all of it. The two are not interchangeable.
- **Seven of the GPU's nine entry points have no return value**, and four of them leave a
  determined one behind: `A0(47h)` answers `GP0`'s own address, `A0(49h)` answers the
  sync's result, `A0(4Ah)` always answers `0`, and `A0(46h)` answers its advanced source
  pointer.
- **`A0(4Ch)` does not reset the GPU.** There is no `GP1(00)` in it, so the display mode,
  the drawing area and the display range all survive an abort.
- **The controller pad and the memory card share one chain node**, so `StopCard` stops
  reading pads and `StopPad` stops the card. Neither checks whether the other client is
  still running.
- **`StopPad` does not disable the pad** -- it removes the shared node and leaves
  `InitPad`'s enable flag set, so a later `StartCard` resumes polling a driver the caller
  believes it stopped. And it writes no return value at all.
- **`InitCard`'s argument is the pad's enable flag**, so `InitCard(1)` starts polling
  controllers into buffers `InitPad` has not recorded yet.
- `InitPad` records two buffer sizes and **nothing ever reads them**. The poll writes as
  many bytes as the attached device asks for, up to `2 + 32`, and compares against nothing.
- **A pad's poll spins without a bound on the port's status register** and gives up after
  81 polls only on the port's *interrupt*. Both spins are inside the VBLANK handler.
- `B0(16h)` cannot distinguish an absent controller from an idle one: buttons are
  active-low, so both read as `0xFFFF`, and the byte that does tell them apart is not
  exposed. It recognises **exactly two device identifiers** and leaves everything else --
  an analog pad in analog mode included -- looking absent.
- **`B0(15h)`'s "unknown type" diagnostic prints the wrong argument.** The format string
  has a `%d` and the call never sets it, so what is printed is the destination pointer and
  the type being refused is never shown.
- The **outgoing** byte stream a poll sends is one bit per byte: a non-zero byte sends
  `1`, and the values in the buffer never travel. Nothing published can set the pointer.

---

## 4. What verification covers, and what it misses

Five layers, none of which is complete:

| Layer | Covers | Blind to |
| --- | --- | --- |
| `src/link/bios.ld` assertions | ABI-fixed addresses, image size, section collisions | anything about contents |
| `tools/checkimage.py` | table contents, dispatcher encodings, pinned slots, ROM residency, `jmp_buf` and TCB save offsets, `rfe` placement, `ALIAS-4`'s three-way stub assignment and `SINF-2`'s identification block | anything that only exists at run time |
| `tests/` (host-native) | all portable logic | assembly, hardware registers, and the target-side init |
| `tools/runshell.py` (PS1e, headless, lockstep) | the one state Redux cannot present: **an empty drive**. Boots with no disc, requires the image to be executing inside the BIOS — ROM or the kernel it relocated into RAM — without having tried to load anything, then inserts a disc and requires the boot to carry on to the disc's own program | everything else; it is one path, not a suite |
| `tools/runimage.py` (PCSX-Redux, headless) | the boot path and the self-test's chain: `OpenTh`, a `syscall` round trip through `rfe`, a timer interrupt, its event delivery and its acknowledge, the device hooks, a B0 call made through the vector, the low-memory publications, a file opened, written and closed through a device on both dispatch paths, the serial console installed and opened on both standard descriptors, a whole CD-ROM command against a real drive, a file opened and read off an ISO 9660 disc, `exit`, both controller ports polled from the frame interrupt, and a GPU reset, status read and sync, twenty A0 library slots, the published aliases holding real code after the install and the RAM configuration block the cold path writes — **and then the boot itself**: `SYSTEM.CNF` read off the ISO and parsed, the kernel tables re-carved from the heap with its counts, `psxLoad` and `psxExec` running the disc's program to its own POST `0xAA` | anything the self-test does not exercise — every A-function, and every B/C function outside that chain; and any device transfer against hardware the emulator does not have |

### Known gaps

- **`THR-6`** — the TCB table's init value. Setting every status to `0` instead of
  `0x1000` still leaves the host tests and `checkimage` passing, but `runimage.py` now
  catches it: the self-test's first step is an `OpenTh`, and it posts `0xE0` then `0xEE`.
- **`src/kernel/*_table.cpp` and `*_shim.cpp`** — these write absolute low-memory
  addresses or touch hardware, so `tests/` does not build them. Partly covered now:
  whatever the self-test's chain touches is exercised, and a mistake there is caught.
  Verified twice, by inverting `psxStartRCnt`'s I_MASK store and by registering the
  default interrupt node before the timer nodes instead of after: both leave `checkimage`
  and every host test passing, and both fail only in `runimage.py`, at `0xE4` and `0xE5`.
- ~~**`DIR-14`'s timeout has no explanation.**~~ Closed, and it was two of ours stacked:
  `CHAIN-2a` put the transfer node in a chain the exception walk never visits, and
  `CARD-7d` -- the port start `StartCard` calls and this project never implemented -- left
  the baud rate at zero. Both were invisible to every layer below the emulator: the host
  stub for the chain table had the same four-byte stride as the bug, and no test can
  notice a routine that was never written. **The lesson is `DEV-2a`'s again: an open
  question deferred to a later group has to be picked up by that group.**
- **`src/kernel/rcnt_shim.cpp`** (`RCNT-10`). Every decision the five `B0` entry points
  make is host-tested, but the counter and I_MASK accesses are not — including the field
  offsets and the three-write order `SetRCnt` depends on.
- **The delivery wiring itself** (`DLV-8`). `psxDeliverEvent`'s walk is host-tested and
  `checkimage` pins its slot, but the three calls into it live in the two shims, and the
  cast that turns a descriptor's `func` into a call is in `event_table.cpp`. So "the
  verifier delivers before it acknowledges" and "a callback is actually reachable" are
  both unverified until something runs the image.
- **The CD-ROM file system's data paths** (`CDF-20a`). `psxAddCdRomDevice` and
  `psxCdFsOpenEvents` run on a CPU; `psxCdReadSectors`, `loadVolume`, the directory cache,
  the lookup and all six device entry points do not, and cannot until something can drive
  `psxCdFsInit` in bounded time. Two runs measured its `A0(95h)` loop at about 880 calls
  and at "not yet after eight minutes". The tools for the step exist —
  `tools/makeiso.py` builds a disc and `tools/runimage.py` mounts it — so what is missing
  is a way past the loop, not a way to test.
- ~~**The GPU's DMA transfer paths** (`GPU-10`).~~ Closed. `A0(47h)` and `A0(4Bh)` run in
  the self-test's step 20 now, and `GPU-3`'s unbounded wait turned out not to be the risk
  the entry assumed: on Redux both complete and both following syncs answer `0`. What the
  step nearly failed to prove is the transfer — the calls report nothing, wait for nothing,
  and the nine cannot read VRAM back, so it passed with channel 2's start bit cleared until
  `GPU-10a` made it read `MADR`. Of the nine, only `A0(4Ch)`'s abort now runs nowhere but
  `tests/`.
- **The published aliases are checked as table entries, not as calls** (`ALIAS-6`).
  Step 22 requires `A0(5Bh)`-`A0(6Fh)` to hold something that is neither stub after the
  install, and `checkimage` pins which function each one is; what no layer does is call
  one and compare its answer against the same call made through the device. Every one of
  the seventeen already runs on a CPU through its device table, so what is uncovered is
  the second publication and not the code — but a slot wired to the *wrong* real function
  would pass the run-time half.
- **`A0(B4h)` runs on no CPU** (`SINF-5`). Its fifteen arms are host-tested and its slot
  is pinned, and step 22 reads `[0x60]` directly rather than through index 5. The reason
  is §3's four bytes, not a judgement that the call does not matter: it is the first thing
  to add when the kernel has room again.
- **The DUART's register sequence** (`SIO-13a`) is driven against a fake part in `tests/`
  and against nothing else. `CDC-17` closed the CD-ROM's command interface and
  `CARD-7d` closed the controller port's —
  see `docs/emulator-harness.md` §5a for why, and read it before writing a self-test step
  that touches hardware.
- **The serial console's data paths** (`SIO-13a`). The self-test installs it and opens
  both descriptors on a CPU, so `A0(98h)`, the descriptor, `SIO-5`'s and `SIO-6`'s whole
  register sequence and `FILE-8`'s dispatch into a real entry point are all exercised.
  `read`, `write`, `receive` and `transmit` are not, and cannot be: the emulator maps the
  DUART's window as plain memory (`docs/emulator-harness.md` §5a), so the status register
  reads back the clock select and every poll takes the overrun path. Those four are
  verified against `tests/`'s fake part alone.
- ~~**Region-crossing jumps.**~~ Closed: `SYS-11c` decodes every `j`/`jal` and requires it
  to stay in its region. Worth remembering as the shape of the problem, though — fifteen
  broken calls passed the link script, `checkimage` and the host tests, and an emulator
  found them in four seconds.
- ~~**The program loader's `psxExec`** (`LOAD-8`)~~. Closed by the boot tail's
  acceptance: `psxLoad` and `psxExec` now run on every `runimage.py` boot — the disc's
  program posting `0xAA` is `psxExec`'s `$sp`/`$gp` swap and its jump through the header
  working. `psxLoadExec` alone stays uncovered: it does not return (`LOAD-6d`).
- **The boot tail's warm path** (`TAIL-17`). `A0(A0h)` runs on no CPU — a self-test step
  cannot re-boot the machine it is testing, and the acceptance program would loop if it
  warm-booted. SetConf/GetConf/SetMem are host-testable in logic only; their slots are
  pinned, and their table wiring is the same `SELF-9`-shaped gap as `KMEM-8`'s. The
  cold tail's failure arm is negative-tested: a `SYSTEM.CNF` naming a missing boot file
  ends the trace at `0x0F`, which `runimage.py` names.
- ~~**The self-test build is not the shipping configuration, and the two differ.**~~
  Half closed: `tools/runshell.py` gates the `-DPSX_SELF_TEST=OFF` build on every run, so
  the configuration that hid TAIL-5's cold-drive wedge is no longer covered by nothing.
  What stays true is why the two builds differ — the self-test leaves the drive
  initialised, and its CD step pins the harness disc's `SYSTEM.CNF` byte-for-byte, so a
  real disc still **requires** the OFF build.
- **The kernel allocator and the Shift-JIS font** (`KMEM-8`, `FONT-6`). Both are pure
  computation with no hardware, so `tests/` covers their logic completely; what is not
  covered is their table wiring and their reachability through the vectors, which is the
  gap `SELF-9` closed for the A-function library and could close for these.
- ~~**Everything past POST `0x04`.**~~ Closed, and thoroughly: the self-test now runs
  twenty-two steps to POST `0xF9`, and §4's table lists what each of them reaches. What is
  left unexercised on a CPU is the four entries above and every A-function outside
  `SELF-9`'s twenty — the CD-ROM and memory card A0 slots in particular, which have their
  own rows here.

---

## 5. Next steps

**The milestone landed.** The boot tail (`docs/spec/46-boot-tail.md`) shipped with its
acceptance: `tools/runimage.py` boots a PS-EXE off `tools/makeiso.py`'s disc and the
trace ends at that program's own POST `0xAA`. The image now does the job `README.md`'s
first sentence promises. What follows is what remains, ordered by value.

Nothing here is half-done. Any of them can be started cold.

### 5.1 Boot a real thing — done, and it found two bugs on the way

**A commercial title boots.** Tales of Phantasia (SLPS-01770, CUE+BIN) on a
`-DPSX_SELF_TEST=OFF` build: its `SYSTEM.CNF` parsed (`EVENT = 16` hex — twenty-two
descriptors, so the configurable tables earned their keep on the first real input),
its 490 KB executable loaded off the disc, and its own libraries came up — `ResetGraph`
and `CD_init` printed through our `putchar`, the pads polled, the memory card read.
Headless, so how far the game gets past library init is unestablished; watching it
with a display is the natural follow-up.

Two things only a real run could teach, both fixed and both in TAIL-5's revision:
the `"cdrom"` device's init hook is a stub, so nothing before the tail arms the drive
at all — and `A0(54h)` called whole never converges on a cold drive in this emulator,
so the tail assembles it from parts (the self-test's step 17 shape). **Every earlier
acceptance run had silently inherited a drive the self-test had already initialised**
— the `PSX_SELF_TEST=OFF` configuration had never been booted, and it is the
configuration a real disc needs, because the self-test's CD step asserts the harness
disc's `SYSTEM.CNF` byte-for-byte. §4's blind-spot list gains that entry.

### 5.1a The kernel patch surface — landed

**Ace Combat 2 (SLPS-00830) used to crash the shipping build at its pad init, and the
cause was a class, not a bug.** Titles on the `Ver 3.0` outdated pad driver write
machine code into kernel RAM at fixed offsets from the addresses our own tables
publish — `B0(5Bh)` and `C0(06h)` — and call other offsets directly.
`docs/analysis/62-kernel-pad-patches.md` has the whole mechanism measured (including
the part the reference itself plays: it patches its own exception handler at
`E + 0x70` on the `B0(15h)` path); `docs/spec/47-kernel-patch-surface.md` is the
contract, `PATCH-1..10`; and the implementation shipped: the exception entry is now
byte-for-byte the image the patches write, the pad driver's game-visible sites live
in `src/kernel/pad_patch_surface.S` at `.org`-pinned offsets, and `psxSetupPad`
installs the hook games read back. `bios.ld` asserts every anchor distance,
`checkimage` verifies every site's bytes and shapes, and `tools/runtitle.py` is the
title gate: **SLPS-00830 boots through its pad init — kernel patches applied, detour
taken — to the same steady state as the retail run**, and SLPS-01770 still boots.

Two lessons worth their cost. The detour window is entered through a game's `jalr`,
so nothing after it may trust `$ra` — a `jr $ra` placed there loops on the spot, and
finding that took GDB-stub snapshots because every Lua-breakpoint harness throttled
the run into uselessness (`62` §7 has the tooling notes). And the reference's
TCB-restore fast exit went unread and *stays* unread: our deliver path acknowledges
and returns through the ordinary exception exit instead, which is correct by
construction and retires the `SR`/`rfe` open point unless a per-interrupt receive
engine is ever needed (`PATCH-5`).

### 5.1b The boot shell's slot — landed

**The image no longer hangs on an empty drive, and the fix was an ordering the reference
has always had.** `docs/analysis/63-shell-disc-probe.md` establishes it by measurement
rather than disassembly — the shell blob is off limits, but what it asks the drive is not
— and what it asks is: one `Init`, then `Getstat`/`GetID` for as long as the drive is
empty. So the reference's `CdInit` never meets an empty drive, and `waitForDrive`'s
unbounded wait is safe where it sits. Ours had removed the shell and kept the ordering.

`docs/spec/48-boot-shell.md` is the contract, `SHELL-1..8`, and the implementation shipped:
`psxBootShell` polls `GetID` at POST 7 until a disc answers, `psxCdAsyncGetId` is the
issuer the reference never needed (its shell is a separate program — which is also the
answer to CDC-15's "who reaches the `0x1A` arms"), and the file system's five events are
opened once, by the shell, instead of twice. `tools/runshell.py` is the new gate and
`tools/makeiso.py --raw` feeds it a disc PS1e will mount.

Two lessons, one of them a repeat. **`A0(95h)`'s own retry is not a retry the caller may
add to** — the first draft armed the drive with `while (InitDriver() == 0) {}` and went
sixteen `Init`s deep without converging, which is TAIL-5's lesson arriving a second time
(`SHELL-6a`). And **a spec's failure arm can be wrong in a way no gate can see**: TAIL-5
said an empty drive ends at POST `0x0F`, and it never did, because Redux mounts a disc on
every run and the case could not be reached (`TAIL-5a`).

### 5.1c The boot screen — landed

**The machine says what it is while it waits.** Three lines at 256x240 — the project, the
ROM version, and the commit the image was built from — drawn once before the shell starts
polling, because a machine holding at POST 7 with a blank display cannot be told from one
that has died. `docs/spec/49-boot-screen.md` is the contract, `SCR-1..9`.

Nothing in it is a reproduction: the reference's screen is artwork. What is borrowed is a
display init and a framebuffer clear, both out of code the reference never executes, and
`docs/analysis/64` had to be written first because the clear was the unread half of it —
`0xBFC00778`, four `GP0(28)` quads deliberately one pixel oversize, because the rasteriser
excludes the far edges. That reading also found a **second** display init at `0xBFC006C8`
in 640x240 interlaced, so `56` §8's is one of two rather than the region's.

**`GPU-10` is half closed.** The image had never driven a GPU transfer path on a CPU; the
CPU one and `A0(4Ah)`'s word loop now run on every boot, and only the two DMA paths are
left. `GPU-3`'s unbounded wait made this "risky", and the risk was measured away rather
than argued away: a throwaway build was put through Redux before the specification was
written, and the trace was unchanged — which is also the recipe for the DMA half.

(The DMA half landed on 2026-08-30 — see §5.1e.)
**`FONT-6` is closed too**, for free — the glyph lookup goes through the `B0` vector on
every boot, which is the wiring §5.3 called nearly free.

**The screen draws `FONT-3a`'s ink box, not the whole cell** (`SCR-6a`): the glyphs are
12x13 inside a 16x15 cell, the margin is blank in every one of them, and drawing it would
put four dead pixels between every pair of letters. Nothing is scaled — a line is
twenty-one glyphs because the glyphs are that size. Three lines of 16-pixel capitals filled
the field like a warning banner, which is what this replaced.

Two things it does not do, both recorded in `49`: there is **no half-width font**, so text
is full-width capitals (`docs/analysis/60` §6's unread 1620 bytes are the obvious source for
one, and the M+ package ships a 6x13 set under the same licence); and the screen is drawn
once and never updated, so it says nothing about *what* it is waiting for.

### 5.1d The published aliases and `A0(B4h)` — landed

Two groups, out of one question: what does the reference actually put in the slots this
project leaves on a stub? `docs/analysis/65` and `docs/analysis/66` answer it, and
`docs/spec/50` and `docs/spec/51` are what landed.

**The headline is a correction.** "Every real function in all three tables is
implemented" was false. Twenty-one A0 slots held device entry points already written here
and never published, `C0(13h)` held a routine `C0(12h)` already calls, and `A0(B4h)` had
never been read at all. The survey that produced the old sentence looked for *missing*
functions and did not look at what the tables held.

What that cost was small — nineteen table entries, one three-instruction function and one
fifteen-way dispatch — and what it bought is the reason to record it: **a table is not a
list of things to implement, it is a list of things to account for.**

Three things fell out worth carrying forward:

- **`ALIAS-4`.** `SYS-6`'s "-1 beats a crash" was right about slots that crash and had
  been applied to fifty-one that do not. Ours answer `0` there now, as the reference does.
  Nothing observed the difference, which is exactly why it survived.
- **`SINF-2`.** `docs/analysis/01` called `0xBFC00100` an ASCII block hardware does not
  read. Hardware does not; `A0(B4h)` does, so it is an interface — two words and two
  strings at fixed offsets, and ours now has the same shape.
- **`SINF-4`.** The cold boot never wrote `[0x60]`, the RAM size `TAIL-14` says shipped
  software reads. Reading one slot turned up a boot omission that had nothing to do with
  it.

Left open by both: `A0(6Fh)`'s owner, `A0(B4h)`'s eleven constants, `C0(09h)`'s contract
and `0xBFC0C1F4`. All four are in Open questions.

### 5.1e The GPU's DMA transfer paths — landed

`A0(47h)` and `A0(4Bh)`, the last two of the nine that had never run on a CPU, are the
self-test's step 20 now. Nothing about the driver changed; what landed is the step, and
three things worth carrying forward came out of writing it.

**The measurement was cheap and the risk was not where the note said.** `GPU-3`'s two waits
have no bound, so the entry that deferred this called it "risky" — a wrong guess about the
emulator's `GPUSTAT` would hang rather than fail. A throwaway build through `runimage.py`
settled it in one build: both transfers complete and both following syncs answer `0`.

**A call that returns proves nothing about a transfer that ran** (`GPU-10a`). Neither path
reports its result, neither waits for the channel, and the nine publish no way to read VRAM
back — so the step passed with `psxGpuSendDma`'s start bit cleared, which is a driver that
moves nothing. It reads channel 2's `MADR` instead: past the block for a block transfer,
`0x00FFFFFF` for a list, and unmoved for a channel that never started. The negative test
exists because the first version of the step failed it.

**The step lives in ROM** (`SELF-10`). The gated build's `__persist_end` was four bytes
below `TAIL-9`'s heap, so there was no room in the kernel for a step of any size; moving
the whole of step 20 into `src/boot/gpu_self_test.cpp` freed 160 bytes rather than spending
any. That needed a third way across the ROM boundary — `jalr` through a `volatile` pointer,
`SELF-10a` — which is deliberately narrow: `-DPSX_SELF_TEST=OFF` compiles the file, the
pointer and the crossing away.

**`GPU-7b`'s DICR zeroing is survivable, measured.** The list path clears every channel's
DMA interrupt enable on its way past, the CD-ROM's included. The boot tail still reaches
`0xAA` after the step, because `CDC-13`'s `psxCdStartDma` sets the enable again on every
transfer. Nothing in the boot depends on one surviving a GPU list.

### 5.2 `strtok` — landed

`A0(23h)`, deferred since the string library because nobody had established what the
reference's version does. `docs/analysis/67` establishes it, and the answer is worth
recording plainly: **it is not a variant of C's `strtok`, it is a broken one.** With a
one-character delimiter set it destroys the first character of every token after the
first, so `strtok("a,b,c", ",")` yields `"a"` and then nothing usable; with a
multi-character set it never collapses a run of delimiters; it has no
skip-leading-delimiters step at all; and after the last token its saved position lands one
*past* the terminator, so a further call tokenises whatever follows the copy. Both defects
are reproduced (`STR-9a`) — `STR-8`'s argument, one function along, and nothing in the
reference image calls `A0(23h)` for the correction to help.

Three things came out of it worth carrying forward:

- **The reading was cheap; the measuring was cheaper than trusting the reading.** The
  disassembly's second loop is subtle enough to be misread, so the behaviour was measured
  on a retail image instead: a small PS-EXE side-loaded with Redux's `-loadexe`, calling
  `A0(23h)` through the `0xA0` vector and posting results to the boot status register. No
  licensed disc is needed for that, which is what makes it a half-hour rather than a day.
  `docs/analysis/67` §3 is the recipe.
- **MIPS-I's load delay slot cost two runs.** `.set noreorder` means the assembler inserts
  no `nop`, so the instruction after an `lb` sees the *old* register, and Redux's
  interpreter models it faithfully. Every byte in the first two dumps came out one position
  late and looked like an off-by-one in the BIOS. Anyone writing another probe should
  read that paragraph first.
- **The buffer is 256 bytes and the saved position sits directly above it** (`STR-9b`).
  Ours reproduces the *layout*, not the addresses, so an over-long input corrupts the
  saved position first exactly as the reference's does. What it corrupts beyond that is
  this project's kernel and is deliberately not reproduced.
- **It did not fit.** 260 bytes of kernel `.bss`, in both configurations, against a gated
  build that had 164 spare — the link script refused it, which is `TAIL-9`'s assert
  earning its place a second time. The room came from `g_libHeap`, the self-test's private
  heap, which was 512 bytes for no stated reason against a step that never has more than
  36 bytes allocated at once; it is 128 now. **The gated build is the binding constraint
  on this project and will stay so**: `__persist_end` is `0xDF4C`, so 180 bytes are left,
  and the next lever is `SELF-10`'s — move another self-test step into ROM. The shipping
  build has about 10 KB spare and is not the problem.

It closes "Deferred by choice" down to one entry, and the tables to `strtod`/`atof`
alone.

### 5.3 Verification gaps that are now reachable

The layers are in §4, and two of its gaps are cheap now:

- ~~**`psxExec` has never run on a CPU** (`LOAD-8`)~~. Closed for free by the boot
  tail's acceptance, which `Exec`s the disc's program on every run.
- ~~**The font is host-tested only** (`FONT-6`).~~ Closed by the boot screen: `B0(51h)` is
  called through the vector for every glyph on every boot. (`KMEM-8`'s half of this entry
  closed itself: the boot tail carves the kernel tables through `C0(08h)` and `B0(00h)` on
  every boot, so the allocator's vector wiring now runs.)
- ~~**The GPU's two transfer paths** (`GPU-10`) are the interesting one and the risky
  one.~~ Closed, in two halves and by the same recipe both times: a throwaway build put
  through `runimage.py` before anything was specified. The boot screen took `A0(46h)`'s CPU
  path and `A0(4Ah)`'s word loop; step 20 took `A0(47h)` and `A0(4Bh)`. The risk this entry
  named — `GPU-3`'s unbounded wait — never materialised. The one that did was quieter:
  a DMA call that returns proves nothing about a DMA that ran (`GPU-10a`).

**`SIO-13a` is still blocked** and will stay blocked: the emulator maps the DUART's window
as plain memory, so the serial console's data paths cannot run anywhere but `tests/`.

### 5.4 `strtod` and `atof` — a group of their own

`A0(32h)` and `A0(0Bh)`. They need software floating point, which is why they were
deferred and why they are last: the work is a floating-point library rather than a BIOS
group, and nothing else in the image depends on them.

### 5.5 Reading, without implementing

The Open questions list below is the backlog. Several are answerable with an hour of
disassembly and would close entries rather than open them:

- ~~**`0xBFC00778`**, the only unread part of the GPU's unreachable display init.~~
  Closed by `docs/analysis/64`: it clears the whole framebuffer with four `GP0(28)` quads,
  through a rectangle fill at `0xBFC00800` that is the image's only one. Reading it turned
  up a **second** display init at `0xBFC006C8` as well — 640x240 interlaced, ending in a
  dark green fill — so `56` §8's sequence is one of two and not the region's.
- **The 1620 bytes after the Shift-JIS kanji block** (`docs/analysis/60` §6), which look
  like a half-width font that no published slot reaches.
- **`0x2114`**, the two-byte copy `B0(53h)` opens with.
- **`malloc`'s helper at `0xBFC01B80`** and **`realloc`'s at `0xBFC01C8C`**, both carried
  since the heap group.
- **`0xBFC0C1F4`**, the bare `jr $ra` the memory card declines its `+0x40` and `+0x4C`
  with. Unlike the shared do-nothing it does not set `$v0` at all, and no A0 number
  publishes it (`docs/analysis/65` §8).

### Deferred by choice

- `strtod` / `atof` (`A0(32h)`, `A0(0Bh)`) — needs software floating point, a group of its
  own.

### Open questions

Each is recorded at its site too.

- **What `A0(6Fh)` is for** (`ALIAS-2`). Three instructions — clear a file control block's
  `error` and return `0` — so the behaviour is certain. It is in the memory card's region
  and takes the card's argument type, but it is in no device's operation table and nothing
  in the image calls it.
- **`A0(B4h)`'s eleven constants** at `0xBFC0E600`, and index `1`'s `3` (`SINF-3a`).
  Identical in every image that has the function, read by nothing in any of them.
- **`[0x64]` and `[0x68]`** (`SINF-4`). Written by the reference's cold path and now by
  ours; read by nothing analysed.
- **`C0(09h)`'s contract** (`ALIAS-5`). The reference points it at the kernel image's
  first instruction, which is the relocator's entry and not a function with a signature.
  It stays on the stub because there is nothing to implement, not because it is deferred.

- The character classification table's `0x80`-`0xFE` half. Identical across all three
  reference images, but the flag combinations are self-contradictory. We classify them as
  zero (`CVT-2a`).
- `malloc`'s helper at `0xBFC01B80` — its return convention contradicts itself between call
  sites.
- `realloc`'s in-place helper at `0xBFC01C8C` — not read.
- Why the GTE `EPC` fixup exists (`EXC-4`). The behaviour is certain; the stated reason is
  an inference.
- `TCB + 0x04`. `OpenTh` writes `0x1000`; nothing analysed reads it.
- Event descriptor reserved words `+0x14`/`+0x18`. Narrowed, not closed: every function in
  the event group is now read, and none addresses either word (`DLV-6`). Why the
  descriptor is `0x1C` bytes rather than `0x14` is unestablished.
- Event class `0xF0000010`'s name. Narrowed, not closed: its only producer is the routine
  at kernel `0x1AF8` that delivers it and then calls `A0(40h)`, which does not return
  (`docs/analysis/51` §2c). Whatever it means, its one producer treats it as terminal.
- Why the card's file system delivers on `0xF4000001` when its own transport delivers on
  `0xF0000011` (`DIR-4d`), and why the two asynchronous transfers deliver a second event
  on a class that is a file descriptor number (`AOP-4c`). Both behaviours are certain;
  both readings of them are inferences.
- ~~File control block word `+0x24`.~~ Closed: it is the file's directory entry index,
  written by the memory card's `open` (`DIR-9d`). `+0x20` is closed — it is the file's size in bytes,
  written by the memory card's `open` (`docs/analysis/38`). `+0x04` is closed twice over: it is the
  unit number the filename's device prefix carried, and `SIO-5a` is the first thing to
  read it back.
- Device flag bit `0x01`, set on both tty descriptors and on neither of `cdrom`/`bu`.
- ~~Device entry points `+0x2C` through `+0x44`, and `+0x4C`.~~ Closed: they are the
  directory API, one `B0` slot each (`DAPI-1`). ~~What `+0x40` is *for*~~ is closed too:
  the `"cdrom"` device populates it, and it is **`chdir`** (`docs/analysis/49` §12).
  `+0x4C` is still open — both devices that populate anything decline it.
- **Device flag bit `0x04`**, set by the `"cdrom"` device and by nothing else, and read by
  nothing.
- **What `B0(15h)`'s return value of `2` counts.** Nothing in the image reads it.
- **Why `A0(4Bh)` clears `DICR` and `A0(47h)` does not.** Both certain, neither explained.
- ~~**`0xBFC00778`**, called only from the GPU display init that nothing reaches.~~
  Closed: a full-framebuffer clear (`docs/analysis/64` §2). What is unread in that region
  now is **`0xBFC03900`**, which `0xBFC006C8`'s caller runs before the init.
- **`0xBFC0DD00`'s second copy of the `GP0`/`GP1` pointer pair.** Read by nothing found.
- ~~**Who sizes the kernel heap** `B0(00h)` carves from, and what `[0x7464]` is.~~
  Closed twice over: the ROM boot sizes it — `C0(08h)(0xA000E000, 0x2000)` on every
  boot (`docs/analysis/61` §7) — and `[0x7464]` is the heap's total size
  (`docs/analysis/59`).
- ~~**`B0(3Dh)`**, whose ROM thunk sits with `open`, `close` and `read`.~~ Closed: it is
  ROM `printf`'s character sink (`docs/analysis/61` §10).
- **The pad's second per-port table** (`0x74E0`/`0x74E4`) and the word at `0x74A0`. Both
  written, neither read (`docs/analysis/54` §3, §7c).
- **Why the pad's outgoing stream is one bit per byte** (`docs/analysis/54` §7b). The
  mechanism is certain; what a device does with it is not established here.
- **CD-ROM event specs `0x10` and `0x40`.** The file system opens and enables five events
  and tests only three of them. Both unread ones belong to paths it never takes — a single
  DMA finishing, and a sector the driver has not moved — so "they exist for software" is a
  reading and not an established fact (`docs/analysis/49` §9, §14).
- **The word at `0xA00091DC`**, immediately below the CD's directory cache. `A0(A4h)`
  returns it for every name it cannot find, so it is observable, and nothing in the
  subsystem writes it.
- What `ioctl`'s `0x6601` control-block flag bit is for. `0x6602` is closed: it asks a
  polled driver to service its hardware (`SIO-8a`), which is what keeps one channel
  drained while a reader blocks on another.
- ~~The kernel variable at `0x8644`.~~ Closed: it is the memory card's find mode
  (`DIR-10`), which `C0(1Ah)` sets, `C0(1Dh)` reads and `C0(12h)` clears (`STD-4`).
  `0x8910` is `putchar`'s column (`CHR-2`), `0x890C` is the flow-control kill switch
  (`RING-7`), and `0x7480` is the control block `firstfile` allocates once and never
  releases (`DAPI-3`) — `C0(12h)` is the only thing that gives it back.
- Device flag bit `0x01` — set on both tty descriptors, clear on `cdrom` and `bu`.
  "Character device" is the obvious guess and stays one; nothing reads it.
- ~~`A0(A1h)`, the system error the reference's boot ends in.~~ Closed
  (`docs/analysis/48` §1): its A0 table entry is the four-instruction thunk that calls
  `A0(A1h)`, so calling it loops forever. `A0(3Ah)` (`HEAP-9`), `A0(9Ah)` and `A0(9Bh)`
  are the same shape, which makes it a family rather than a one-off. Every diagnostic in
  the CD-ROM's file system therefore hangs the machine.
- What `open`'s `mode` bit `0x01` means. Bit `0x02` is closed — the serial console's
  `write` requires it (`SIO-7c`) — and bit `0x04` is its non-blocking flag (`SIO-7b`).
  Nothing anywhere tests `0x01`, which is what `stdin` is opened with. The **high sixteen
  bits are a block count** on the memory card, and `0x0200` and `0x8000` are its create
  and skip-the-directory-read bits (`DIR-9`), so `mode` is not only bits — but `0x01`
  itself is untouched by any of that. (One entry, not the two this list carried.)
- `ctype` flag bit `0x80`. `putchar` tests it and no table entry sets it, so it is inert
  wherever it is read.
- `0xBFC02CC0`, taken to be `memchr` from `printf`'s use of it; not disassembled.
  (`0xBFC03494` is closed: it is `A0(1Bh)` `strlen` by the dumped table,
  `docs/analysis/61`.)
- Whether `open`'s `mode` bits mean anything beyond "non-zero marks the block in use".
- `0x6AE0`, `0x6AF0` and `0x2FC8` — the diagnostic path the full-table message and
  `lseek`'s bad-`whence` message both use. Needed before `FD-5a` can be closed.
- ~~The word at `0x8908`, immediately after the file table, which `B0(38h)` loads.~~
  Closed: it is the console selector `C0(12h)` stores, and `B0(38h)` is the reader it was
  stored for (`CON-6b`, `STD-3`). Being right after the table is a coincidence of layout.
- What `SetRCnt`'s three `mode` argument bits mean. The mapping onto the counter's mode
  register is exact and tested (`RCNT-4a`); what the resulting hardware bits do is not
  established here.

---

## 6. Clean-room status

`docs/clean-room-policy.md` is the authority, and it says plainly that the
analyst/implementer separation is **not** enforced: the same contributor reads the
disassembly and writes the code. So this is specification-driven reverse engineering, not a
clean room, and must not be described as one until the roles are split.

Reference images live in `assets/`, which is gitignored. No original strings, artwork or
branding are reproduced.
