# Analysis: The A0/B0/C0 Syscall Layer

Reproduce the structural findings with:

```sh
tools/dumpvectors.py assets/SCPH-7000.bin --layout
tools/dumpvectors.py assets/SCPH-7000.bin --table b0
tools/dumpvectors.py assets/SCPH-1000.bin --compare assets/SCPH-7000.bin
tools/findtables.py  assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500
```

`dumpvectors.py` hardcodes no addresses. It recovers the kernel relocation
parameters, the table bases and the installer copy bounds by matching on
instruction encodings, which is why it works unchanged on `SCPH-1000` even though
that image's A0 master sits elsewhere and is two entries shorter.

## The kernel runs from kuseg, not kseg0

The kernel image is linked for **`0x00000500`**, not `0x80000500`. Its internal
references are built as `lui $t0, 0x0000` / `addiu $t0, $t0, 0x0598`.

The PSX's R3000A omits the TLB, so kuseg is direct-mapped to physical RAM and
cached. That makes `0x00000500` and `0x80000500` the same memory through the same
cache, and `0xA0000500` the same memory uncached.

This explains the handoff at the end of the boot path. The ROM relocator writes
the kernel through `0xA0000500` and enters it at `0xA0000500`, so the first
instructions execute uncached. The kernel's own trampolines then jump to bare
`0x00000598`-style addresses, which is the switch into cached execution. The
transition is a side effect of how the kernel is linked rather than an explicit
cache operation.

## Dispatch

Four 16-byte trampolines sit at the very start of the kernel image:

| Kernel address | Jumps to | Role |
| --- | --- | --- |
| `0x500` | `0x598` | Clear the kernel's RAM working area. Called directly by ROM, never installed as a vector. |
| `0x510` | `0x5C4` | A0 dispatcher |
| `0x520` | `0x5E0` | B0 dispatcher |
| `0x530` | `0x600` | C0 dispatcher |

Each dispatcher is the same four operations. The A0 one, at `0x5C4`:

```
addiu $t0, $zero, 0x200      # table base
sll   $t1, $t1, 2            # function number * 4
add   $t0, $t0, $t1
lw    $t0, 0x0($t0)
nop                          # load delay slot
jr    $t0
```

B0 and C0 are identical except that their base does not fit in a signed 16-bit
immediate relative to `$zero`, so it is built with `lui` + `addiu`:

| Vector | Table base | Where the table lives |
| --- | --- | --- |
| `0xA0` | `0x200` | low RAM, installed at init from a ROM master |
| `0xB0` | `0x874` | inside the kernel image |
| `0xC0` | `0x674` | inside the kernel image |

### Calling convention

The convention is fixed by the dispatcher and confirmed independently by the
thunk array described below:

- `$t1` (`$9`) holds the function number.
- The caller does `jal` to `0xA0`, `0xB0` or `0xC0`.
- Arguments are in `$a0`-`$a3` and on the stack as usual; the return value is in
  `$v0`.
- **`$t0` and `$t1` are destroyed by the dispatcher** and are therefore not
  preserved across any BIOS call. `$t0` holds the table base and then the target
  address; `$t1` is left shifted by two.

Because the dispatcher finishes with `jr` rather than `jal`, `$ra` still holds
the original caller's return address and the target function returns directly to
it. The dispatcher does not appear in the return path at all.

### The thunk array

`0x6A50` onwards is an array of 16-byte stubs, each of the form:

```
addiu $t2, $zero, 0xa0       # which vector
jr    $t2
addiu $t1, $zero, 0x44       # (delay slot) function number
```

These exist so that a table entry can point at a function that lives behind a
*different* vector. `B0(1Ah)` through `B0(23h)`, `B0(2Ah)`, `B0(2Bh)`, `B0(52h)`
and `B0(5Ah)` are all such stubs. The tail call means the aliasing is invisible
to the caller.

The stub at `0x6A70` (`$t1 = 0x44`, vector `0xA0`) is the tail of
`InstallExceptionHandlers`, which pins down `A0(44h)` as the cache-flush
function.

## How each table gets installed

### C0 and B0: nothing to do

Both are inside the kernel image at addresses the relocator already places them
at. Their contents come straight from ROM.

- C0: base `0x674`, **30 entries** (`00h`-`1Dh`), all populated.
- B0: base `0x874`, **94 entries** (`00h`-`5Dh`), 81 populated, 13 null.

The B0 table's extent is worth stating carefully because the region past it is
also full of pointer-like words. `0x874 + 0x5E * 4 = 0x9EC`, and `0x9EC` is
exactly where the populated data stops. The entry count is therefore `0x5E`, and
the words at `0x93C`-`0x974` — which look like a standalone block — are
`B0(32h)`-`B0(3Fh)`, part of the table itself. See `C0(1Ch)` below.

### A0: copied from a ROM-resident master

`0xBFC042D0` is the installer:

```
lui   $a0, 0xbfc0
lui   $a1, 0xbfc0
addiu $a0, $a0, 0x4300       # src   = 0xBFC04300
addiu $a1, $a1, 0x4604       # end   = 0xBFC04604
addiu $a2, $zero, 0x200      # dst   = 0x00000200
loop: lw $a3, 0x0($a0)
      addi $a0, $a0, 0x4
      addi $a2, $a2, 0x4
      bne  $a0, $a1, loop
      sw   $a3, -0x4($a2)    # (delay slot)
```

**181 of the 193 A0 entries point into ROM**, not into the kernel. A-functions
execute in place from `0xBFCxxxxx`, which is kseg1 and therefore uncached. That
is the reason the table needs installing at all while B0 and C0 do not: the
functions are not part of the relocated image, so only their address table has to
be placed where the dispatcher can find it. It also means A-functions are
substantially slower than B- or C-functions on real hardware.

#### The copy overruns the table region by one word

The A0 table region is `0x200`-`0x4FF`, i.e. `0xC0` = 192 entries. The v4.x
installer copies `(0x4604 - 0x4300) / 4` = **193** words, so its last store lands
on `0x500` — the first word of the `0x500` trampoline.

The word written there is `0x00000000`, which decodes as `nop`, replacing
`lui $t0, 0x0`. The trampoline still falls through to `addiu $t0, $t0, 0x598` and
`jr $t0`, but `$t0` is no longer zeroed first, so the jump target becomes garbage.

It is harmless in the retail ROM only because of ordering: `0x500` has already
been called by then, and the vector installer copies its templates from `0x510`
onward, never from `0x500`. `SCPH-1000` copies 191 words and stops at `0x4F8`, so
the overrun is specific to the later ROMs.

This is behaviour not to reproduce. Our implementation should size the copy from
the table's declared entry count.

### Syscall vectors: copied from the kernel's trampolines

`0xBFC042A0`:

```
lui   $a0, 0xa000
lui   $a1, 0xa000
addiu $a0, $a0, 0x510        # src = 0xA0000510
addiu $a1, $a1, 0x540        # end = 0xA0000540
addiu $a2, $zero, 0xa0       # dst = 0x000000A0
```

`0x30` bytes — three 16-byte trampolines — from kernel `0x510`/`0x520`/`0x530` to
`0xA0`/`0xB0`/`0xC0`. The source is read through the **uncached** alias while the
destination is written through kuseg. Reading uncached guarantees the freshly
relocated kernel is observed rather than a stale cache line.

This routine is itself reachable as `A0(45h)`.

### Exception vectors: `C0(07h)`

`C0(07h)` at kernel `0xEB0` copies a 16-byte template from `0xF0C` to **both**
`0x80000000` and `0x80000080`, then tail-jumps to the `A0(44h)` cache-flush
thunk. The template is:

```
lui   $k0, 0x0
addiu $k0, $k0, 0xc80
jr    $k0
nop
```

`$k0` (`$26`) is used because an exception handler may not disturb any register
the interrupted code owns, and `$k0`/`$k1` are reserved for exactly this. The
handler proper is at `0xC80`, which is also `C0(06h)`.

## `C0(1Ch)`: aliasing A0's file functions onto B0's

`C0(1Ch)` at kernel `0x540` performs two short copies:

| Source | Destination | Length | Meaning |
| --- | --- | --- | --- |
| `0x93C` | `0x200` | 10 words | `B0(32h)`-`B0(3Bh)` → `A0(00h)`-`A0(09h)` |
| `0x964` | `0x2EC` | 4 words | `B0(3Ch)`-`B0(3Fh)` → `A0(3Bh)`-`A0(3Eh)` |

`0x2EC` is `0x200 + 0x3B * 4`, which is what identifies the second destination as
`A0(3Bh)`.

Both source ranges are inside the B0 table. So the function's effect is to point
A0's file-I/O and character-I/O entries at the kernel's B0 implementations,
replacing whatever the ROM master had in those slots. Before it runs, all ten of
`A0(00h)`-`A0(09h)` point at the single "unimplemented" stub.

This is the mechanism behind the two tables sharing implementations: the numbers
are not coincidences, `A0(00h)` *is* `B0(32h)` once init has run.

## Per-model comparison

Structure is identical across all three images: the same indices are populated
and the same ones are null. Only target addresses move, because the code moved.

| | SCPH-1000 (v1.0) | SCPH-7000 (v4.0) | SCPH-7502 (v4.1) |
| --- | --- | --- | --- |
| Kernel image | ROM `0x10000` + `0x8BF0` → `0x500` | same | same |
| A0 master | `0xBFC042F0`, 191 entries | `0xBFC04300`, 193 entries | same as v4.0 |
| A0 base | `0x200` | `0x200` | `0x200` |
| B0 base / count | `0x874` / 94 | same | same |
| C0 base / count | `0x674` / 30 | same | same |
| Vector install | `0xA0000510` → `0xA0` | same | same |
| Unimplemented stub | `0xBFC06F58` | `0xBFC06FDC` | `0xBFC06FDC` |

v4.0 and v4.1 have **byte-identical A0, B0 and C0 tables**. The J/E region
difference does not reach the syscall layer at all.

v1.0 → v4.0 adds entries: `A0(AFh)` through `A0(B4h)` are null in v1.0 and
populated in v4.0, and the table grows from 191 to 193 words. Everything else is
a pure address shift.

The entries that compare equal between v1.0 and v4.0 are the ones close enough to
the start of the kernel image not to have moved — `C0(09h)` = `0x500` and
`C0(1Ch)` = `0x540`, plus the null slots.

## What is still unknown

- **Function semantics.** This document establishes the dispatch mechanism, the
  table geometry and a handful of identified functions (`A0(44h)`, `A0(45h)`,
  `B0(56h)`/`B0(57h)` = get C0/B0 table address, `C0(06h)`/`C0(07h)`,
  `C0(1Ch)`). The remaining ~200 entries are not yet characterised.
- **Who calls the installers.** `0xBFC042A0` and `0xBFC042D0` are leaf routines;
  the ordering of the init sequence that calls them lives in the ROM region
  around `0xBFC06EC4`, which is not yet analysed.
- **The 30-entry block at `0x974`** is `B0(40h)`-`B0(5Dh)`, but its members are
  not individually identified.
