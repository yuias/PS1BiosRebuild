/*
 * Exception entry and exit.
 *
 * Implements docs/spec/09-exception-entry.md.
 *
 * Assembly throughout, because the whole job is to capture every register exactly as
 * the interrupted code left it. Like src/lib/setjmp.S this file is verified statically
 * by tools/checkimage.py rather than by tests/ -- see EXC-9.
 *
 * Kernel-resident: the handler is reached through a vector in low RAM and belongs to
 * the relocated image, unlike the ROM-resident A-functions.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .text, "ax", @progbits

/* -------------------------------------------------------------------------- */
/* Cause/EPC read helper.                                                     */
/* -------------------------------------------------------------------------- */

/*
 * Returns Cause in $v0 and EPC in $v1.
 *
 * A separate leaf so the handler can obtain both with one `jal` at a point where it
 * has already saved $v0/$v1/$ra but not yet the rest -- reading them inline would need
 * a scratch register the handler does not have.
 */
    .globl kernelReadCauseEpc
    .type kernelReadCauseEpc, @function
kernelReadCauseEpc:
    mfc0    $v0, $PSX_COP0_CAUSE
    mfc0    $v1, $PSX_COP0_EPC
    jr      $ra
    nop
    .size kernelReadCauseEpc, . - kernelReadCauseEpc

/* -------------------------------------------------------------------------- */
/* C0(06h) -- the exception handler.                                          */
/* -------------------------------------------------------------------------- */

    .globl kernelExceptionHandler
    .type kernelExceptionHandler, @function
kernelExceptionHandler:
    /*
     * PATCH-2: everything up to +0x38 is byte-fixed. libpad copies this exact image
     * over the handler head without looking first (docs/spec/47 has the word list),
     * so the entry *is* the post-patch image and the copy is idempotent. That is why
     * the PCB pointer is reached as 0x100 + 8 rather than as a direct 0x108, why the
     * dead Cause read at +0x30 exists, and why the two leading NOPs may not go.
     *
     * Only $k0 and $k1 may be touched until the interrupted thread's registers are
     * safely stored, so the current thread is reached through two indirections rather
     * than by caching a base address: PCB pointer -> PCB -> TCB.
     */
    nop                                 /* +0x00: patch slack */
    nop
    addiu   $k0, $zero, 0x100           /* +0x08: 0x100 + 8 = PSX_EXC_PCB_PTR */
    lw      $k0, 8($k0)
    nop
    lw      $k0, 0($k0)
    nop
    addi    $k0, $k0, PSX_TCB_REGS

    /* $at, $v0, $v1 and $ra first: the helper call below needs all four free. */
    sw      $at, 1 * 4($k0)
    sw      $v0, 2 * 4($k0)
    sw      $v1, 3 * 4($k0)
    sw      $ra, 31 * 4($k0)

    mfc0    $v0, $PSX_COP0_CAUSE        /* +0x30: dead -- the helper rereads it */
    nop

    jal     kernelReadCauseEpc          /* +0x38 */
    nop
    /* $v0 = Cause, $v1 = EPC */

    /*
     * EXC-4: an interrupt that landed on a GTE command has its EPC advanced past the
     * command. Inference for why, not established fact: the command has probably
     * already been issued to the coprocessor, so resuming at it would issue it twice.
     */
    andi    $v0, $v0, PSX_CAUSE_EXCCODE_LOW
    bnez    $v0, 1f                     /* not an interrupt -> no fixup */
    nop
    lw      $v0, 0($v1)                 /* the instruction at EPC */
    nop
    srl     $v0, $v0, 24
    andi    $v0, $v0, 0xFE
    addiu   $at, $zero, PSX_COP2_OP_TAG
    bne     $v0, $at, 1f
    nop
    addi    $v1, $v1, 4
1:
    sw      $v1, PSX_SAVE_EPC($k0)      /* +0x6C */

    /*
     * PATCH-3/4: sixteen NOP slots between the EPC store and the bulk saves, exactly
     * as the reference keeps them. The first four are the hook slot: PAD-7's setup
     * writes lui/addiu/jalr to the pad exception routine here, games read the pair
     * back to find it, and their uninstall writes the NOPs back. Both states must
     * run, which is what these being NOPs guarantees. +0x7C is the jalr's delay
     * slot. Only $at/$v0/$v1/$ra and EPC are saved at this point, so the callee may
     * touch nothing else (PATCH-5's register budget).
     */
    .globl kernelExceptionHookSlot
kernelExceptionHookSlot:
    nop                                 /* +0x70 */
    nop
    nop
    nop                                 /* +0x7C: delay slot, stays a NOP */
    nop                                 /* +0x80: the installed call returns here */
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop
    nop

    /* Everything else. $zero's slot is deliberately left alone. */
    .globl kernelExceptionBulkSave
kernelExceptionBulkSave:
    sw      $a0, 4 * 4($k0)             /* +0xB0 */
    sw      $a1, 5 * 4($k0)
    sw      $a2, 6 * 4($k0)
    sw      $a3, 7 * 4($k0)
    sw      $t0, 8 * 4($k0)
    sw      $t1, 9 * 4($k0)
    sw      $t2, 10 * 4($k0)
    sw      $t3, 11 * 4($k0)
    sw      $t4, 12 * 4($k0)
    sw      $t5, 13 * 4($k0)
    sw      $t6, 14 * 4($k0)
    sw      $t7, 15 * 4($k0)
    sw      $s0, 16 * 4($k0)
    sw      $s1, 17 * 4($k0)
    sw      $s2, 18 * 4($k0)
    sw      $s3, 19 * 4($k0)
    sw      $s4, 20 * 4($k0)
    sw      $s5, 21 * 4($k0)
    sw      $s6, 22 * 4($k0)
    sw      $s7, 23 * 4($k0)
    sw      $t8, 24 * 4($k0)
    sw      $t9, 25 * 4($k0)
    sw      $k1, 27 * 4($k0)
    sw      $gp, 28 * 4($k0)
    sw      $sp, 29 * 4($k0)
    sw      $fp, 30 * 4($k0)

    mfc0    $a0, $PSX_COP0_SR
    nop
    sw      $a0, PSX_SAVE_SR($k0)
    mfc0    $a0, $PSX_COP0_CAUSE
    nop
    sw      $a0, PSX_SAVE_CAUSE($k0)    /* saved for handlers; never restored */
    mfhi    $a0
    nop
    sw      $a0, PSX_SAVE_HI($k0)
    mflo    $a0
    nop
    sw      $a0, PSX_SAVE_LO($k0)

    /*
     * EXC-5: run the chain on the handler's own stack. The interrupted thread might
     * have been one push away from overflowing, and an exception is precisely when
     * that must not matter.
     */
    la      $sp, psxExceptionStackTop
    lw      $sp, 0($sp)
    nop
    move    $fp, $sp

    /* ---- EXC-6: walk all four chains ------------------------------------- */

    la      $s3, PSX_EXC_CHAIN_TABLE_PTR
    lw      $s3, 0($s3)
    nop
    addi    $s4, $s3, PSX_EXC_CHAIN_TABLE_BYTES

2:  /* per chain */
    lw      $s6, 0($s3)
    nop
    beqz    $s6, 5f
    nop

3:  /* per node */
    lw      $s1, PSX_EXC_NODE_VERIFIER($s6)
    lw      $s0, PSX_EXC_NODE_HANDLER($s6)
    beqz    $s1, 4f
    nop
    jalr    $s1
    nop
    /* A zero result means "not mine", and the handler is skipped. */
    beqz    $v0, 4f
    nop
    beqz    $s0, 4f
    move    $a0, $v0                    /* the verifier's result is the argument */
    jalr    $s0
    nop

4:  /* next node */
    lw      $s6, PSX_EXC_NODE_NEXT($s6)
    nop
    bnez    $s6, 3b
    nop

5:  /* next chain */
    addi    $s3, $s3, PSX_EXC_CHAIN_STRIDE
    bne     $s4, $s3, 2b
    nop

    /*
     * EXC-6 note: there is deliberately no early exit above. Every node of all four
     * chains runs on every exception -- the chains are priority levels, not
     * alternatives, and stopping early would change which handlers observe an event.
     */

    /* ---- EXC-7: leave through the exit buffer ----------------------------- */

    /*
     * The equivalent of longjmp(*exitBuffer, 1). By default the buffer sends control
     * straight into kernelReturnFromException with a fresh stack; software can point
     * it elsewhere with B0(19h).
     */
    la      $a0, psxExceptionExitBuffer
    lw      $a0, 0($a0)
    nop
    lw      $ra, 0x00($a0)
    lw      $sp, 0x04($a0)
    lw      $fp, 0x08($a0)
    lw      $s0, 0x0C($a0)
    lw      $s1, 0x10($a0)
    lw      $s2, 0x14($a0)
    lw      $s3, 0x18($a0)
    lw      $s4, 0x1C($a0)
    lw      $s5, 0x20($a0)
    lw      $s6, 0x24($a0)
    lw      $s7, 0x28($a0)
    lw      $gp, 0x2C($a0)
    jr      $ra
    addiu   $v0, $zero, 1               /* the longjmp value */
    .size kernelExceptionHandler, . - kernelExceptionHandler

/* -------------------------------------------------------------------------- */
/* B0(17h) -- ReturnFromException.                                            */
/* -------------------------------------------------------------------------- */

    .globl kernelReturnFromException
    .type kernelReturnFromException, @function
kernelReturnFromException:
    /*
     * Re-derives the TCB rather than trusting a register. Whatever jumped here came
     * through the exit buffer, which does not carry $k0, and software may have
     * redirected that buffer through arbitrary code.
     */
    addiu   $k0, $zero, PSX_EXC_PCB_PTR
    lw      $k0, 0($k0)
    nop
    lw      $k0, 0($k0)
    nop
    addi    $a0, $k0, PSX_TCB_REGS

    lw      $v0, PSX_SAVE_LO($a0)
    nop
    mtlo    $v0
    lw      $v0, PSX_SAVE_HI($a0)
    nop
    mthi    $v0
    lw      $v0, PSX_SAVE_SR($a0)
    nop
    mtc0    $v0, $PSX_COP0_SR
    nop

    /* Cause is not restored: it is read-only status, saved only for handlers. */

    lw      $v0, 2 * 4($a0)
    lw      $v1, 3 * 4($a0)
    lw      $a1, 5 * 4($a0)
    lw      $a2, 6 * 4($a0)
    lw      $a3, 7 * 4($a0)
    lw      $t0, 8 * 4($a0)
    lw      $t1, 9 * 4($a0)
    lw      $t2, 10 * 4($a0)
    lw      $t3, 11 * 4($a0)
    lw      $t4, 12 * 4($a0)
    lw      $t5, 13 * 4($a0)
    lw      $t6, 14 * 4($a0)
    lw      $t7, 15 * 4($a0)
    lw      $s0, 16 * 4($a0)
    lw      $s1, 17 * 4($a0)
    lw      $s2, 18 * 4($a0)
    lw      $s3, 19 * 4($a0)
    lw      $s4, 20 * 4($a0)
    lw      $s5, 21 * 4($a0)
    lw      $s6, 22 * 4($a0)
    lw      $s7, 23 * 4($a0)
    lw      $t8, 24 * 4($a0)
    lw      $t9, 25 * 4($a0)
    lw      $k1, 27 * 4($a0)
    lw      $gp, 28 * 4($a0)
    lw      $sp, 29 * 4($a0)
    lw      $fp, 30 * 4($a0)
    lw      $ra, 31 * 4($a0)
    lw      $at, 1 * 4($a0)

    /*
     * EPC into $k0, then $a0 last since it is the base register. Nothing may use $k0
     * as scratch from here on.
     */
    lw      $k0, PSX_SAVE_EPC($a0)
    nop
    lw      $a0, 4 * 4($a0)
    nop

    /*
     * `rfe` belongs in the delay slot: it pops Status's kernel-mode and
     * interrupt-enable stack, and placing it here makes the pop coincide with the
     * return to EPC.
     *
     * Emitted as a raw word because clang's MIPS-I assembler does not know the
     * mnemonic -- it suggests `rem`. The encoding is COP0 (opcode 0x10) with the CO
     * bit set and funct 0x10, and tools/checkimage.py asserts this exact word is in
     * the delay slot so a future toolchain change cannot silently drop it.
     */
    jr      $k0
    .word   0x42000010                  /* rfe */
    .size kernelReturnFromException, . - kernelReturnFromException

/* -------------------------------------------------------------------------- */
/* B0(18h) / B0(19h) -- choose the exit path.                                  */
/* -------------------------------------------------------------------------- */

    .globl kernelSetCustomExitFromException
    .type kernelSetCustomExitFromException, @function
kernelSetCustomExitFromException:
    la      $t0, psxExceptionExitBuffer
    jr      $ra
    sw      $a0, 0($t0)
    .size kernelSetCustomExitFromException, . - kernelSetCustomExitFromException

    .globl kernelSetDefaultExitFromException
    .type kernelSetDefaultExitFromException, @function
kernelSetDefaultExitFromException:
    la      $t0, psxExceptionExitBuffer
    la      $t1, psxDefaultExitBuffer
    jr      $ra
    sw      $t1, 0($t0)
    .size kernelSetDefaultExitFromException, . - kernelSetDefaultExitFromException
