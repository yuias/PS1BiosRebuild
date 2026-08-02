# Analysis: ROM-Side Init Sequence

Reproduce with:

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06ec4 0xbfc06f28
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc067e8 0xbfc06950
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc01a60 0xbfc01a80
```

This resolves the open question from `docs/analysis/02-boot-sequence.md`: what
happens between the end of the reset stub and the kernel relocator.

## Control flow

The reset stub ends with `j 0xBFC06EC4` — a plain `j`, and `$ra` was zeroed during
the register clear at `0xBFC00228`. So `0xBFC06EC4` is entered with no valid
return address, even though it opens with a normal prologue and ends with
`jr $ra`.

That epilogue is unreachable. `0xBFC06EC4` ends with `jal 0xBFC06784`, and
`0xBFC06784` never returns — it is the boot path proper, finishing by launching
whatever it found to run. The prologue exists because the function is compiled
like any other, not because anything returns through it.

`0xBFC06784` sets up two structures on its stack and tail-calls `0xBFC067E8`,
which is where the ordered init sequence lives. The kernel relocator at
`0xBFC00420` is `jal`ed from exactly two places, `0xBFC06834` and `0xBFC06CD4`,
both inside that region — so the relocator is an ordinary subroutine, not a
one-way jump as its position right after the reset stub suggests.

## POST codes

`0xBFC01A60` is the single most useful routine in this region:

```
andi  $a0, $a0, 0xff
lui   $t6, 0x1f80
sb    $a0, 0x2041($t6)        # 0x1F802041
jal   0xBFC03990              # (tail work, unrelated)
```

`0x1F802041` is the boot-status register in Expansion 2. Development units drive a
7-segment display from it; emulators expose its value. Every stage of boot writes
a code here, which makes boot progress observable with no debugger attached.

Codes seen, in execution order:

| Code | Written at | Stage reached |
| --- | --- | --- |
| `0x0F` | `0xBFC06ECC` | entry to the init function |
| `0x0E` | `0xBFC06F04` | after early SPU quieting |
| `0x01` | `0xBFC067F8` | start of the ordered init sequence |
| `0x02` | `0xBFC0682C` | about to relocate the kernel |
| `0x03` | `0xBFC0683C` | kernel relocated |
| `0x04` | `0xBFC0686C` | syscall interface published |
| `0x05` | `0xBFC068AC` | interrupt controller quiesced |
| `0x06` | `0xBFC068C0` | banner printed |

Note that `0x0F` and `0x0E` are written *before* `0x01`. The two ranges are
separate numbering schemes, not one counter.

## The ordered sequence at `0xBFC067E8`

```
post(1)
$v0 = getSR()                       # 0xBFC03968: mfc0 $v0, $12
setSR($v0 & ~0x402)                 # 0xBFC03978: mtc0 $a0, $12
SPU main/reverb volumes = 0
post(2)
relocateKernel()                    # 0xBFC00420
post(3)
installA0Table()                    # 0xBFC042D0
installSyscallVectors()             # 0xBFC042A0
C0(1Ch)                             # adjustA0Table
C0(07h)                             # installExceptionVectors
0xBFC0D9A0
post(4)
SPU main/reverb volumes = 0
I_MASK = 0                          # 0x1F801074
I_STAT = 0                          # 0x1F801070
C0(12h)
post(5)
printf(<banner>)                    # 0xBFC018E0 is A0(3Fh)
post(6)
SPU main/reverb volumes = 0
0xBFC02B50(dst, <rom string>, 0xC)  # copy 12 bytes of config
printf(<banner>)
C0(08h)(0xA000E000, 0x2000)         # initialise an 8 KiB heap, uncached
0xBFC04610(4)
C0(01h)(0)
C0(0Ch)(3)
0xBFC04678(...)
0xBFC0472C(1, ...)
C0(00h)(1)
```

The `0xBFC0DBxx` calls above are cross-vector thunks, confirmed by disassembly:
each is `addiu $t2, $zero, 0xc0` / `jr $t2` / `addiu $t1, $zero, <n>`.

| Thunk | Resolves to |
| --- | --- |
| `0xBFC0DB10` | `C0(1Ch)` |
| `0xBFC0DB20` | `C0(07h)` |
| `0xBFC0DB30` | `C0(12h)` |
| `0xBFC0DB40` | `C0(08h)` |
| `0xBFC0DB50` | `C0(01h)` |
| `0xBFC0DB60` | `C0(0Ch)` |
| `0xBFC0DB70` | `C0(00h)` |

This is the boundary where ROM stops calling the kernel by address and starts
calling it through the published ABI. Everything before `post(3)` is
address-coupled to a particular kernel build; everything after goes through the
tables and would keep working if the kernel moved.

### `SR &= ~0x402` before relocation

On the R3000A, `Status` bit 1 is `KUc` and bit 10 is `Im[2]`. Clearing them forces
kernel mode and masks hardware interrupt line 2, which is the line the whole
console's interrupt controller feeds.

This has to happen before the kernel is relocated. An interrupt taken while the
exception vectors and the kernel image are being replaced would vector into
whichever of the two is currently inconsistent.

Our boot path clears `Status` entirely during the COP0 quiesce, which is stricter,
so the requirement is already met — but it was met by accident rather than by
intent, and is now recorded in the spec.

### Install order

The A0 table is installed *before* the syscall vectors. Either order works: the
A0 install's off-by-one (see `docs/analysis/03-syscall-tables.md`) lands on
`0x500`, and the vector install reads from `0x510` onward, so they do not
interfere. Our implementation does vectors first, which is equally valid.

### `I_MASK` before `I_STAT`

`I_MASK` (`0x1F801074`) is cleared before `I_STAT` (`0x1F801070`). Masking first
means no interrupt can be latched between the two writes and survive.

## Identified addresses

| Address | Function |
| --- | --- |
| `0xBFC01A60` | write POST code to `0x1F802041` |
| `0xBFC03968` | `getSR` — `mfc0 $v0, $12` |
| `0xBFC03978` | `setSR` — `mtc0 $a0, $12` |
| `0xBFC018E0` | `printf`, also published as `A0(3Fh)` |
| `0xBFC00420` | kernel relocator |
| `0xBFC042A0` | install syscall vectors, also `A0(45h)` |
| `0xBFC042D0` | install A0 table |
| `0xBFC06784` | boot path entry, never returns |
| `0xBFC067E8` | ordered init sequence |
| `0xBFC06EC4` | first-stage init, entered by `j` from the reset stub |

## What is still unknown

- ~~`0xBFC0D9A0`, `0xBFC04610`, `0xBFC04678`, `0xBFC0472C` and `0xBFC02B50` are
  called by the sequence but not yet characterised.~~ Closed by
  `docs/analysis/61-boot-tail.md` §2: a `B0(18h)` thunk, the exception chain /
  event / TCB table allocators, and `A0(2Ah)` `memcpy` of the default boot
  configuration.
- `C0(00h)`, `C0(01h)`, `C0(08h)` and `C0(12h)` are invoked here with concrete
  arguments but their semantics are not established. `C0(08h)(0xA000E000, 0x2000)`
  looks like heap initialisation given the address/size shape. (`C0(08h)` and
  `C0(12h)` have since been read: `docs/analysis/59` and `docs/analysis/50`.)
- ~~The relocator's second caller, `0xBFC06CD4`, is presumably a warm-reset path
  that re-relocates the kernel. Not traced.~~ Closed by `61` §8: it is inside
  `A0(A0h)`, the published warm-boot entry at `0xBFC06CA4`.
