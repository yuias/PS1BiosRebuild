# PS1BiosRebuild

A reimplementation of the PlayStation (PSX) BIOS, written from a specification
derived by analysing retail ROM images. The target is a 512 KiB image that an
emulator accepts in place of a retail BIOS.

Status: **124 of 192 A0, 68 of 94 B0 and 23 of 30 C0 slots hold a function**, which is
every real function in all three tables bar two. `tools/checkimage.py` prints the
count on every build, and what the other slots hold is decided by what the reference has
there (`docs/spec/50-published-aliases.md`):

| | A0 | B0 | C0 |
| --- | --- | --- | --- |
| a function | 124 | 68 | 23 |
| the reference's own do-nothing, reproduced | 46 | — | 5 |
| a stub returning `-1` | 22 | 26 | 2 |

The stubs are the reference's twenty-three reserved slots, which hang when called
(`docs/analysis/51-published-stubs.md`), its twenty-four null ones, which jump to address
zero, `C0(09h)`, whose contract is unestablished, and two functions deferred by choice
(`strtod`/`atof`).

That covers the boot path, syscall dispatch, exceptions, interrupts, events, threads,
root counters, the C library, `printf`, the file system and device table, the dummy and
serial consoles, the memory card (transport, directory, file I/O and the asynchronous
API), the CD-ROM (interrupts, commands and its ISO 9660 file system), the controller
pad, the GPU entry points, the program loader, the kernel's own allocator and the
Shift-JIS font — the last over a freely-licensed font of our own, since the reference's
glyphs are artwork the clean-room policy forbids reproducing.

**The image does the job the first paragraph promises: it boots software — a
commercial title included.** The boot reads `SYSTEM.CNF` off the disc, sizes the
kernel's tables from it, loads the boot file and runs it
(`docs/spec/46-boot-tail.md`). `tools/runimage.py` proves it in seconds: a
twenty-two-step boot self-test drives threads, syscalls, events, timers, file I/O, a
real memory card read, a real CD-ROM command, a file read off an ISO 9660 disc,
controller polling and the GPU to POST `0xF9`, and the boot then loads a PS-EXE off a
generated disc image and runs it to that program's own POST code. Tales of Phantasia
(SLPS-01770) boots through the same path to its own library init, and Ace Combat 2
(SLPS-00830) — whose libraries patch the kernel in RAM at run time, the hard
compatibility case (`docs/spec/47-kernel-patch-surface.md`) — boots through its pad
init to steady state; `tools/runtitle.py` gates both. See "Booting a disc" below for
the configuration that needs.

With no disc in the drive the boot no longer hangs: it holds at POST `7`, polling with
`GetID` until a disc is there, and carries on when one arrives
(`docs/spec/48-boot-shell.md`). On a display it says what it is while it waits — three
lines at 256x240 carrying the project, the ROM version and the commit the image was
built from (`docs/spec/49-boot-screen.md`).

## Requirements

| Tool | Version used |
| --- | --- |
| clang / LLVM | 22 (`clang-22`, `ld.lld-22`, `llvm-objcopy-22`) |
| CMake | 3.28+ |
| Ninja | any |
| Python | 3.11+ (required by the build, not just by the analysis tooling) |

LLVM 22 is not a hard floor, but the MIPS-I backend is marked experimental and
its behaviour around load-delay-slot scheduling has changed between releases, so
pinning a known-good version is worthwhile.

The build calls Python for three of its steps — `tools/makefont.py` builds the
Shift-JIS font, `tools/makestamp.py` stamps the commit into the image, and
`tools/checkimage.py` checks the result — so the interpreter is a hard requirement, not
an optional extra.

If `ninja` is missing:

```sh
sudo apt install ninja-build
```

## Build

```sh
cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mipsel-psx.cmake
cmake --build build
```

Produces `build/bios.bin`, exactly 524288 bytes.

`cmake --build build --target dist` packs that image with `LICENSE` and everything under
`licenses/` into `build/ps1bios-rebuild-<version>-<githash>.zip`. The hash is the one the
boot screen shows, with a trailing `+` when the tree is dirty. For a release, run it in
the `PSX_SELF_TEST=OFF` build described under "Booting a disc".

The build enforces the specifications, so a change that breaks one fails the
build rather than producing a subtly wrong ROM:

- `src/link/bios.ld` asserts the ABI-fixed addresses — reset stub size, kernel
  base, jump table locations, A0 table extent, version banner placement.
- `tools/checkimage.py` runs post-build and checks what the link script cannot
  see: table contents (no null slots), dispatcher instruction encodings, which
  function occupies each pinned syscall slot, ROM-residency where it matters, and
  the `jmp_buf` layout decoded straight out of the image.

## Tests

Parts of the BIOS are pure functions with no hardware access. Those are built and
run natively, so they do not have to wait for an emulator:

```sh
cmake -B build-tests tests -G Ninja
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

This is a separate CMake project because the main one is configured with a
toolchain file that cross-compiles for mipsel; a single configure cannot produce
both a ROM image and a host executable. The shared sources under `src/lib/` build
in both, with `<psx/rom_section.hpp>` collapsing to a no-op off-target.

`src/lib/setjmp.S` is the exception: it is assembly, so the host cannot build it.
Groups like that are verified statically by `tools/checkimage.py`.

To actually execute a built image, see [`docs/emulator-harness.md`](docs/emulator-harness.md).
PCSX-Redux runs it headless — no display, no GPU, and WSL is enough:

```sh
PCSX_REDUX=~/PCSX-Redux-HEAD-x86_64.AppImage python3 tools/runimage.py build/bios.bin
```

That boots the image and checks its POST trace, including the twenty-two-step boot
self-test ([`docs/spec/18-boot-self-test.md`](docs/spec/18-boot-self-test.md)) that
exercises syscalls, interrupts, events, file I/O and real device transfers — none of
which the host tests can reach.

One path is invisible to PCSX-Redux, which always has a disc mounted: the empty drive
the boot has to wait on. A second emulator, PS1e, can present it, so that gate runs
there instead, over the shipping build described under "Booting a disc" below:

```sh
PS1E=~/PS1e/target/release/ps1e python3 tools/runshell.py build-nost/bios.bin
```

It starts the machine with no disc and requires the image to wait rather than hang, then
inserts one and requires the boot to carry on into it. Neither emulator is a build
dependency; [`docs/emulator-harness.md`](docs/emulator-harness.md) covers both.

## Booting a disc

The default build is the **gated** configuration: its self-test runs before the boot
and asserts the harness disc's content — the `SYSTEM.CNF` on `tools/makeiso.py`'s ISO,
byte for byte — so it fails (POST `0xEE`) against any other disc by design. To boot a
real disc image, build the **shipping** configuration into its own directory:

```sh
cmake -B build-nost -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mipsel-psx.cmake \
      -DPSX_SELF_TEST=OFF
cmake --build build-nost
```

and hand it to the emulator with the disc (CUE+BIN or ISO, PCSX-Redux takes either):

```sh
pcsx-redux -cli -logfile boot.log -interpreter \
    -iso game.cue -bios build-nost/bios.bin -run
```

`-logfile` is where to watch: the boot's own diagnostics (`tail:`, `cnf:`) and the
game's early library prints all arrive through the kernel's `putchar`. Drop `-cli` on
a machine with a display to see the game itself. Keep both directories — `build` is
what `runimage.py` gates and `build-nost` is what `runshell.py` and `runtitle.py` do,
and the two configurations genuinely differ (the self-test leaves the CD drive
initialised, which once hid a cold-boot bug; `docs/project-state.md` §4 has the
record).

## Building on Windows

The toolchain file probes for both versioned (`clang-22`, Debian/Ubuntu) and
unversioned (`clang`, official installers) LLVM binaries, so the same configure
command works on Windows. Pin a version with `-DPSX_LLVM_SUFFIX=-22` when several
are installed.

```powershell
winget install LLVM.LLVM Kitware.CMake Ninja-build.Ninja Python.Python.3.13
# then, with the LLVM bin directory on PATH:
cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mipsel-psx.cmake
cmake --build build
```

No MSVC or Windows SDK is needed: nothing links against the host runtime. Do
check that the LLVM build has the MIPS backend registered, since a trimmed build
would fail late and confusingly:

```powershell
llvm-objdump --version    # look for "mips" in the registered targets
```

**Consider not moving the build at all.** Native Windows builds are worth having
for portability, but they are not a prerequisite for emulator testing: the
emulator runs headless under WSL against the WSL build.
[`docs/emulator-harness.md`](docs/emulator-harness.md) covers both sides,
including how to reach a WSL-built image from a Windows-side emulator.

## Tooling

Reference images go in `assets/` (gitignored — see
[`docs/clean-room-policy.md`](docs/clean-room-policy.md)).

| Tool | Purpose |
| --- | --- |
| `tools/romdis.py` | Disassemble a raw image, or a slice of one, at a chosen run-time address. |
| `tools/findtables.py` | Locate jump tables by scanning for runs of pointer-like words. |
| `tools/dumpvectors.py` | Dump and diff the A0/B0/C0 tables. Discovers all addresses from the image itself. |
| `tools/checkimage.py` | Check a built image against `docs/spec/`. |
| `tools/runimage.py` | Boot a built image in PCSX-Redux and check its POST trace. |
| `tools/runshell.py` | Boot a shipping image in PS1e with an empty drive, then insert a disc. |
| `tools/runtitle.py` | Boot a real disc image on a shipping build and judge the run. |
| `tools/makeiso.py` | Build the ISO 9660 harness disc the self-test and the boot read. |
| `tools/makefont.py` | Convert the vendored BDF into the ROM's Shift-JIS font (build step). |
| `tools/makestamp.py` | Stamp the build's commit into the image (build step). |

```sh
# whole ROM at its reset address
python3 tools/romdis.py assets/SCPH-7000.bin

# the kernel, which runs from 0x500 rather than where it is stored
python3 tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 \
    --range 0x5c4 0x620

# what the syscall layout actually is, per image
python3 tools/dumpvectors.py assets/SCPH-7000.bin --layout
python3 tools/dumpvectors.py assets/SCPH-1000.bin --compare assets/SCPH-7000.bin
```

`romdis.py` works on `build/bios.bin` too, which is how the implementation is
compared against the reference.

## Layout

```
assets/                 reference ROM images (not committed)
cmake/                  toolchain file, build-time checks
docs/project-state.md   start here: status, method, verification gaps, next steps
docs/analysis/          observations from the reference images, with repro commands
docs/spec/              behavioural specifications - the input to src/
docs/clean-room-policy.md
include/psx/            hardware definitions shared by C++ and assembly
src/boot/               reset vector and early init (ROM-resident)
src/kernel/             kernel, relocated to RAM at boot
src/lib/                pure BIOS functions; also built by tests/
src/link/bios.ld        ROM/RAM split, section placement, size assertions
tests/                  host-native unit tests (separate CMake project)
third_party/            vendored material (the BDF the font is built from)
licenses/               its provenance and the licences in the chain
tools/                  host-side analysis and harness tooling
```

## Target notes

The PSX CPU is an R3000A: MIPS-I only, no FPU, GTE on COP2, and no load-delay
interlock. Three consequences shape the build flags in
`cmake/toolchain-mipsel-psx.cmake`:

- `-march=mips1` - anything higher emits instructions the CPU treats as
  reserved.
- `-mno-check-zero-division` - LLVM otherwise emits `teq`, which is MIPS-II.
- `-G0` and `-mno-abicalls` - no `$gp`-relative addressing and no GOT, because
  nothing sets `$gp` up for us.

Linking goes through `ld.lld` directly rather than the clang driver: for
`mipsel-none-elf` the driver delegates to the host gcc, which then fails on MIPS
objects.

## Documentation index

Start with [`docs/project-state.md`](docs/project-state.md) — where the implementation
stands, how the work is done, what verification covers and misses, and what is next. It
is the handover document and is kept current; this README is only the front door.

The rest follows one pattern, one group of functions at a time:

- `docs/analysis/NN-*.md` — observations from the reference images, sixty-six documents and
  counting, every claim naming the command that reproduces it.
- `docs/spec/NN-*.md` — behavioural specifications with numbered requirement IDs
  (`MEM-1`, `EXC-3`, …), the input to `src/`. Deviations from the reference get their
  own requirement saying what differs and why.
- [`docs/emulator-harness.md`](docs/emulator-harness.md) — running an image in
  PCSX-Redux, headless, and what its POST trace means.
- [`docs/clean-room-policy.md`](docs/clean-room-policy.md) — what is and is not
  enforced, and why the "clean room" label is not yet accurate.

## License

[Zero-Clause BSD](LICENSE) (0BSD) — public-domain-equivalent: use, copy, modify and
distribute for any purpose, with no attribution requirement and no warranty.

The one piece of third-party material this project ships, the vendored BDF the
Shift-JIS font is built from, is public domain by its authors' own terms.
[`licenses/README.md`](licenses/README.md) records its provenance and reproduces both
licences in the chain.
