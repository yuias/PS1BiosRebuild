/*
 * The pad driver's patch surface.
 *
 * Implements docs/spec/47-kernel-patch-surface.md, PATCH-4..8.
 *
 * Games locate this region through the B0(5Bh) table entry and then write machine
 * code at fixed offsets from it (docs/analysis/62-kernel-pad-patches.md), so every
 * `.org` below is ABI and src/link/bios.ld asserts each one. The section starts at
 * psxChangeClearPad because that is the published anchor; the gaps are NOP-filled
 * on purpose -- they are the slack the reference also keeps, not wasted space to
 * reclaim.
 *
 * Kernel-resident: reached through the B0 table and from the pad driver's C++.
 */

    .set noreorder
    .set noat

    .section .text.padpatch, "ax", @progbits

/* -------------------------------------------------------------------------- */
/* B + 0x000 -- B0(5Bh) ChangeClearPad, the anchor.                           */
/* -------------------------------------------------------------------------- */

/*
 * PAD-2c's flag, unchanged in behaviour: returns the previous value, stores the
 * new one. Assembly rather than C++ only because the whole region must sit at
 * fixed offsets from this entry point (PATCH-1).
 */
    .globl psxChangeClearPad
    .type psxChangeClearPad, @function
psxChangeClearPad:
    lui     $t0, %hi(psxPortPadClearWord)
    lw      $v0, %lo(psxPortPadClearWord)($t0)
    jr      $ra
    sw      $a0, %lo(psxPortPadClearWord)($t0)
    .size psxChangeClearPad, . - psxChangeClearPad

/* -------------------------------------------------------------------------- */
/* X -- the pad exception routine (PATCH-5), in the first gap.                */
/* -------------------------------------------------------------------------- */

/*
 * Called from the installed hook at C0(06h) + 0x70 on every exception while
 * PAD-7's driver is set up. Register budget is $at/$v0/$v1/$ra only -- nothing
 * else is saved yet (PATCH-3).
 *
 * Layout is contract: $v1 holds the I/O base from + 0x08 because the game's
 * replacement block enters at + 0x28 assuming it, and + 0x3C is where that block
 * jumps back to deliver.
 *
 * The deliver path acknowledges IRQ7 and returns to the handler, letting the
 * chains run -- the frame poll (PAD-6/PAD-8) is what fills the driver's
 * destination, so there is no per-interrupt receive engine to run here. That is
 * a deliberate deviation from the reference's TCB-restore fast exit, recorded in
 * PATCH-5: our driver never unmasks IRQ7, so this path is reachable only after a
 * game unmasks it, and returning through the ordinary exception exit keeps the
 * SR/`rfe` bookkeeping correct instead of copying an exit whose SR handling the
 * reference analysis left unread.
 */
    .globl psxPadExceptionRoutine
    .type psxPadExceptionRoutine, @function
psxPadExceptionRoutine:
    lui     $v0, %hi(psxPadHookArmedWord)           /* X + 0x00 */
    lw      $v0, %lo(psxPadHookArmedWord)($v0)
    lui     $v1, 0x1F80                             /* X + 0x08: contract slot */
    beqz    $v0, 9f
    nop
    lw      $v0, 0x1070($v1)                        /* X + 0x14: I_STAT */
    nop
    andi    $v0, $v0, 0x80
    beqz    $v0, 9f
    nop
    /* X + 0x28: the five words games replace (PATCH-5). */
    .globl psxPadExceptionMaskCheck
psxPadExceptionMaskCheck:
    lw      $v0, 0x1074($v1)                        /* I_MASK */
    nop
    andi    $v0, $v0, 0x80
    beqz    $v0, 9f
    nop                                             /* X + 0x38: stays a NOP */
    /* X + 0x3C: deliver -- acknowledge IRQ7 (I_STAT = ~bit) and fall out. */
    .globl psxPadExceptionDeliver
psxPadExceptionDeliver:
    addiu   $v0, $zero, -0x81                       /* 0xFFFFFF7F */
    sw      $v0, 0x1070($v1)
9:
    jr      $ra
    nop
    .size psxPadExceptionRoutine, . - psxPadExceptionRoutine

/* -------------------------------------------------------------------------- */
/* B + 0x594 -- the eleven NOP-able words (PATCH-6), inside the tick's tail.  */
/* -------------------------------------------------------------------------- */

    .org 0x590

/*
 * Called at the end of every frame poll (PAD-6). The block proper is the final
 * deselect and its read-settle -- redundant with pollPort's own per-port
 * deselect, which is exactly what makes it removable: a game that drives the
 * port itself NOPs all eleven words and the poll stays correct. Branch-free,
 * entered and left only by fall-through, and nothing after it depends on a
 * value it computes.
 */
    .globl psxPadTickTail
    .type psxPadTickTail, @function
psxPadTickTail:
    lui     $a0, 0x1F80                             /* B + 0x590: before the block */
    .globl psxPadTickTailBlock
psxPadTickTailBlock:                                /* B + 0x594 */
    sh      $zero, 0x104A($a0)
    lw      $v0, 0x1044($a0)
    lw      $v0, 0x1044($a0)
    lw      $v0, 0x1044($a0)
    sh      $zero, 0x104A($a0)
    lw      $v0, 0x1044($a0)
    lw      $v0, 0x1044($a0)
    lw      $v0, 0x1044($a0)
    sh      $zero, 0x104A($a0)
    lw      $v0, 0x1044($a0)
    lw      $v0, 0x1044($a0)
    jr      $ra                                     /* B + 0x5C0: past the block */
    nop
    .size psxPadTickTail, . - psxPadTickTail

/* -------------------------------------------------------------------------- */
/* B + 0x884 / B + 0x894 -- the arm and disarm leaves (PATCH-7).              */
/* -------------------------------------------------------------------------- */

    .org 0x884

/*
 * Called directly by games, with interrupts live, to fence the kernel poll off
 * around their own transfers. The flag is PAD-4c's enable -- the same word the
 * frame tick consults -- so these are the poll gate, not a new mechanism.
 */
    .globl psxPadPollArm
    .type psxPadPollArm, @function
psxPadPollArm:
    addiu   $t6, $zero, 1
    lui     $at, %hi(psxPadEnabledWord)
    jr      $ra
    sw      $t6, %lo(psxPadEnabledWord)($at)
    .size psxPadPollArm, . - psxPadPollArm

    .globl psxPadPollDisarm
    .type psxPadPollDisarm, @function
psxPadPollDisarm:                                   /* B + 0x894 */
    lui     $at, %hi(psxPadEnabledWord)
    jr      $ra
    sw      $zero, %lo(psxPadEnabledWord)($at)
    .size psxPadPollDisarm, . - psxPadPollDisarm

/* -------------------------------------------------------------------------- */
/* B + 0x9C8 -- the detour site (PATCH-8), the exchange's control strobe.     */
/* -------------------------------------------------------------------------- */

    .org 0x9C0

/*
 * PAD-6a's acknowledge strobe -- control |= 0x0010 -- as the five-word window a
 * game may replace with a jalr into its own SIO handling. The first word is the
 * one the game copies into its trampoline and re-executes there, so it must be
 * a single position-independent instruction; `lui` of the I/O base is that, and
 * it leaves the trampoline free to clobber $a0, which the ABI already allows.
 *
 * $ra is parked before the window and reloaded after it, never trusted across
 * it: the game's detour enters through a `jalr`, which repoints $ra into the
 * window itself -- a `jr $ra` after the window would loop on the spot (it did;
 * PATCH-8 records the constraint). A static slot is enough because the strobe
 * runs only inside the exception handler, where nothing can nest.
 */
    .globl psxPadControlAck
    .type psxPadControlAck, @function
psxPadControlAck:
    lui     $t0, %hi(psxPadControlRaSlot)           /* B + 0x9C0 */
    sw      $ra, %lo(psxPadControlRaSlot)($t0)
    .globl psxPadControlAckWindow
psxPadControlAckWindow:
    lui     $a0, 0x1F80                             /* B + 0x9C8: the displaced word */
    lhu     $v0, 0x104A($a0)
    nop
    ori     $v0, $v0, 0x0010
    sh      $v0, 0x104A($a0)
    lui     $t0, %hi(psxPadControlRaSlot)           /* B + 0x9DC: past the window */
    lw      $ra, %lo(psxPadControlRaSlot)($t0)
    nop
    jr      $ra
    nop
    .size psxPadControlAck, . - psxPadControlAck
