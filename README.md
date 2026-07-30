# PS1BiosRebuild

A reimplementation of the PlayStation (PSX) BIOS, written from a specification
derived by analysing retail ROM images. The target is a 512 KiB image that an
emulator accepts in place of a retail BIOS.

Status: **boot path, syscall dispatch, exceptions and interrupts working; 47 of 192 A0,
13 of 94 B0 and 9 of 30 C0 functions implemented.**

The A0 side covers memory primitives, string functions, character classes, numeric
conversion, the heap allocator, `rand`, sorting/searching and `setjmp`/`longjmp`. The
exception handler saves the interrupted thread, dispatches through the four handler
chains and returns, and nodes can be registered into and removed from those chains.
Event descriptors can be opened, closed, enabled, disabled and tested, and thread
control blocks can be allocated and released.

The syscall chain handler is registered, so `syscall`, critical sections and thread
switching all work — `ChangeTh` raises a syscall and the exception path performs the
switch. An unrecognised exception stops with a POST code rather than looping.

The timer and VBLANK interrupt nodes are registered, so those four sources are
acknowledged and a machine with a timer running keeps executing instead of wedging on the
first tick.

`DeliverEvent` is not implemented, so interrupts are *survived* but not yet *reported* —
nothing can observe a tick. That is the next piece, along with `WaitEvent`. The controller,
CD-ROM and memory card sources have no nodes at all, and stdio and the drivers are not
started.

Nothing has been run in an emulator yet: verification so far is static analysis plus
host-native unit tests.

## Requirements

| Tool | Version used |
| --- | --- |
| clang / LLVM | 22 (`clang-22`, `ld.lld-22`, `llvm-objcopy-22`) |
| CMake | 3.28+ |
| Ninja | any |
| Python | 3.11+ (analysis tooling only) |

LLVM 22 is not a hard floor, but the MIPS-I backend is marked experimental and
its behaviour around load-delay-slot scheduling has changed between releases, so
pinning a known-good version is worthwhile.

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

That boots the image and checks its POST trace, including the boot self-test
([`docs/spec/18-boot-self-test.md`](docs/spec/18-boot-self-test.md)) that exercises a
`syscall`, a timer interrupt and an event delivery — none of which the host tests can
reach. Build with `-DPSX_SELF_TEST=OFF` to leave it out.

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
tools/                  host-side analysis tooling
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
stands, how the work is done, what verification covers, and what is next.


- [`docs/analysis/01-rom-layout.md`](docs/analysis/01-rom-layout.md) - 512 KiB
  map of the three reference images, per-model differences.
- [`docs/analysis/02-boot-sequence.md`](docs/analysis/02-boot-sequence.md) -
  annotated reset path.
- [`docs/analysis/03-syscall-tables.md`](docs/analysis/03-syscall-tables.md) -
  the A0/B0/C0 dispatch mechanism, table geometry, and per-model differences.
- [`docs/analysis/04-rom-init-sequence.md`](docs/analysis/04-rom-init-sequence.md) -
  the ordered ROM-side init, POST codes, and where ROM switches from calling the
  kernel by address to calling it through the ABI.
- [`docs/analysis/05-memory-primitives.md`](docs/analysis/05-memory-primitives.md) -
  `A0(27h)`-`A0(2Eh)`, including where they deviate from standard C.
- [`docs/analysis/06-string-functions.md`](docs/analysis/06-string-functions.md) -
  `A0(15h)`-`A0(24h)`, the signed/unsigned comparison split, and three defects in
  the reference `strstr`.
- [`docs/analysis/07-numeric-conversion.md`](docs/analysis/07-numeric-conversion.md) -
  the shared character classification table, and how far the reference `strtol`
  departs from C.
- [`docs/analysis/08-heap-and-random.md`](docs/analysis/08-heap-and-random.md) -
  the block format, why coalescing lives in `malloc` rather than `free`, and the
  self-referential A0 slots.
- [`docs/analysis/09-sort-and-search.md`](docs/analysis/09-sort-and-search.md) -
  `qsort`'s partition scheme and heap dependency, and why the reference `bsearch`
  is not a binary search.
- [`docs/analysis/10-setjmp-longjmp.md`](docs/analysis/10-setjmp-longjmp.md) - the
  `jmp_buf` layout, and what the reference does not save.
- [`docs/analysis/11-exception-entry.md`](docs/analysis/11-exception-entry.md) - the
  register save area, the GTE `EPC` fixup, the handler chains, and why the exit path
  is a hand-built jump into `ReturnFromException`.
- [`docs/analysis/12-exception-chains.md`](docs/analysis/12-exception-chains.md) -
  chain registration, and two paths in `SysDeqIntRP` that look like a wild write but
  are unreachable.
- [`docs/analysis/13-event-descriptors.md`](docs/analysis/13-event-descriptors.md) -
  the descriptor layout, the four status values, and why a freshly opened event does
  not fire.
- [`docs/analysis/14-threads.md`](docs/analysis/14-threads.md) - the TCB layout and how
  it contains the exception save area, and why `ChangeTh` is a `syscall` rather than a
  call.
- [`docs/analysis/15-syscall-handler.md`](docs/analysis/15-syscall-handler.md) - the
  syscall node, the four syscall numbers, and why critical sections manipulate `IEp`
  rather than `IEc`.
- [`docs/analysis/16-interrupt-nodes.md`](docs/analysis/16-interrupt-nodes.md) - the timer
  and VBLANK nodes, and why acknowledging writes the complement of a bit.
- [`docs/spec/01-boot-sequence.md`](docs/spec/01-boot-sequence.md) - boot
  requirements, `BOOT-1` through `BOOT-13`.
- [`docs/spec/02-syscall-layer.md`](docs/spec/02-syscall-layer.md) - syscall
  requirements, `SYS-1` through `SYS-10`.
- [`docs/spec/03-memory-primitives.md`](docs/spec/03-memory-primitives.md) -
  memory primitive requirements, `MEM-1` through `MEM-8`.
- [`docs/spec/04-string-functions.md`](docs/spec/04-string-functions.md) - string
  function requirements, `STR-1` through `STR-10`.
- [`docs/spec/05-numeric-conversion.md`](docs/spec/05-numeric-conversion.md) -
  classification and conversion requirements, `CVT-1` through `CVT-10`.
- [`docs/spec/06-heap-and-random.md`](docs/spec/06-heap-and-random.md) - heap and
  `rand` requirements, `HEAP-0` through `HEAP-10`. `HEAP-0` states which reference
  defects the project reproduces and which it does not.
- [`docs/spec/07-sort-and-search.md`](docs/spec/07-sort-and-search.md) - sorting and
  searching requirements, `SORT-1` through `SORT-7`.
- [`docs/spec/08-setjmp-longjmp.md`](docs/spec/08-setjmp-longjmp.md) - non-local jump
  requirements, `JMP-1` through `JMP-6`. First group that cannot be host-tested.
- [`docs/spec/09-exception-entry.md`](docs/spec/09-exception-entry.md) - exception
  entry and exit requirements, `EXC-1` through `EXC-9`.
- [`docs/spec/10-exception-chains.md`](docs/spec/10-exception-chains.md) - chain
  registration requirements, `CHAIN-1` through `CHAIN-7`.
- [`docs/spec/11-event-descriptors.md`](docs/spec/11-event-descriptors.md) - event
  descriptor requirements, `EVT-1` through `EVT-8`.
- [`docs/spec/12-threads.md`](docs/spec/12-threads.md) - thread control block
  requirements, `THR-1` through `THR-8`. `THR-6` records a verification gap that needs
  an emulator.
- [`docs/spec/13-syscall-handler.md`](docs/spec/13-syscall-handler.md) - syscall handler
  requirements, `SYSC-1` through `SYSC-12`.
- [`docs/spec/14-interrupt-nodes.md`](docs/spec/14-interrupt-nodes.md) - interrupt node
  requirements, `IRQ-1` through `IRQ-8`.
- [`docs/clean-room-policy.md`](docs/clean-room-policy.md) - what is and is not
  enforced, and why the "clean room" label is not yet accurate.

## License

Not yet chosen.
