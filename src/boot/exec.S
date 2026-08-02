/*
 * A0(43h) -- run a loaded program and come back.
 *
 * Implements docs/spec/43-program-loader.md, LOAD-5 and LOAD-5a.
 *
 * Assembly because almost all of it is register manipulation C cannot express: writing
 * $sp, $fp and $gp, calling through a word out of memory, and getting the three back
 * afterwards. The one part that is ordinary logic -- zeroing the BSS -- is
 * psxExecZeroBss in src/boot/loader.cpp, so tests/ can reach it.
 *
 * LOAD-5: the saves live in the caller's header rather than on a stack, which is why a
 * nested psxExec on one header destroys the outer one's return path. Reproduced.
 *
 * ROM-resident, and it has to be: it calls into the loader's own translation unit and a
 * `jal` cannot cross regions (SYS-11).
 */

    .set noreorder
    .set noat

    .section .text.rom, "ax", @progbits

    .globl psxExec
    .type psxExec, @function
psxExec:
    /*
     * $a0 = the header, $a1/$a2 = the two arguments the program is given.
     *
     * The five saves go in first, before anything can move $sp: the header is the only
     * place they live and psxExecZeroBss is a call.
     */
    sw      $s0, 0x38($a0)
    sw      $ra, 0x34($a0)
    sw      $sp, 0x28($a0)
    sw      $fp, 0x2c($a0)
    sw      $gp, 0x30($a0)

    /* $s0 holds the header across the program, which is why $s0 is the one saved. */
    move    $s0, $a0

    addiu   $sp, $sp, -0x18
    sw      $a1, 0x10($sp)
    sw      $a2, 0x14($sp)
    jal     psxExecZeroBss
    move    $a0, $s0
    lw      $a1, 0x10($sp)
    lw      $a2, 0x14($sp)
    addiu   $sp, $sp, 0x18

    /* LOAD-5: only when s_addr is set. A header with none keeps the caller's stack. */
    lw      $t0, 0x20($s0)
    nop
    beqz    $t0, 1f
    lw      $t1, 0x24($s0)
    addu    $t0, $t0, $t1
    move    $sp, $t0
    move    $fp, $sp
1:
    lw      $t0, 0x00($s0)              /* pc0 */
    lw      $gp, 0x04($s0)              /* gp0 */
    move    $a0, $a1
    jalr    $t0                         /* a call, not a jump -- LOAD-5 */
    move    $a1, $a2

    /*
     * And back. $s1-$s7 are not restored because the reference does not save them, so a
     * program that returns leaves them wherever it left them.
     */
    lw      $ra, 0x34($s0)
    lw      $sp, 0x28($s0)
    lw      $fp, 0x2c($s0)
    lw      $gp, 0x30($s0)
    lw      $s0, 0x38($s0)
    jr      $ra
    addiu   $v0, $zero, 1
    .size psxExec, . - psxExec
