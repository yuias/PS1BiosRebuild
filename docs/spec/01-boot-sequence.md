# Specification: Reset and Boot Sequence

This is a behavioural specification: it states *what* the reset path must do and
*why*, in terms of the R3000A and the PSX memory controller. It is the input to
`src/boot/`. Derived from the analysis in `docs/analysis/01-rom-layout.md` and
`docs/analysis/02-boot-sequence.md`.

## Preconditions at reset

The R3000A begins execution at `0xBFC00000` with:

- Caches in an undefined state. Cache tags contain garbage, so any cached fetch
  or load may return arbitrary data until the tags are initialised.
- The memory controller holding power-on default access timings, which are slower
  than the hardware supports and, for some regions, do not describe the right
  base address or window size at all.
- All general-purpose registers undefined. There is no stack.
- COP0 status register undefined; interrupts must be assumed enabled.

Because the caches are unusable and no stack exists, the first stage must be
written in assembly, must not call anything, and must run from kseg1
(`0xBFC00000`, uncached) throughout.

## Stage 1 — minimum viable fetch (`_reset`)

Purpose: make ROM fetches fast enough that the rest of boot is not absurdly slow,
and tell the memory controller how large RAM is.

1. Write the BIOS ROM access-timing word to `MEMCTL_BIOS_DELAY` (`0x1F801010`).
2. Write the RAM window configuration to `MEMCTL_RAM_SIZE` (`0x1F801060`).
3. Jump to stage 2.

Step 2 must not be skipped before RAM is touched: with the wrong window
configuration, RAM decodes at the wrong size and the 2 MiB region aliases,
which corrupts the kernel copy in stage 5.

Stage 1 must fit entirely below `0x100` so that it does not overlap the
identification block.

## Stage 2 — memory controller configuration

Purpose: program every peripheral window's base address and access timing before
any peripheral is touched.

The following registers are written, in this order. The order matters only in
that `COM_DELAY` is written first — it feeds the common timing divider that the
per-region delay values are interpreted against, so the per-region values must
be latched after it.

| Register | Address | Purpose |
| --- | --- | --- |
| `COM_DELAY` | `0x1F801020` | Common access-timing divider. |
| `EXP1_BASE` | `0x1F801000` | Expansion region 1 base. |
| `EXP2_BASE` | `0x1F801004` | Expansion region 2 base. |
| `EXP1_DELAY` | `0x1F801008` | Expansion 1 window size and timing. |
| `EXP3_DELAY` | `0x1F80100C` | Expansion 3 window size and timing. |
| `BIOS_DELAY` | `0x1F801010` | BIOS ROM window size and timing. |
| `SPU_DELAY` | `0x1F801014` | SPU register window timing. |
| `CDROM_DELAY` | `0x1F801018` | CD-ROM controller window timing. |
| `EXP2_DELAY` | `0x1F80101C` | Expansion 2 window size and timing. |

`BIOS_DELAY` is written twice — once in stage 1 with a conservative value, and
again here as part of the full programming pass. This is intentional: stage 1
needs *a* working value immediately, and stage 2 owns the final one.

## Stage 3 — register clear

Purpose: leave no undefined register visible to later code.

Every general-purpose register except `$zero` is set to zero, including `$sp`,
`$gp`, `$fp` and `$ra`. This is a debuggability requirement, not a hardware one:
it makes an unintended read of an uninitialised register produce a deterministic
null rather than boot-to-boot garbage.

Selected COP0 registers are also cleared: `Cause` (13), `Status` (12),
`BadVAddr` (8, read-only on R3000A and therefore skipped), and the TLB-related
registers `EntryLo` (2/3), `Context` (4), `PageMask`/`BPC`-family debug
registers (3, 5, 6, 7, 9, 11). The R3000A in the PSX has no TLB, but the debug
registers (`BPC`, `BDA`, `DCIC`, `BDAM`, `BPCM`) are live and must be cleared or
a stale hardware breakpoint may fire.

## Stage 4 — cache initialisation

Purpose: bring the instruction cache and the scratchpad ("data cache") into a
known state so that cached execution is safe.

This is the only part of boot that requires exact adherence, because it drives
the cache tag arrays directly through an aliasing window rather than through a
documented instruction.

The mechanism: setting `Status.IsC` (bit 16) *isolates* the cache from memory.
While isolated, stores do not reach RAM; they write cache lines directly. Which
array they hit is selected by the BIU control register at `0xFFFE0130`.

1. **Instruction cache tag pass.** Set `0xFFFE0130` to the value that selects
   tag-test mode over the i-cache. Set `Status = 1 << 16` (`IsC` set, everything
   else clear). Store zero to one word in each of the 4 KiB of cache lines,
   stepping `0x80` per iteration and covering eight offsets (`0x00`, `0x10`,
   `0x20` … `0x70`) — i.e. one store per 16-byte line. Clear `Status`.
2. **Data cache / scratchpad pass.** Set `0xFFFE0130` to the scratchpad-select
   value. Set `Status.IsC` again. Zero all 32 words of each `0x80`-byte block
   over the same 4 KiB span, this time storing every 4 bytes so the whole array
   is written, not just the tags. Clear `Status`.
3. **Drain.** Perform eight uncached loads from `0xA0000000` and one `nop`. This
   flushes the write buffer and the load pipeline before the cache is enabled;
   without it, a pending write can land after caching is switched on and be lost.
4. **Enable.** Write the final BIU configuration to `0xFFFE0130`, enabling the
   instruction cache and the scratchpad.

Both passes iterate to `0xF80` rather than `0x1000`: the loop is `bne`-terminated
on the pointer, and the final iteration's stores cover the remaining span.

After stage 4, cached execution from kseg0 is legal. The boot path nevertheless
continues uncached until the kernel has been copied — see stage 5.

## Stage 5 — kernel relocation

Purpose: move the kernel from ROM into RAM.

1. Zero the kernel's RAM working area before the copy, so that the kernel's
   uninitialised state is deterministic.
2. Establish a stack (`$sp`) near the top of RAM and a global pointer (`$gp`).
   `$fp` mirrors `$sp`.
3. Copy the kernel image word-by-word from its ROM load address to its RAM
   address.
4. Transfer control to the kernel entry point.

The destination must be addressed through the **kseg1 alias** (`0xA0000000` +
physical) rather than the kseg0 address the kernel is linked for. The cache was
only just initialised; writing through kseg0 would populate the instruction
cache with data lines and there is no cache-invalidate instruction on the
R3000A to undo it. Writing uncached and then entering through the uncached alias
sidesteps the problem entirely — the kernel itself re-enters cached execution
once it has installed its exception vectors.

The reference implementation copies `0x8BF0` bytes to physical `0x00000500`.
Our implementation must not hardcode either value: the link script exports
`__kernel_rom_start`, `__kernel_ram_start` and `__kernel_size`, and the
relocator uses those. This keeps the copy correct as the kernel grows.

## Stage 6 — kernel entry

Out of scope for this document; see `docs/spec/02-kernel.md`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| BOOT-1 | Execution begins at `0xBFC00000` with a store to `MEMCTL_BIOS_DELAY`. |
| BOOT-2 | `MEMCTL_RAM_SIZE` is programmed before any RAM access. |
| BOOT-3 | Stage 1 occupies less than `0x100` bytes. |
| BOOT-4 | An identification block is present at `0xBFC00100`. |
| BOOT-5 | All nine memory controller registers are programmed before any peripheral access. |
| BOOT-6 | All GPRs and all writable COP0 registers are zeroed before stage 4. |
| BOOT-7 | Both cache arrays are fully initialised with `Status.IsC` set. |
| BOOT-8 | The write buffer is drained before the cache is enabled. |
| BOOT-9 | The kernel is copied through the uncached alias of its destination. |
| BOOT-10 | Copy bounds come from link-script symbols, never literals. |
| BOOT-11 | A valid `$sp` exists before control reaches any compiled code. |
| BOOT-12 | Each boot stage writes its code to the boot-status register. |
| BOOT-13 | Interrupts are masked and kernel mode forced before the kernel is relocated. |

## BOOT-12: Boot status reporting

Every stage writes a one-byte code to `0x1F802041`, the boot-status register in
the Expansion 2 window. It is the only channel that reports progress with no
debugger attached: development units drive a display from it and emulators expose
its value.

Nothing may post before stage 2, because the Expansion 2 window is not mapped
until then.

| Code | Meaning |
| --- | --- |
| `0x01` | Memory controller programmed |
| `0x02` | Caches initialised |
| `0x03` | Kernel relocated |
| `0x04` | Syscall vectors and A0 table installed |
| `0x05` | Kernel entered |
| `0x06` | Exception vectors installed |
| `0xFE` | Exception taken with no handler installed |
| `0xFF` | Deliberate halt |

The codes are one monotonic sequence. The reference ROMs use two unrelated
numbering schemes within a single boot, which makes a stalled value ambiguous.

## BOOT-13: Interrupt state during relocation

Kernel mode must be in force and the console's interrupt line masked before the
kernel image or the exception vectors are written. An interrupt taken partway
through would vector into whichever of the two is momentarily inconsistent.

The reference ROMs do the minimum — `Status &= ~0x402`, clearing `KUc` and
`Im[2]`. We clear `Status` entirely during the COP0 quiesce, which subsumes it.
