# Specification: A0/B0/C0 Syscall Layer

Derived from `docs/analysis/03-syscall-tables.md`. This document specifies the
dispatch mechanism and table geometry. Individual function semantics are out of
scope and will be specified per subsystem.

## Why the addresses are not ours to choose

Software on this platform does not treat the BIOS as an opaque service. Two
practices are widespread enough that they constrain the design:

1. **Direct table patching.** Games hook BIOS behaviour by writing a new pointer
   into the table in RAM — most often into the A0 table at `0x200`. Anything that
   does so computes the slot address as `0x200 + n * 4`.
2. **Direct vector calls.** `jal 0xA0` with `$t1` preset is emitted inline by the
   original SDK, so the vector addresses are baked into every shipped binary.

The consequence is that the ABI *and* the addresses are part of the interface.
Moving a table or changing the register convention breaks software that a
compatible BIOS must run, so all of it is fixed.

## SYS-1: Address space

The kernel is linked for **kuseg**, base `0x00000500`, matching the reference
ROMs. The R3000A in this machine has no TLB, so kuseg is direct-mapped and
cached; `0x00000500`, `0x80000500` and `0xA0000500` are the same memory viewed
cached-kuseg, cached-kseg0 and uncached respectively.

Linking for kuseg matters because table entries are absolute addresses that
software reads back. Entries must be bare `0x0000xxxx` values as in the reference
ROMs, not `0x8000xxxx`, so that anything comparing or masking them behaves the
same.

## SYS-2: Low memory map

| Range | Contents |
| --- | --- |
| `0x00000000`-`0x0000000F` | Exception vector trampoline (copy 1) |
| `0x00000080`-`0x0000008F` | General exception vector trampoline (copy 2) |
| `0x000000A0`-`0x000000AF` | A0 dispatcher trampoline |
| `0x000000B0`-`0x000000BF` | B0 dispatcher trampoline |
| `0x000000C0`-`0x000000CF` | C0 dispatcher trampoline |
| `0x00000200`-`0x000004FF` | A0 jump table, 192 entries |
| `0x00000500`- | Kernel image |

The A0 table occupies exactly the space between the vectors and the kernel image,
which is why the kernel is relocated to `0x500` and not lower.

## SYS-3: Dispatch

Three trampolines, 16 bytes each, at `0xA0`, `0xB0`, `0xC0`. Each transfers to a
dispatcher which performs:

```
$t0 = table_base
$t1 = $t1 << 2
$t0 = $t0 + $t1
$t0 = [$t0]
jr $t0
```

| Vector | Table base | Entries | Storage |
| --- | --- | --- | --- |
| `0xA0` | `0x200` | 192 (`00h`-`BFh`) | low RAM, installed at init |
| `0xB0` | `0x874` | 94 (`00h`-`5Dh`) | in the kernel image |
| `0xC0` | `0x674` | 30 (`00h`-`1Dh`) | in the kernel image |

## SYS-4: Calling convention

- `$t1` holds the function number on entry to the vector.
- Entry is via `jal` to the vector address.
- Arguments in `$a0`-`$a3` then the stack; return value in `$v0`.
- `$t0` and `$t1` are **not** preserved. Every other caller-saved register
  follows the normal MIPS o32 rules; callee-saved registers must be preserved by
  the target function.
- The dispatcher ends in `jr`, not `jal`, so `$ra` is the original caller's
  return address and the target returns straight to it. The dispatcher must not
  appear on the return path.

## SYS-5: Table population

- C0 and B0 tables are part of the kernel image and require no installation.
- The A0 table is copied from a ROM-resident master into `0x200` at init.
- The copy length must be derived from the table's entry count, not from a
  literal. The v4.x reference ROMs copy 193 words into a 192-entry region and
  clobber the first word of the `0x500` trampoline; that overrun must not be
  reproduced. A build-time assertion checks the master's size is exactly
  `192 * 4`.

## SYS-6: Unimplemented entries

Every table slot must hold a valid code address. Unimplemented functions point at
a single shared stub.

The reference ROMs do this for A0 but leave literal nulls in B0 and C0, so a call
to an unimplemented B- or C-function jumps to address `0`. We deviate
deliberately: a null slot turns a diagnosable bad call into an unrecoverable
one, and nothing can depend on the crash address.

The stub returns `-1` in `$v0`. It must not halt: some software probes for
optional functions by calling them.

## SYS-7: A0 file functions alias B0

`A0(00h)`-`A0(09h)` and `A0(3Bh)`-`A0(3Eh)` must resolve to the same
implementations as `B0(32h)`-`B0(3Bh)` and `B0(3Ch)`-`B0(3Fh)` respectively.

In the reference ROMs this is done at runtime by `C0(1Ch)`, which copies the
pointers out of the B0 table into the A0 table. We can satisfy the requirement
statically by emitting the same pointer into both tables at build time; `C0(1Ch)`
must still exist and still perform the copy, because software calls it directly
to undo its own patches.

## SYS-8: Cross-vector aliasing

A table entry may point at a 16-byte thunk that tail-jumps to a different vector:

```
addiu $t2, $zero, <vector>
jr    $t2
addiu $t1, $zero, <function number>
```

`$t2` is used as the scratch register so that `$t0` — which the destination
dispatcher overwrites anyway — is left alone, and `$t1` is set in the delay slot.
Because the transfer is `jr`, the aliasing is invisible to the caller.

## SYS-9: Vector installation

The three dispatcher trampolines are copied from the kernel image into
`0xA0`-`0xCF` as a contiguous `0x30`-byte block.

The source must be read through the uncached alias (`0xA0000000 +`). At the point
this runs the kernel has just been written to RAM uncached, and a cached read
could return a stale line for an address the cache was never told about.

This routine is reachable as `A0(45h)`.

## SYS-10: Exception vector installation

`C0(07h)` installs a 16-byte trampoline at both `0x00000000` and `0x00000080`,
targeting the exception handler at `C0(06h)`.

The trampoline must use `$k0` as its scratch register. An exception can interrupt
arbitrary code, so the handler entry may only touch `$k0`/`$k1`, which the ABI
reserves for the kernel.

After installing, the cache must be flushed: the vectors were just written as
data and may be stale in the instruction cache.

## SYS-11: Direct jumps may not cross the ROM/kernel boundary

`j` and `jal` encode a 26-bit word target and take the top four address bits from the
current PC. ROM is at `0xBFC00000`; the relocated kernel is at `0x00000500` (`SYS-1`) and
is entered during boot through its uncached alias at `0xA0000500`. **No direct jump can
cross between them**, in either direction.

The linker does not diagnose this. It wraps the target and emits a call to an address that
holds nothing, so the failure appears at run time as a reserved-instruction exception with
no obvious connection to the call site. `docs/emulator-harness.md` §4 records the first
occurrence — fifteen sites, undetected by the link script, `checkimage` and the host tests
alike.

### SYS-11a: ROM residency is a property of the translation unit

Marking individual functions cannot work: `namespace {}` helpers and compiler-generated
code get no marker, land in the kernel, and every call between them and their own group
then crosses the boundary. That is how eleven of the fifteen arose.

So a source file is *wholly* ROM-resident or *wholly* kernel-resident, declared once at the
top of the file. Files must not mix A-functions with B/C-functions; today none do.

### SYS-11b: The kernel reaches ROM code through the vectors, or not at all

Two legitimate needs remain once `SYS-11a` holds:

- **A ROM function the kernel must call.** Call it through its syscall vector. The vectors
  live in low memory, so a `jal` reaches them, and the trampoline crosses into ROM with
  `lui`/`addiu`/`jr` (`SYS-9`). This is what the vectors are for, and what the reference
  does with its cross-vector thunks (`SYS-8`).
- **A ROM helper with no slot.** Give the kernel its own copy, unless the function has a
  residency requirement of its own — `flushCache` must run uncached from ROM (`SYS-10`),
  so it takes the vector route via `A0(44h)` rather than being duplicated.

A third case exists and is deliberately narrow: a **gated diagnostic** that can have
neither, because a slot would publish it in a table software reads and a copy is room the
kernel does not have. `SELF-10a` is the one instance — the self-test's GPU step, reached by
`jalr` through a pointer, and absent from any build configured with
`-DPSX_SELF_TEST=OFF`. Shipping code still has the two routes above and no others.

### SYS-11c: Enforced by decoding the image

`checkimage.py` decodes every `j`/`jal` in a code section, computes the target the CPU
would actually use, and requires it to land in the same region. Data must be excluded —
`.kernel` holds both code and constants, and a constant decodes as a plausible jump.

Same convention as `JMP-6` and `EXC-9`: what neither the linker nor `tests/` can see, the
image check sees.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SYS-1 | Kernel linked for kuseg base `0x500`; table entries are bare `0x0000xxxx`. |
| SYS-2 | Low memory laid out as specified; A0 table fills `0x200`-`0x4FF`. |
| SYS-3 | Three dispatchers at `0xA0`/`0xB0`/`0xC0`, bases `0x200`/`0x874`/`0x674`. |
| SYS-4 | `$t1` = function number; `jal` to vector; `$t0`/`$t1` clobbered; `jr` tail-transfer. |
| SYS-5 | A0 table installed by a copy whose length comes from the entry count. |
| SYS-6 | No null table slots; unimplemented entries return `-1`. |
| SYS-7 | A0 file/char functions resolve to the same code as their B0 counterparts. |
| SYS-8 | Cross-vector thunks use `$t2` and set `$t1` in the delay slot. |
| SYS-9 | Dispatcher trampolines copied to `0xA0` reading through the uncached alias. |
| SYS-10 | Exception trampolines at `0x0` and `0x80` use `$k0`; cache flushed after. |
| SYS-11 | No `j`/`jal` may cross between ROM and the kernel; the linker will not say so. |
| SYS-11a | ROM residency is declared per translation unit, not per function. |
| SYS-11b | The kernel reaches ROM code through a vector, or keeps its own copy. |
| SYS-11c | `checkimage.py` decodes every jump and requires it to stay in its region. |
