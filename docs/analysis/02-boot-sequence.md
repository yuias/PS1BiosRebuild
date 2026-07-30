# Analysis: Reset Path of `SCPH-7000` (v4.0)

Reproduce with:

```sh
python3 tools/romdis.py assets/SCPH-7000.bin 0x0 0x460
```

`SCPH-7502` (v4.1) is identical in this region. `SCPH-1000` differs only by
omitting one step, which shifts everything from `0x3EC` onward `0x10` bytes
earlier.

## `0xBFC00000` — reset stub

```
lui   $8, 0x0014
ori   $8, $8, 0x243f          # $8 = 0x0014243F
lui   $1, 0x1f80
sw    $8, 0x1010($1)          # MEMCTL BIOS_DELAY = 0x0014243F
nop
addiu $8, $zero, 0x0b88       # $8 = 0x00000B88
lui   $1, 0x1f80
sw    $8, 0x1060($1)          # MEMCTL RAM_SIZE = 0x00000B88
...
j     0xBFC00150
```

`SCPH-1000` writes `0x0013243F` here and does **not** write `RAM_SIZE` at all in
the stub — those bytes are zero. It writes `RAM_SIZE` later, at the equivalent of
`0xBFC003E0`. The v4.x ROMs write it in both places.

The `0x0013243F` → `0x0014243F` change between v1.0 and v4.0 is one field of the
BIOS window timing widening by one; both values describe a 512 KiB window.

The gap between the last store and the `j` at `0x70` is zero-filled. The stub is
deliberately kept under `0x100` so it does not collide with the ASCII block.

### Curiosity at `0x80`

`SCPH-7000` has 16 bytes at ROM `0x80` that read as the stub's instruction words
shifted one byte left:

```
00 08 3c 00  34 08 35 00  1f 01 3c 00  10 28 ac 00
```

These are not reachable code — `0xBFC00070` jumps over them. Most likely a
build-tool artefact. Recorded here so it is not mistaken for a second entry
point.

## `0xBFC00100` — identification block

| Offset | Contents |
| --- | --- |
| `0x100` | 8 bytes of non-ASCII data (`29 05 97 19 03 00 00 00` in v4.0) |
| `0x108` | `"Sony Computer Entertainment Inc."` |
| `0x12C` | Board ID, e.g. `"CEX-7000/-7001 by K.S.    "` |

The four bytes at `0x100` look like a packed BCD date: `29 05 97` = 1997-05-29,
followed by a revision byte. `SCPH-1000` has a different value and places its
board ID at `0x129` rather than `0x12C`.

Nothing in the ROM reads this block; it exists for identification of a dumped
image. Our implementation puts its own strings here — see
`docs/legal-and-clean-room.md`.

## `0xBFC00150` — memory controller configuration

```
lui   $9, 0x1f80
ori   $9, $9, 0x1000          # $9 = 0x1F801000
lui   $8, 0x3   ; ori $8, 0x1125 ; sw $8, 0x20($9)   # COM_DELAY   = 0x00031125
lui   $8, 0x1f00                ; sw $8, 0x00($9)    # EXP1_BASE   = 0x1F000000
lui   $8, 0x1f80; ori $8, 0x2000; sw $8, 0x04($9)    # EXP2_BASE   = 0x1F802000
lui   $8, 0x13  ; ori $8, 0x243f; sw $8, 0x08($9)    # EXP1_DELAY  = 0x0013243F
lui   $8, 0x2009; ori $8, 0x31e1; sw $8, 0x14($9)    # SPU_DELAY   = 0x200931E1
lui   $8, 0x2   ; ori $8, 0x0843; sw $8, 0x18($9)    # CDROM_DELAY = 0x00020843
addiu $8, $zero, 0x3022         ; sw $8, 0x0c($9)    # EXP3_DELAY  = 0x00003022
lui   $8, 0x7   ; ori $8, 0x0777; sw $8, 0x1c($9)    # EXP2_DELAY  = 0x00070777
```

Note the ordering: `COM_DELAY` (`0x20`) is written *first*, before any per-region
delay. The per-region delay fields are counted against the common divider, so
programming them in the other order would latch them against the power-on
divider value.

`BIOS_DELAY` (`0x10`) is conspicuously **not** rewritten here — the stub already
set it, and re-writing it mid-execution would change the timing of the very
fetches performing the write.

## `0xBFC001B0` — register clear

`$1` through `$31` are each set to zero via `move $n, $zero` (`addu $n, $zero,
$zero`), 31 instructions, no loop. Straight-line code because there is no stack
and no spare register to use as a loop counter that would not itself need
clearing afterwards.

## `0xBFC0022C` — cache initialisation

### Pass 1: instruction cache tags

```
addiu $9, $zero, 0x804
lui   $1, 0xfffe
sw    $9, 0x130($1)          # BIU config = 0x00000804
lui   $12, 0x1
mtc0  $12, $12               # Status = 0x00010000 (IsC set)
...
addiu $10, $zero, 0x0        # ptr   = 0x00000000
addiu $11, $zero, 0xf80      # limit = 0x00000F80
loop:
sw    $zero, 0x00($10)
sw    $zero, 0x10($10)
sw    $zero, 0x20($10)
sw    $zero, 0x30($10)
sw    $zero, 0x40($10)
sw    $zero, 0x50($10)
sw    $zero, 0x60($10)
sw    $zero, 0x70($10)
bne   $10, $11, loop
addi  $10, $10, 0x80         # (delay slot)
mtc0  $zero, $12             # Status = 0
```

One store per 16-byte cache line — eight lines per `0x80` block — covering
`0x000`–`0xFFF`, i.e. the full 4 KiB instruction cache. With `IsC` set the stores
never reach RAM; they write the tag array, marking every line invalid.

BIU value `0x804`: bit 11 (`0x800`) selects tag-test mode, bit 2 (`0x4`) enables
the scratchpad decode. The i-cache enable bit is deliberately *off* here.

### Pass 2: scratchpad / data cache

```
addiu $9, $zero, 0x800
sw    $9, 0x130($1)          # BIU config = 0x00000800
mtc0  $12, $12               # Status.IsC set again ($12 still 0x00010000)
...
loop2:  sw $zero, 0x00($10) ... sw $zero, 0x7c($10)   # 32 stores, every 4 bytes
        bne $10, $11, loop2
        addi $10, $10, 0x80
mtc0  $zero, $12
```

Same `0x000`–`0xFFF` span, but every word is written rather than one per line,
because this pass clears the scratchpad *contents*, not just tags. BIU value
drops bit 2, deselecting the scratchpad decode so the stores land in the array
being tested.

`$12` is reused as the `Status` value across both passes — it was loaded once at
`0xBFC00238` and never clobbered, which is why the second `mtc0 $12, $12` needs
no reload.

### Drain and enable

```
lui   $8, 0xa000
lw    $9, 0x0($8)   x8       # eight uncached loads
nop
lui   $9, 0x1    ; ori $9, 0xe988
lui   $1, 0xfffe ; sw $9, 0x130($1)     # BIU config = 0x0001E988
```

Eight loads from `0xA0000000` (uncached RAM word 0) drain the write buffer. The
final BIU value `0x0001E988` is the operational configuration: instruction cache
enabled, scratchpad enabled, tag-test off.

## `0xBFC00368` — COP0 register clear

`mtc0 $zero` to COP0 registers 7, 3, 5, 6, 9, 11, 12, 13, each followed by `nop`
for the COP0 write hazard.

| Reg | Name | Why it is cleared |
| --- | --- | --- |
| 3 | `BPC` | Breakpoint on execute — a stale value would trap. |
| 5 | `BDA` | Breakpoint on data access. |
| 6 | `TAR`/`JUMPDEST` | Target address register. |
| 7 | `DCIC` | Breakpoint control; cleared *first*, disabling the others before they are touched. |
| 9 | `BDAM` | Data breakpoint mask. |
| 11 | `BPCM` | Execute breakpoint mask. |
| 12 | `Status` | Interrupts off, `IsC` off, kernel mode. |
| 13 | `Cause` | Clear any latched exception cause. |

`DCIC` (7) being cleared before the breakpoint address registers is the
important ordering detail: it is the enable register.

## `0xBFC003A8` — RAM clear, stack setup

```
lui   $2, 0xa001 ; addiu $2, $2, -0x7000   # $2 = 0xA0009000
lui   $3, 0xa001 ; addiu $3, $3, -0x3ea0   # $3 = 0xA000C160
loop:  sw $zero, 0x0($2)
       addi  $2, $2, 0x4
       sltu  $1, $2, $3
       bnez  $1, loop
lui   $sp, 0x801f ; ori $sp, $sp, 0xff00   # $sp = 0x801FFF00
lui   $gp, 0xa001 ; addiu $gp, $gp, 0xff0  # $gp = 0xA0010FF0
move  $fp, $sp
```

Zeroes physical `0x9000`–`0xC160` through the uncached alias — the kernel's BSS
equivalent. Stack goes near the top of the 2 MiB RAM (`0x801FFF00`), leaving
`0x100` bytes of headroom. `$gp` points into the region just above the kernel
image, uncached.

`SCPH-1000` lacks the `RAM_SIZE` write that the v4.x ROMs place at `0xBFC003E0`,
which is the `0x10`-byte shift referred to above.

## `0xBFC003E0` — final peripheral quiet-down

```
addiu $8, $zero, 0xb88 ; sw $8, 0x1060($1)    # RAM_SIZE again
addiu $8, $zero, 0x2   ; sw $8, 0x60($zero)   # RAM[0x60] = 2
addiu $2, $zero, 0x0   ; sw $2, 0x64($zero)   # RAM[0x64] = 0
addiu $8, $zero, 0xff  ; sw $8, 0x68($zero)   # RAM[0x68] = 0xFF
lui   $9, 0x1f80 ; ori $9, $9, 0x1c00
sh    $zero, 0x180($9)                        # SPU voice regs
sh    $zero, 0x182($9)
sh    $zero, 0x184($9)
j     0xBFC06EC4
sh    $zero, 0x186($9)                        # (delay slot)
```

RAM words `0x60`/`0x64`/`0x68` are the kernel's RAM-size / table-config block,
read later by the kernel's memory sizing code. The four halfword stores to
`0x1F801D80`–`0x1F801D86` silence the SPU main volume and CD volume before
anything can make noise.

Control then leaves for `0xBFC06EC4`, which performs further ROM-side setup and
eventually reaches the relocator below.

## `0xBFC00420` — kernel relocator

```
lui   $4, 0xbfc1 ; addiu $4, $4, 0x0     # src   = 0xBFC10000
lui   $5, 0xa000 ; addiu $5, $5, 0x500   # dst   = 0xA0000500
ori   $6, $zero, 0x8bf0                  # count = 0x8BF0 bytes
loop:  lw   $7, 0x0($4)
       addi $6, $6, -0x4
       addi $4, $4, 0x4
       addi $5, $5, 0x4
       bnez $6, loop
       sw   $7, -0x4($5)                 # (delay slot)
lui   $4, 0xa000 ; addiu $4, $4, 0x500
jr    $4                                 # enter kernel, uncached
```

Word-at-a-time copy with the store in the branch delay slot, using `-0x4($5)`
because `$5` has already been advanced. The destination is the kseg1 alias, and
the entry `jr` also targets kseg1: the kernel starts executing uncached and
switches itself over later.

Loop cost is 6 instructions per word for `0x8BF0/4` = 8956 words. At the
R3000A's 33.87 MHz with the just-programmed ROM timings this is on the order of
2 ms — negligible, which is why no attempt is made to use DMA.
