# The Emulator Harness

How to actually execute a built image, what it needs, and what the first run found.

Until 2026-07-30 nothing had ever run the image; verification was `src/link/bios.ld`
assertions, `tools/checkimage.py` and the host tests in `tests/`. This document exists
because that gap closed, and because it closed by finding a defect all three layers were
blind to (§4).

---

## 1. Verdict: WSL is enough

**PCSX-Redux runs headless under WSL with no display server involved.** Verified by
unsetting `DISPLAY` and `WAYLAND_DISPLAY` and running anyway.

`-cli` (equivalently `-no-ui`) selects the emulator's text UI instead of the ImGui one, so
no OpenGL context is created and WSLg, `/dev/dri` and GPU passthrough are all irrelevant.
Everything the harness needs is available in that mode: the GDB server, Lua scripting,
`-stdout` logging, and the emulator's own BIOS trace.

A native Windows session is **not** required. It is worth having only if you want the
graphical debugger — the memory/disassembly/breakpoint windows — which is a real
convenience for a stubborn bug but is not on the critical path.

### When the README's advice does not apply

`README.md` suggests building under WSL and reaching the image from Windows at
`\\wsl.localhost\<distro>\...`. That indirection is only needed when the working tree
lives inside the WSL file system. If it instead lives on a Windows drive that WSL mounts
under `/mnt/<letter>/`, both views are the same bytes and no UNC path is involved: a
Windows-side emulator loads `<drive>:\...\build\bios.bin` directly from a WSL build, with
no copying.

Confirm the two views really are one file with `stat -c '%d %i'` on the WSL path — same
device, same inode as any other mount of it — and `cmd.exe /c dir <drive>:\...\bios.bin`
from inside WSL.

---

## 2. Setup

### Under WSL

```sh
curl -L -o redux.zip https://distrib.app/pub/org/pcsx-redux/project/dev-linux-x64/latest
unzip redux.zip                     # -> PCSX-Redux-HEAD-x86_64.AppImage
chmod +x PCSX-Redux-HEAD-x86_64.AppImage
./PCSX-Redux-HEAD-x86_64.AppImage -version
```

### Where to put it

`tools/runimage.py` looks for `--emulator`, then `$PCSX_REDUX`, then a `pcsx-redux` on
`$PATH`. Taking the third route costs one command and means no absolute path is ever
written down — not in a shell profile, not in a document, not in this repository:

```sh
install -m 755 PCSX-Redux-HEAD-x86_64.AppImage ~/.local/bin/pcsx-redux
```

`~/.local/bin` is on `$PATH` in most default shell profiles. Anywhere else on `$PATH`
works as long as the file is named `pcsx-redux`.

The emulator is deliberately **not** a build dependency and **not** in the repository —
it is 84 MB and the harness must work without it. If it goes missing, `runimage.py` says
so and names this section; re-running the download above restores it.

The AppImage runs directly — this distro has FUSE. If a future image or distro does not,
`./PCSX-Redux-HEAD-x86_64.AppImage --appimage-extract` unpacks it to `squashfs-root/` and
`./squashfs-root/AppRun` behaves identically. Both were tried here and both work.

Nothing else needs installing. In particular there is no dependency on a display, a GPU,
or WSLg.

### On Windows, if you want the GUI debugger

| Download | Link |
| --- | --- |
| GUI build | <https://distrib.app/pub/org/pcsx-redux/project/dev-win-x64> |
| CLI-only build | <https://distrib.app/pub/org/pcsx-redux/project/dev-win-cli-x64> |

Both are zips, no installer. The CLI build is the same emulator without the graphical
front end, and is the one to use if the Windows session is only there to run the harness.

Nothing else is required for the harness itself — no MSVC, no Windows SDK, and no MIPS
toolchain, since the image is built under WSL. Optional extras:

- **A MIPS-capable GDB**, only if you want source-level stepping rather than the
  emulator's own debugger. The upstream project ships `mips.ps1`
  (<https://bit.ly/mips-ps1>), which installs a MIPS toolchain including `gdb`:
  `mips install 16.1.0`. Under WSL the equivalent is the `gdb-multiarch` package — note
  that a distribution image may ship **no** `gdb` at all, only `lldb`.
- **The full LLVM/CMake/Ninja set**, only if you also want to *build* on Windows.
  `README.md` §"Building on Windows" already covers that, and it remains optional.

---

## 3. Running the image

```sh
PCSX-Redux-HEAD-x86_64.AppImage \
    -cli -stdout -interpreter \
    -bios build/bios.bin \
    -run < /dev/null
```

Flags that matter, all read out of `src/main/main.cc` upstream rather than from
documentation:

| Flag | Effect |
| --- | --- |
| `-cli`, `-no-ui` | text UI instead of ImGui; **no GL context** |
| `-bios <path>` | load this image |
| `-run` | start executing rather than sitting paused |
| `-interpreter` / `-dynarec` | choose the CPU core; the interpreter traces better |
| `-stdout` | log to stdout |
| `-logfile <path>` | log to a file |
| `-gdb`, `-gdb-port <n>` | enable the GDB server |
| `-dofile <a.lua>` | run a Lua file before the main loop; repeatable |
| `-exec "<lua>"` | run a Lua string before the main loop; repeatable |

`PCSX.quit(code)` from Lua exits the emulator with that status, which is what makes an
automated pass/fail harness possible: `-dofile` a script that installs a breakpoint or
polls memory, then quits with 0 or 1. The upstream repo's own `tests/pcsxrunner/` is
built this way and is the model to copy.

Redirecting stdin from `/dev/null` keeps the text UI from waiting on input.

### Reading the output

PCSX-Redux prints every write to the POST register as `BIOS Trace1: 0xNN`, which lines up
directly with `BOOT-12`'s codes. That is the cheapest possible progress indicator and it
worked immediately.

---

## 4. What the first run found

```
Loaded BIOS: .../build/bios.bin
Unknown bios loaded (b976f733)
BIOS Trace1: 0x01
BIOS Trace1: 0x02
BIOS Trace1: 0x03
BIOS Trace1: 0x04
32-bit read from unknown address: 0fc004a0
Encountered reserved opcode from 0x0fc004a0, firing an exception
First chance exception: ReservedInstruction from 0x0fc004a0
```

POST reaches `0x04`, the boot path jumps into the relocated kernel, and the kernel's first
call into ROM lands on nothing.

### The defect: `jal` cannot leave its 256 MB region

`0x0FC004A0` is the emulator's masked report of `0xAFC004A0`. The intended target was
`0xBFC004A0` — `postCode`, in ROM.

MIPS `j`/`jal` encode a 26-bit word target and take the top four bits of the address from
the **current PC**. The relocated kernel runs at `0x00000500` (kuseg — `SYS-1`) and
during boot is entered through its uncached alias at `0xA0000500`. Either way the top
nibble is not `0xB`, so every `jal` from kernel code to a ROM address is silently
retargeted into a region that holds nothing.

The linker did not object; it wrapped the target and carried on.

**And it goes both ways.** `PSX_ROM_TEXT` is applied per *function*, so the
anonymous-namespace helpers of ROM-resident groups were never marked and landed in
`.kernel` alongside the B/C code. Their ROM-resident callers then `jal` at them across the
same boundary. Decoding the built image finds **fifteen** broken calls, eight out of the
kernel and seven into it:

| Direction | Caller | Sites | Callee | Lands on |
| --- | --- | --- | --- | --- |
| kernel → ROM | `installExceptionVectors` | 1 | `flushCache` | `0x0FC004B4` |
| kernel → ROM | `kernelInit`, `halt` | 3 | `postCode` | `0x0FC004A0` |
| kernel → ROM | `scan` (`convert.cpp`) | 1 | `psxTodigit` | `0x0FC00E5C` |
| kernel → ROM | `swapElements` (`sort.cpp`) | 3 | `psxMemcpy` | `0x0FC0067C` |
| ROM → kernel | `psxStrtol`, `psxStrtoul`, `psxAtoi`, `psxAtob` | 4 | `scan` | `0xB00015E0` |
| ROM → kernel | `psxMalloc`, `psxRealloc` | 2 | `coalesceForward` | `0xB0001780` |
| ROM → kernel | `psxQsort` | 1 | `sortRange` | `0xB00017E0` |

**Eleven of the fifteen are one root cause**: `scan`, `coalesceForward`, `sortRange` and
`swapElements` are `namespace {}` helpers of A-functions, sitting in the wrong section.
Move them to ROM with the functions they belong to and eleven sites resolve themselves —
including the four kernel→ROM ones, because those helpers are the callers.

The remaining four are genuine kernel→ROM calls and need an answer of their own.

Reproduce by decoding the instruction words — **do not trust `llvm-objdump`'s printed
target**, which does not apply the PC's high nibble and so shows these as plausible
addresses:

```sh
python3 - <<'EOF'
import sys, subprocess, re, pathlib, bisect, struct
sys.path.insert(0, 'tools'); import checkimage as ci
syms = ci.readSymbols(pathlib.Path('build/bios.elf'))
items = sorted((v, k) for k, v in syms.items()); addrs = [a for a, _ in items]
owner = lambda a: items[bisect.bisect_right(addrs, a) - 1][1]
ROMTEXT = (0xbfc00150, 0xbfc01788); KERNEL = (0x500, 0x24f8)     # from --section-headers
inCode = lambda a: ROMTEXT[0] <= a < ROMTEXT[1] or KERNEL[0] <= a < KERNEL[1]
out = subprocess.run([ci.toolPath("llvm-objdump"), '-d', 'build/bios.elf'],
                     capture_output=True, text=True).stdout
pat = re.compile(r'^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2} ){4})')
for line in out.splitlines():
    m = pat.match(line)
    if not m: continue
    pc = int(m.group(1), 16)
    if not inCode(pc): continue
    w = struct.unpack('<I', bytes(int(b, 16) for b in m.group(2).split()))[0]
    if (w >> 26) not in (2, 3): continue                          # j, jal
    tgt = (pc & 0xF0000000) | ((w & 0x03FFFFFF) << 2)
    if not inCode(tgt):
        print(f"{pc:#010x} -> {tgt:#010x}   {owner(pc)}")
EOF
```

One false positive to handle when this becomes a real check: `.kernel` mixes code and
data, so the character classification table decodes as a bogus `j`. Skip symbols whose
ELF type is `OBJECT`.

### This is architectural, not a typo

The rule it breaks is "kernel code must not call ROM code with a direct jump", and the
reference obeys it — `docs/analysis/15-syscall-handler.md` records the cross-vector thunk
at `0x6A80` (`addiu $t2, $zero, 0xa0` / `jr $t2` / `addiu $t1, $zero, 0x40`), which exists
precisely because the kernel cannot reach `A0(40h)` any other way.

### The chosen approach

No general thunk is needed. The fifteen sites fall into three groups, each with its own
right answer:

1. **The eleven misplaced-helper sites — fix the section, not the call.** The per-function
   `PSX_ROM_TEXT` marker cannot cover `namespace {}` helpers or compiler-generated code,
   and forgetting one is silent. Declare ROM residency **per translation unit** instead,
   with a guarded `#pragma clang section text=".text.rom"`. The split is already clean per
   file: `convert`, `ctype`, `heap`, `mem`, `random`, `sort`, `string` export only
   A-functions; `event`, `exception_chain`, `interrupt`, `rcnt`, `syscall`, `thread`
   export only B/C-functions. No file mixes the two.
2. **`flushCache` — call it through `A0(44h)`.** It must stay in ROM and run uncached
   (`SYS-10`), so it cannot move. But the A0 vector at `0x000000A0` is in kuseg, a `jal`
   reaches it from the kernel, and `trampolineA0` already crosses into ROM correctly with
   `lui`/`addiu`/`jr`. This is what the ABI is for, and what the reference does.
3. **`postCode` — duplicate it into the kernel.** Four instructions storing a byte to
   `0x1F802041`, with no residency requirement and no table slot. A kernel-side copy is
   cheaper and clearer than routing it anywhere.

Do the check first, before any of the three, so the failure has a name and a regression
test: **no `j`/`jal` in a code section may have a target outside its own region.** The
scan above is the check; it needs a requirement ID and a home in `tools/checkimage.py`.

Expect the section move to shift `.kernel`'s contents. The B0/C0 tables are at ABI-fixed
addresses inside it and `src/link/bios.ld` asserts on sizes, so re-run `checkimage` and
watch for the link script's own assertions rather than assuming the move is neutral.

---

## 5. Outcome

All fifteen are fixed and the check is in place as `SYS-11c`. The same command now prints:

```
BIOS Trace1: 0x01      memory controller ready
BIOS Trace1: 0x02      cache ready
BIOS Trace1: 0x03      kernel relocated
BIOS Trace1: 0x04      syscall vectors ready
BIOS Trace1: 0x05      kernel entered
BIOS Trace1: 0x06      exception vectors ready
BIOS Trace1: 0xff      deliberate halt -- kernelInit ran to its end
```

`0xFF` is `PSX_POST_HALTED`, the end of the implemented boot path, and **not** `0xFE`
(`PSX_POST_UNHANDLED_EXCEPTION`), so nothing faulted on the way. Thread and event tables
initialised, exception vectors installed, syscall and interrupt nodes registered, the A0
table adjusted.

## 5a. What the emulator does with peripherals it does not have

Worth knowing before writing any driver against it, and measured rather than assumed:
**the Expansion 2 window behaves as plain memory.** A byte written to `0x1F802021` reads
back from `0x1F802021`.

That is fine for `0x1F802041`, the POST register, which is write-only anyway. It is not
fine for a device whose registers are a read/write pair at one address — which the
SCN2681 the serial console drives is throughout. Once `setBaud` has written the clock
select, the *status* register at the same address reads back `0xBB`, which has both the
receiver-ready and the overrun bits set, and the driver takes its error paths on every
poll (`SIO-13a`).

Before any writes, the whole window reads as `0x00`. So a driver that only ever reads a
status register would see "nothing is ready" and behave; one that configures first will
see its own configuration coming back at it.

The practical rule for **that window**: a self-test step may **install and open** a device
on hardware that is not there, and must not transfer through one.

### 5a-i. A disc is mounted for every run

`tools/runimage.py` builds one with `tools/makeiso.py` and passes it as `-iso`, so the
drive has media. The image is generated rather than checked in: it is the smallest ISO 9660
a BIOS can read — a primary volume descriptor at LBA `0x10`, a terminator, a type-L path
table, one directory and one file — and generating it keeps the layout visible next to
`docs/analysis/49-cdrom-directory.md`, which describes the same structures.

### 5a-ii. `A0(95h)` and a caller that loops on it do not converge here

`CDC-4c` measured the `Init` command completing about **240000** iterations of a
four-instruction spin after it is issued, while `A0(95h)` polls **30000**. So `A0(95h)`
almost always reports failure on a drive that is working.

The reference's CD file-system init (`CDF-16`) loops on it until it answers non-zero, and
each call **re-issues `Init` and clears every pending cause on the way in**. The two periods
nearly phase-lock, and whether a completion is ever seen depends on where in the next call's
cycle it lands — an offset that barely moves. Measured with that loop in a self-test step:
one run escaped after about **880** calls, another had not escaped after **eight minutes**.

**Do not write a self-test step that calls `A0(54h)` or `A0(71h)`.** `CDF-20a`'s step
assembles that function out of its parts instead and bounds the one wait that matters with
`CDC-4c`'s rule — the first command the driver *accepts* is the first proof the `Init`
completed. With that, the whole run is about thirty seconds.

### 5a-iii. A sector delivered by DMA is not in the cache

`A0(7Eh)` moves a sector by DMA, which writes RAM and leaves the cache holding whatever was
there before — and the kernel zeroing `.bss` is enough to put those lines there. **Read any
buffer the drive filled through the `0xA000xxxx` alias.** The reference never has to think
about it: every buffer address in its CD file system is a kseg1 one already. `CDF-19a` is
ours, and it cost a debugging session to find, because a cached read returns plausible
zeroes rather than failing.

### 5b. Two peripherals that *are* emulated, contrary to what this project assumed

`PROTO-10`, `DIR-14` and `CDI-11` all said or implied that the emulator has neither a
controller port nor a CD-ROM. Measured, by a throwaway self-test step that posted the
registers as POST codes, both are wrong.

**The CD-ROM controller at `0x1F801800` is a real part here.** Identical with a disc
attached and without one:

| Read | Value | What it means |
| --- | --- | --- |
| `0x1F801800` | `0x18` | parameter FIFO empty and writable, index `0` — an idle controller |
| `0x1F801800` after writing `1` | `0x19` | the index field is honoured |
| `0x1F801803`, index `1` | `0xE0` | the flag register's three always-set bits |
| `0x1F801801`, index `1` | `0x00` | the response FIFO is empty |

A plain-memory window would have read back `0x01` from the index and `0x00` from the rest.
It does not: the status bits are synthesised, so this is the drive and not a hole in the
address map.

**A disc image loads.** `-iso <file.cue>` in `-cli` mode accepts a hand-built
`MODE2/2352` CUE+BIN and reports the track:

```
Loaded CD Image: .../probe.cue[+cue].
Track 01 (DATA) - Start 00:02:00, Length 00:00:16
```

**The controller/memory-card port at `0x1F801040` responds too.** `SIO0_STAT` reads `0x05`
idle — transmitter ready and done, which plain memory would have read as `0x00` — and
after selecting a card with control `0x1003` and sending `0x81` it reads `0x07`, with a
byte waiting in the receive FIFO. That byte is `0xFF`, which is what the first byte of the
sequence returns on real hardware too.

**And the drive answers a command.** Measured the same way, by a throwaway step that
issued `Init` (`0Ah`) by hand with interrupts masked and counted a four-instruction spin
until `I_STAT` bit 2:

| Cause | Iterations after the command | Flag register |
| --- | --- | --- |
| `INT3`, the acknowledge | under `0x100` | `0xE3` |
| `INT2`, the completion | about `0x3AE00` — roughly 240000 | `0xE2` |
| — | `1 << 22` and nothing more | `0xE0` |

So a whole command completes, in two interrupts, exactly as
`docs/analysis/47-cdrom-state-functions.md` describes them. The gap between the two is the
point: **`A0(95h)`'s own poll gives up after 30000 iterations**, which is an order of
magnitude short of the second interrupt, so the reference's init reports failure on a drive
that is working. `CDC-4c` records it and `CDC-17`'s self-test step is shaped around it.

**The memory card completes a whole transaction too**, which `DIR-14` had said it could
not. It could not because of `CARD-7d`: nothing started the port, so `SIO_BAUD` was zero
and no byte was ever clocked out. With that fixed, a `_card_read` of frame 0 reports the
card as new, and after `psxNewCard` acknowledges it the same read runs all 140 protocol
steps and returns the frame -- `4D 43 ...`, a formatted card's `"MC"`.

`tools/runimage.py` therefore passes **`-memcard1`** pointing into its own scratch
directory. Two reasons: `DIR-9`'s directory load writes to the card, so a run must not
touch the user's own, and a fresh card per run is what makes step 15 reproducible.

What this does **not** establish, and what the next self-test step to touch either has to
find out:

- ~~whether a whole memory-card transaction completes.~~ Closed above: it does, and what
  stopped it was ours (`CARD-7d`, and `CHAIN-2a` under it).
- whether the CD's interrupt arrives at all, which needs a command issued — group 2 of
  `docs/analysis/43-cdrom-survey.md`.

So the CD-ROM is the first device in this project whose register sequence can be checked
against something other than `tests/`' own fake, and the memory card may be the second.

### 5c. DMA channel 2 runs, and `MADR` is what says so

The GPU's two DMA paths (`GPU-10`) ran nowhere but `tests/` for a long time on the grounds
that `psxGpuSync`'s wait for `GPUSTAT` bit `0x04000000` has no bound, so a wrong guess
about the emulator's status register would be a hang instead of a failing step. It is not:
a block transfer of sixteen words through `A0(47h)` and a one-node list through `A0(4Bh)`
both complete here, and the `A0(4Eh)` after each answers `0`.

**A returning call is not evidence of a transfer, and this is where that was learnt.**
Neither path reports a result, neither waits for the channel, and the nine A-functions
publish no VRAM read — so a step built only out of them passes against a driver whose
`CHCR` never sets the start bit. What discriminates is channel 2's `MADR`, read back after
the sync:

| After | `MADR` reads |
| --- | --- |
| a block transfer of one 16-word block from `src` | `src + 64` |
| a linked list ending in `0x00FFFFFF` | `0x00FFFFFF` |
| a channel that was never started | the address it was given |

`BCR` reads back with its block *count* consumed and its block *size* intact (`0x00000010`
for one block of sixteen). `CHCR`'s start bit reads clear once the transfer is done — and
reads clear just the same if it was never set, which is why `CHCR` is not the register to
ask.

One trap on the way in: `psxGpuSendDma` computes `BCR`'s count by dividing the word count
by sixteen, so a rectangle smaller than sixteen words asks for **zero** blocks, which a DMA
channel reads as its maximum rather than as nothing. A probe rectangle has to be an exact
multiple of a block or it measures that arithmetic instead of the path.

## 6. The gate

`tools/runimage.py` boots the image and checks the whole POST trace, including the
self-test's (`docs/spec/18-boot-self-test.md`). It is the third verification gate, after
the link script and `checkimage.py`.

```sh
PCSX_REDUX=~/PCSX-Redux-HEAD-x86_64.AppImage python3 tools/runimage.py build/bios.bin
```

```
  0x01  memory controller ready
  ...
  0xe5  a timer interrupt delivered its event and was acknowledged
  0xe6  self-test passed
  0xff  deliberate halt
runimage: the image boots and its self-test passes
```

Under a second, and exit status is the answer.

Two things about the emulator shape this tool, and both cost an afternoon to rediscover:

- **The image ends by spinning, on purpose**, so the emulator never exits by itself. The
  run has to be stopped once a terminal POST code appears.
- **Its stdout is fully buffered when it is not a terminal.** A pipe stays completely
  empty for the whole run — 15 seconds of reading returned zero bytes — so streaming
  stdout does not work. `-logfile` is written promptly and is what `runimage.py` polls.
  (`-stdout` plus `SIGTERM` also works, because the flush happens on a graceful exit, but
  it means waiting a fixed time on every success.)

### It earns its place

Verified by inverting `psxStartRCnt`'s I_MASK store — a one-character change in
`src/kernel/rcnt_shim.cpp`, which `tests/` does not build:

| Gate | Result |
| --- | --- |
| `src/link/bios.ld` | passes |
| `tools/checkimage.py` | passes |
| `tests/` (11 suites) | all pass |
| `tools/runimage.py` | **fails**, reaching `0xE4` then `0xEE` |

Building with `-DPSX_SELF_TEST=OFF` is caught too, as a trace that is missing its middle.

## 6a. The second emulator, and the gate only it can host

Redux mounts a disc on every run (§5a-i), so **no Redux gate can ever reach a boot with an
empty drive** — and that is the state the boot shell (`docs/spec/48-boot-shell.md`) exists
for. PS1e can present it, so `tools/runshell.py` is the fourth gate.

PS1e is a separate project, and like Redux it is deliberately not a build dependency.
Point at it with `--emulator` or `$PS1E`; `psxctl`, its control client, is looked for
beside it.

```sh
PS1E=~/PS1e/target/release/ps1e python3 tools/runshell.py build-nost/bios.bin
```

```
  no disc: waiting in the BIOS at 0xbfc067f8, still running
  disc in:  booted, and its program is running at 0x80010014
runshell: the image waits for a disc and boots the one it is given
```

Three things about it are worth knowing before writing another step against it.

- **It runs headless in lockstep.** `--headless --control-port N` starts a machine that
  advances only when a `run` command says so, so every observation is repeatable rather
  than timing-dependent. That is a different discipline from Redux's Lua breakpoints and a
  much easier one: `state`, `peek`, `tty`, `frame` and `disc open`/`disc close` are all
  side-effect-free at a known cycle count.
- **Under WSL it can be the Windows build, through interop.** A Linux build needs
  `libasound2-dev` (via `cpal`) and therefore root; running `ps1e.exe` needs neither.
  Two consequences, both of which cost a run to find: file arguments have to go through
  `wslpath -w`, and **the control port cannot be reached from WSL at all** — the
  emulator's `127.0.0.1` is Windows'. `runshell.py` polls with `psxctl.exe` instead of a
  socket of its own for exactly that reason. Environment variables need `WSLENV` to cross,
  which is what makes `RUST_LOG=psx_core::cdrom=debug WSLENV=RUST_LOG` the way to get a
  command trace out of the drive.
- **It models the drive's own sector, not the file system's.** A 2048-byte image will not
  mount; `tools/makeiso.py --raw` wraps the harness disc in 2352-byte Mode 2 Form 1 frames
  for it.

### It earns its place too

Verified the same way §6's was — by running it against the commit before the shell landed:

| Gate | Pre-shell image |
| --- | --- |
| `src/link/bios.ld` | passes |
| `tools/checkimage.py` | passes |
| `tests/` | all pass |
| `tools/runimage.py` | passes — a disc is mounted, so the shell has nothing to wait for |
| `tools/runshell.py` | **fails**: the disc goes in and nothing happens |

Note which half of `runshell.py` catches it. Its first phase — no disc, is the machine
alive and still inside the BIOS — **passes on the broken image**, because a hang in the
file system's unbounded wait is executing instructions just as busily as a wait is. Only
inserting the disc tells them apart.

### The first phase asks for the BIOS, not for ROM

It asked for ROM until a change to the boot screen — which moved ROM code by twenty bytes
and touched nothing else — failed it. Nothing was wrong with the image: **the shell's wait
calls `TestEvent` through the `B0` vector on every iteration**, so a sample can land in the
relocated kernel at a low RAM address, and which of the two it catches depends on nothing
but where the cycle count falls. A lockstep emulator makes a run repeatable; it does not
make the *phase* of a sample meaningful.

`inBios()` therefore masks the pc to its physical address and accepts the kernel's low RAM
as well as ROM — which is what the phase was always asking, since a loaded program runs
from `0x80010000` up. The check that a program has not started is unweakened; the check
that a *particular* BIOS routine is running was never there to lose.

## 7. What to do next

The self-test covers its own chain and nothing else. Every A-function — strings, memory,
conversion, the heap, sorting — has still never run on a CPU: the host tests cover their
logic, but not their ROM residency, their calling convention, or their table wiring. A
self-test step that calls a handful of them through the A0 vector would close that
cheaply, and is the obvious next addition.

Do not let `checkimage.py` coverage rot as the emulator grows: it runs in a second, needs
no download, and catches things — including the region-crossing jumps above — before
anything has to boot.
