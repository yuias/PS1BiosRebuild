# Analysis: Exception Entry and Exit

Covers `C0(06h)` (the handler), `B0(17h)`-`B0(19h)` (the exit path) and the low-memory
structures they use. The *contents* of the handler chains — the event model — are a
separate pass; this document is about how control gets in and out.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0xc80 0xea0    # handler
tools/romdis.py assets/SCPH-7000.bin $K --range 0xea0 0xeb0    # Cause/EPC helper
tools/romdis.py assets/SCPH-7000.bin $K --range 0xf20 0x1018   # B0(17h)-B0(19h)
```

## Identification

| Slot | Kernel address | Function |
| --- | --- | --- |
| `C0(06h)` | `0xC80` | exception handler |
| `B0(17h)` | `0xF40` | `ReturnFromException` |
| `B0(18h)` | `0xF2C` | `SetDefaultExitFromException` |
| `B0(19h)` | `0xF20` | `SetCustomExitFromException` |

## Low-memory structures

| Address | Contents |
| --- | --- |
| `0x00000100` | pointer to the exception chain table |
| `0x00000108` | pointer to the process control block |

The handler reaches the current thread as `**(0x108)`: the process control block's
first word is a pointer to the running TCB. Two levels of indirection because the
handler may only touch `$k0`/`$k1`, so it cannot afford to keep a base register live.

Kernel globals, all inside the kernel image:

| Address | Contents | Initial value in the image |
| --- | --- | --- |
| `0x6CF0` | exception stack pointer | `0x000085D8` |
| `0x6CF4` | default exit `jmp_buf`, twelve words | pre-baked, see below |
| `0x75D0` | pointer to the exit `jmp_buf` in use | **`0`** |

## Register save area

`$k0` is set to `TCB + 8`, and register `N` is stored at `$k0 + N * 4`. Verified across
the whole save sequence: `$at` at `0x04`, `$a3` at `0x1C`, `$s0` at `0x40`, `$k1` at
`0x6C`, `$ra` at `0x7C` — all exactly `N * 4`.

After the 32 register slots:

| `$k0` offset | Contents |
| --- | --- |
| `0x00` | slot for `$zero`, never written |
| `0x04`-`0x7C` | `$1`-`$31`, **except `0x68`** |
| `0x68` | slot for `$k0` (`$26`), never written |
| `0x80` | EPC, after the fixup below |
| `0x84` | `$hi` |
| `0x88` | `$lo` |
| `0x8C` | `Status` |
| `0x90` | `Cause` |

So the save area spans `TCB + 0x08` to `TCB + 0x98` inclusive. `TCB + 0x00` and
`TCB + 0x04` are not touched by this path and are not characterised here.

**`$k0` is neither saved nor restored, but `$k1` is.** Verified by scanning the whole
region for loads and stores of registers 26 and 27: `$27` appears once as a store to
`0x6C` and once as a load from it, while `$26` appears only as the pointer-chain
register and, at the very end, as the holder of EPC. Slot `0x68` is dead.

The asymmetry follows from the handler's own needs rather than from the ABI: `$k0` is
the base register the save sequence is built on, so it cannot save itself before it has
somewhere to save it to. `$k1` has no such role and so gets preserved like any other
register. The practical consequence is that interrupted code may keep a value in `$k1`
across an exception but not in `$k0` -- which is academic, since the ABI reserves both
for the kernel.

`Cause` is saved but `ReturnFromException` never restores it, which is correct — it is
read-only status, saved for a handler to inspect.

## The EPC fixup

```
jal   getCauseAndEpc            # 0xEA0: mfc0 $v0, $13 ; mfc0 $v1, $14
andi  $v0, $v0, 0x3c            # low four bits of Cause.ExcCode
bnez  $v0, save_epc
lw    $v0, 0($v1)               # the instruction at EPC
srl   $v0, $v0, 0x18
andi  $v0, $v0, 0xfe
addiu $at, $zero, 0x4a
bne   $v0, $at, save_epc
addi  $v1, $v1, 0x4             # EPC += 4
save_epc:
sw    $v1, 0x80($k0)
```

The mask `0x3C` covers `Cause` bits 2-5, i.e. the low four bits of the five-bit
`ExcCode`. Zero therefore means `ExcCode` is `0` (interrupt) or `16`.

`(instruction >> 24) & 0xFE == 0x4A` selects opcode `0x12` (COP2) with bit 25 set,
which is a **GTE operation** rather than a COP2 register move. So: when an interrupt
lands on a GTE command, EPC is advanced past it.

The rationale is not stated anywhere in the image. The plausible reading is that the
command has already been issued to the coprocessor by the time the exception is taken,
so resuming at that instruction would issue it twice. Recorded as an inference rather
than an established fact — it should be confirmed against hardware or a
cycle-accurate emulator before anything depends on the reasoning (the *behaviour* is
not in doubt).

## Handler environment

```
lui   $sp, 0x0
lw    $sp, 0x6cf0($sp)          # $sp = *(0x6CF0), the exception stack
lui   $gp, 0x1
addiu $gp, $gp, -0xbb0          # $gp = 0xF450
move  $fp, $sp
```

The handler runs on its own stack, not the interrupted thread's. `$gp` is set to a
fixed kernel value.

## The chain walk

```
$s3 = *(0x100)                  # chain table
$s4 = $s3 + 0x20                # four entries, 8 bytes each
chain:
    $s6 = *($s3)                # head node
    if ($s6 == 0) goto next_chain
    node:
        $s1 = *($s6 + 8)        # verifier
        $s0 = *($s6 + 4)        # handler
        if ($s1 == 0) goto advance
        $v0 = $s1()
        if ($v0 == 0) goto advance
        if ($s0 == 0) goto advance
        $s0($v0)                # handler(verifier's result)
    advance:
        $s6 = *($s6)            # next
        if ($s6 != 0) goto node
next_chain:
    $s3 += 8
    if ($s3 != $s4) goto chain
```

A node is `{next, handler, verifier}` at offsets `0`, `4`, `8`. Each node's verifier is
called first; a non-zero result means "this is mine", and its return value is passed to
the handler as `$a0`.

**The walk does not stop when a handler claims the exception.** Every node of all four
chains is visited on every exception. The four chains are priority levels, not
alternatives.

## The exit is a hand-built jump, not a `longjmp` from a `setjmp`

```
$k0 = **(0x108) + 8             # recomputed, then unused on this path
$a0 = *(0x75D0)
$a1 = 1
$ra = *($a0 + 0x00)
$gp = *($a0 + 0x2C)
$sp = *($a0 + 0x04)
$fp = *($a0 + 0x08)
$s0..$s7 = *($a0 + 0x0C .. 0x28)
$v0 = $a1
jr  $ra
```

Those offsets are exactly the `jmp_buf` layout of `A0(13h)`/`A0(14h)` — see
`docs/analysis/10-setjmp-longjmp.md`. So the handler ends by performing a `longjmp`
with value 1 through whatever buffer `0x75D0` points at.

The default buffer at `0x6CF4` is **pre-baked in the kernel image**:

| Slot | Value |
| --- | --- |
| `$ra` | `0x00000F40` — `ReturnFromException` |
| `$sp` | `0x000085D4` |
| everything else | `0` |

There is no `setjmp` anywhere that fills it. It is a constructed buffer whose only
purpose is to make the exit path jump straight into `ReturnFromException` with a fresh
stack. `0x85D4` is one word below the exception stack top at `0x85D8`.

The `$k0` recomputation just before the jump has no consumer on this path:
`ReturnFromException` derives the TCB from `0x108` again rather than trusting `$k0`.

### `0x75D0` starts at zero

The image ships `0x75D0` as `0`. If an exception is taken before something calls
`B0(18h)` or `B0(19h)`, the handler reads its twelve-word buffer from address `0`,
restoring `$ra` from the reset vector area. Establishing the exit buffer is therefore a
boot-time obligation, not an optional refinement.

## `B0(18h)` / `B0(19h)`

```
B0(19h):  *(0x75D0) = $a0        # caller-supplied buffer
B0(18h):  *(0x75D0) = 0x6CF4     # the pre-baked default
```

Three instructions each, no validation.

## `ReturnFromException`, `B0(17h)`

```
$k0 = **(0x108)                 # recomputed from scratch
$a0 = $k0 + 8
mtlo  *(0x88($a0))
mthi  *(0x84($a0))
mtc0  *(0x8C($a0)), $12         # Status
restore $v0, $v1, $a1..$t9, $s0..$s7, $k1, $gp, $sp, $fp, $ra
$at = *(0x04($a0))
$k0 = *(0x80($a0))              # EPC
$a0 = *(0x10($a0))              # restored last, since $a0 was the base
jr    $k0
rfe                             # delay slot
```

`rfe` in the delay slot of the jump to EPC is the R3000A idiom: it pops the
kernel-mode and interrupt-enable stack in `Status`, and placing it in the delay slot
means the pop takes effect exactly as control returns.

Restore order matters in two places, and both are handled: `$a0` is the base register
so it is loaded last, and `$k0` holds EPC so it cannot be used as a scratch register
after that point.

`Cause` is not restored. `$zero`'s slot is neither saved nor restored.
