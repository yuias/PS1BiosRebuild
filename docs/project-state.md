# Project State and Working Method

Read this first when picking the project up. It records where the implementation stands,
how the work is done, what the verification does and does not cover, and what is next.

`README.md` is the front door for building. [`docs/emulator-harness.md`](emulator-harness.md)
is the front door for running. This is the working document.

> **Where the work is right now:** between groups. **Every real function in every table is
> implemented**, and §5's list is down to what was deferred by choice. The self-test now
> runs twenty-one steps and reaches POST `0xF8`. The **GPU**
> landed before it, which was the last of §5 item 4 — the SPU and the DMA turned out to have no surface to implement. The tree
> is clean and all four verification layers pass: `cmake --build build`, `ctest --test-dir
> build-tests` (29/29) and `tools/runimage.py build/bios.bin`. The tree is clean and all four verification layers pass —
> `cmake --build build`, `ctest --test-dir build-tests` (25/25) and `tools/runimage.py
> build/bios.bin`, which now reaches POST `0xF6` through nineteen self-test steps.

---

## 1. Where it stands

| Table | Implemented | Total |
| --- | --- | --- |
| A0 | 100 | 192 |
| B0 | 68 | 94 |
| C0 | 22 | 30 |

`tools/checkimage.py` reports the count; `git log --oneline` shows the order things landed.

### Working

- **Boot**: reset stub, memory controller, cache init, kernel relocation, POST codes.
- **The self-test** (`docs/spec/18-boot-self-test.md`): the image proves, on a CPU, that
  `OpenTh` allocates, a `syscall` is dispatched and returns through `rfe`, an event arms,
  a root counter starts, and a timer interrupt delivers its event and is acknowledged.
  `tools/runimage.py` turns that into a pass/fail gate in under a second.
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

### Not working

- **Drivers for most of the non-timer sources.** `C0(0Ch)` reports them all as events. The
  GPU is off this list -- `A0(46h)`-`A0(4Eh)` configure it and drive DMA channel 2 -- and
  so are:
  the controller port (`I_STAT` bit 7), which the memory card transport and the pad's
  poll both claim and drive, and the CD-ROM (bit 2), which its own driver claims for
  itself.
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
| `0x000000A0`/`B0`/`C0` | syscall trampolines, 16 bytes each |
| `0x00000100` | exception chain table pointer (4 chains, 8 bytes each) |
| `0x00000108` | process control block pointer; its first word is the running TCB |
| `0x00000110`/`0x114` | TCB table base / size **in bytes** |
| `0x00000120`/`0x124` | event descriptor table base / size **in bytes** |
| `0x00000140`/`0x144` | file control block table base / size **in bytes** |
| `0x00000150`/`0x154` | device table base / size **in bytes** |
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
- **`C0(08h)` is never called by anything in the image**, so the kernel heap is never
  initialised and `B0(00h)` refuses forever. Two heaps in one machine, and the kernel uses
  neither its own nor the other for anything.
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

Four layers, none of which is complete:

| Layer | Covers | Blind to |
| --- | --- | --- |
| `src/link/bios.ld` assertions | ABI-fixed addresses, image size, section collisions | anything about contents |
| `tools/checkimage.py` | table contents, dispatcher encodings, pinned slots, ROM residency, `jmp_buf` and TCB save offsets, `rfe` placement | anything that only exists at run time |
| `tests/` (host-native) | all portable logic | assembly, hardware registers, and the target-side init |
| `tools/runimage.py` (PCSX-Redux, headless) | the boot path and the self-test's chain: `OpenTh`, a `syscall` round trip through `rfe`, a timer interrupt, its event delivery and its acknowledge, the device hooks, a B0 call made through the vector, the low-memory publications, a file opened, written and closed through a device on both dispatch paths, the serial console installed and opened on both standard descriptors, a whole CD-ROM command against a real drive, a file opened and read off an ISO 9660 disc, `exit`, both controller ports polled from the frame interrupt, and a GPU reset, status read and sync, and twenty A0 library slots | anything the self-test does not exercise — every A-function, and every B/C function outside that chain; and any device transfer against hardware the emulator does not have |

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
- **The GPU's two transfer paths** (`GPU-10`). The self-test reaches `A0(48h)`, `A0(4Dh)`,
  `A0(4Eh)` and `A0(49h)` on a CPU, which is the whole of the first sync path. Neither
  `A0(46h)` nor `A0(47h)` nor `A0(4Bh)` runs there, deliberately: all three end in
  `GPU-3`'s unbounded wait, so a wrong guess about the emulator's `GPUSTAT` is a hang and
  not a failing step. They are verified against `tests/`'s fake part alone.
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
- **Everything past POST `0x04`.** The image now runs, but only that far, so every
  requirement below the boot path is still verified by static analysis and host tests
  alone. The intended first milestone remains: POST reaches `0x06`, `OpenTh` succeeds, a
  `syscall` returns, a timer tick is acknowledged, and an event opened on
  `0xF2000000`/spec `2` sees that tick — reachable in one sequence via `OpenEvent`,
  `EnableEvent`, `SetRCnt`, `StartRCnt`, `WaitEvent`.

---

## 5. Next steps, in order

1. ~~**The CD-ROM, group 3 — the `"cdrom"` file system.**~~ Landed. The analysis is in
   two documents:

   - `docs/analysis/48-cdrom-file-system.md` — the device's `open`, `close` and `read`,
     `A0(A6h)`, the init's five events, and the fact that the disc is ordinary ISO 9660
     (LBA `0x10`, `"CD001"`).
   - `docs/analysis/49-cdrom-directory.md` — the ten published slots and the device record,
     `loadVolume` in full, the path table and the directory cache, `lookup`'s path walk and
     wildcard, `A0(A4h)`, `A0(A5h)`, `firstfile`/`nextfile`, `+0x40` as `chdir`, and the
     init's two callers. It **corrects four claims in `48`**, all marked in place.

   **Done.** `docs/spec/39-cdrom-file-system.md` specifies both halves as one group,
   `src/boot/cdrom_fs.cpp` implements them behind ten pinned slots, and the self-test
   reads `SYSTEM.CNF` off a disc in the emulator.

   One thing group 2 left for it that group 3 does **not** answer: **spec `0x100`**, which
   the driver undelivers before every command, and which the file system neither opens nor
   tests. There is no group left to ask.

2. ~~**`gets` and the rest of stdio.**~~ Landed (`docs/analysis/50-gets-exit-and-the-init.md`,
   `docs/spec/40-gets-and-exit.md`). There is no `sprintf` and no `sscanf` in the image,
   and the `A0(00h)`-`A0(09h)` aliases hold the shared stub in ROM -- `SYS-7`'s adjuster
   is all there is to them.

3. ~~**The controller pad**, `B0(12h)`-`B0(16h)`.~~ Landed. Three analysis documents
   (`docs/analysis/52-pad-survey.md`, `53-pad-driver.md`, `54-pad-second-driver.md`) and
   `docs/spec/41-controller-pad.md`. `src/lib/pad.cpp` implements the five slots and
   `src/lib/port_node.cpp` holds the node they share with the memory card.

   Three things it settled that outlive it:

   - **`0x74C0` was `_new_card`'s flag all along** (`PAD-3a`). `CARD-7d` left the port
     reset's clear out on the strength of `docs/analysis/33`'s second note about the word,
     which contradicted its own first note four paragraphs earlier. Fixed here.
   - **`InitCard`'s argument is the pad's enable flag** (`PAD-4d`), which `CARD-6` had
     recorded as a card variable with no reader. `psxCardPadFlag` is gone.
   - **`0x74E0`/`0x74E4` and `0x74A0` are written and never read**, and the helper that
     writes the first pair is unpublished — so `53` §3a's null dereference is not a corner
     case but what every `readPad` call on an unmodified image does (`54` §3, §7c).

   What the group did **not** answer is in `docs/analysis/54` §8: what `B0(15h)`'s return
   value of `2` counts, what the second per-port table is for, and why the outgoing stream
   is one bit per byte.

   ### The rest of the B0 table

   `B0(00h)`/`B0(01h)` (kernel `malloc`/`free`) and `B0(51h)`/`B0(53h)` (Shift-JIS font
   address helpers) are the only real functions left in it; the other thirteen gaps are
   `docs/analysis/51`'s reserved stubs and are pinned to the unimplemented stub by
   `checkimage`'s `STUB-1`.

4. ~~**Drivers for the sources `C0(0Ch)` still only reports** — DMA, GPU, SPU.~~ Closed,
   and two of the three closed by measurement rather than by code
   (`docs/analysis/55-gpu-survey.md` §1):

   - **The SPU has no surface in the image.** Not a group, not deferred — absent.
   - **The DMA has no API of its own.** Only channels 2 and 3 are ever touched, each by
     the driver at the other end. Channel 3 is the CD-ROM's and landed with it; channel 2
     is the GPU's and landed here.
   - **The GPU was a group of slots after all**, and it is implemented:
     `docs/analysis/56-gpu-driver.md`, `docs/spec/42-gpu.md`, `src/boot/gpu.cpp`.

   What it leaves for whoever picks it up next is in `docs/analysis/56` §9 and the open
   questions below — and one deliberate omission: **neither transfer path is driven from
   the self-test** (`GPU-10`). Both end in `GPU-3`'s unbounded wait, so a wrong guess about
   the emulator's `GPUSTAT` would be a hang rather than a failing step. That is a step of
   its own.

5. ~~**The program loader** — `A0(41h)`, `A0(42h)`, `A0(43h)`, `A0(51h)`.~~ Landed:
   `docs/analysis/58-program-loader.md`, `docs/spec/43-program-loader.md`,
   `src/boot/loader.cpp` and `src/boot/exec.S`. It **corrects `55` §2a**, which called two
   of these the critical sections from a recalled name rather than from the code.

   Two things it left on the record: **`psxLoadExec` never returns**, so nothing in this
   project may call it and `tests/` cannot cover it (`LOAD-8`); and the whole PS-EXE header
   layout is now written down, `d_addr`/`d_size` included — which nothing reads.

6. ~~**The kernel's own allocator** — `B0(00h)`, `B0(01h)`.~~ Landed, and it is **three
   slots**: `C0(08h)` is the init `57` §4 missed. `docs/analysis/59-kernel-allocator.md`,
   `docs/spec/44-kernel-allocator.md`, `src/lib/kernel_heap.cpp`.

   Worth carrying forward: **bit 0 of a block tag means free, not in use**, which reads
   the allocator's first comparison backwards if taken the obvious way; and **nothing in
   the image calls any of the three**, so on an unmodified BIOS the kernel heap is never
   initialised and `B0(00h)` answers `0` forever.

7. ~~**The Shift-JIS font** — `B0(51h)`, `B0(53h)`.~~ Landed.
   `docs/analysis/60-shift-jis-font.md`, `docs/spec/45-shift-jis-font.md`,
   `src/lib/font.cpp`, `tools/makefont.py`.

   **The clean-room problem was real and is solved by generating a font rather than
   copying one.** The reference's glyphs are artwork; ours are built at build time from
   `third_party/fonts/milkjf_k16.bdf`, whose licence chain — milkjf by permission of its
   author, its kanji from Shinonome — is recorded in `licenses/README.md` with both texts.
   `FONT-3a` states the one modification: sixteen rows squeezed into fifteen, losslessly
   for 82% of glyphs and by at most six pixels for the rest.

   The other thing worth carrying forward is `FONT-2a`: **the kanji anchors sit above the
   codes they serve**, so the offset is negative for 31 of every 94 kanji. A reimplementation
   that expands each bucket forward produces a table that is shifted rather than obviously
   broken, and `tools/makefont.py` and `tests/` both check the map is dense to catch it.

8. ~~**Exercise the rest of the A-functions from the self-test.**~~ Landed as step 21
   (`SELF-9`): twenty A0 slots across memory, string, conversion, heap, sorting and
   random, all through the vector. `InitHeap` gives the heap the only region anything ever
   gives it, and `qsort` then allocates from it and calls back into kernel-resident code
   through a register.

   **It found a latent bug in every vector call in the tree** (`SELF-9a`). The helpers
   declared the argument registers `"r"` rather than `"+r"`, so the compiler could believe
   a value it left in `$a0` survived a call that destroys it. Step 21's `memchr` read the
   wrong buffer because of it, and an unrelated statement inserted between two calls made
   the symptom vanish — which is how it was identified rather than papered over. All of
   them are corrected.

   `setjmp`/`longjmp` cannot join this step: they save the *caller's* frame, so a helper
   would save the helper's. `JMP-6` covers their layout from the built image instead.

### Deferred by choice

- `strtod` / `atof` (`A0(32h)`, `A0(0Bh)`) — needs software floating point, a group of its
  own.
- `strtok` (`A0(23h)`) — the reference copies its input into a fixed kernel buffer instead
  of tokenising in place; the buffer's size and overflow behaviour are unestablished, so a
  standard implementation would be observably wrong.

### Open questions

Each is recorded at its site too.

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
- **`0xBFC00778`**, called only from the GPU display init that nothing reaches
  (`docs/analysis/56` §8), and unread.
- **`0xBFC0DD00`'s second copy of the `GP0`/`GP1` pointer pair.** Read by nothing found.
- **Who sizes the kernel heap** `B0(00h)` carves from, and what `[0x7464]` is
  (`docs/analysis/57` §4).
- **`B0(3Dh)`**, whose ROM thunk sits with `open`, `close` and `read` and which none of the
  loader's four functions calls (`docs/analysis/57` §7).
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
- `0xBFC02CC0` and `0xBFC03494`, taken to be `memchr` and `strlen` from `printf`'s use of
  them; neither was disassembled.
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
