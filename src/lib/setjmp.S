/*
 * Non-local jumps, A0(13h) and A0(14h).
 *
 * Implements docs/spec/08-setjmp-longjmp.md.
 *
 * Assembly rather than C++ because the whole point is to capture and restore specific
 * registers; a compiler would have its own opinion about which of them are live. That
 * also means this file is the one part of src/lib/ that tests/ cannot build, so its
 * correctness is checked statically by tools/checkimage.py -- see JMP-6.
 *
 * ROM-resident, like the other A-functions.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

/*
 * Buffer offsets. These are the interface: code compiled against the original SDK may
 * touch individual slots, and callers size their own storage from the total.
 */
#define JB_RA 0x00
#define JB_SP 0x04
#define JB_FP 0x08
#define JB_S0 0x0C
#define JB_S1 0x10
#define JB_S2 0x14
#define JB_S3 0x18
#define JB_S4 0x1C
#define JB_S5 0x20
#define JB_S6 0x24
#define JB_S7 0x28
#define JB_GP 0x2C
#define JB_SIZE 0x30

    .section .text.rom, "ax", @progbits

/*
 * int32_t psxSetjmp(PsxJmpBuf buf)
 *
 * Saves the o32 callee-saved set plus $ra and $gp. Caller-saved registers are
 * deliberately absent: a caller cannot expect them to survive any call, so there is
 * nothing to restore.
 *
 * Status, $hi and $lo are not saved either -- JMP-4. That is a documented limitation,
 * not an omission to fix: restoring an interrupt mask the caller changed after the
 * setjmp would break more than it fixes.
 */
    .globl psxSetjmp
    .type psxSetjmp, @function
psxSetjmp:
    sw      $ra, JB_RA($a0)
    sw      $sp, JB_SP($a0)
    sw      $fp, JB_FP($a0)
    sw      $s0, JB_S0($a0)
    sw      $s1, JB_S1($a0)
    sw      $s2, JB_S2($a0)
    sw      $s3, JB_S3($a0)
    sw      $s4, JB_S4($a0)
    sw      $s5, JB_S5($a0)
    sw      $s6, JB_S6($a0)
    sw      $s7, JB_S7($a0)
    sw      $gp, JB_GP($a0)
    jr      $ra
    move    $v0, $zero
    .size psxSetjmp, . - psxSetjmp

/*
 * void psxLongjmp(PsxJmpBuf buf, int32_t value)
 *
 * Restores the buffer and returns through the saved $ra, so control resumes where the
 * matching psxSetjmp returned.
 *
 * $v0 is set from $a1 without the standard's zero-to-one fixup (JMP-3), so
 * psxLongjmp(buf, 0) makes the setjmp call site see 0 and take its "called directly"
 * path. Reproduced from the reference.
 *
 * $a1 is read before the loads so that nothing depends on load ordering; $a1 is
 * caller-saved and none of the restored registers alias it, but keeping the move first
 * makes that independent of the register numbering.
 */
    .globl psxLongjmp
    .type psxLongjmp, @function
psxLongjmp:
    move    $v0, $a1
    lw      $ra, JB_RA($a0)
    lw      $sp, JB_SP($a0)
    lw      $fp, JB_FP($a0)
    lw      $s0, JB_S0($a0)
    lw      $s1, JB_S1($a0)
    lw      $s2, JB_S2($a0)
    lw      $s3, JB_S3($a0)
    lw      $s4, JB_S4($a0)
    lw      $s5, JB_S5($a0)
    lw      $s6, JB_S6($a0)
    lw      $s7, JB_S7($a0)
    lw      $gp, JB_GP($a0)
    jr      $ra
    nop                     /* nothing useful to schedule into the delay slot */
    .size psxLongjmp, . - psxLongjmp

/* JMP-2: the buffer must stay twelve words, matching <psx/setjmp.hpp>. */
    .ifne JB_SIZE - (PSX_JMPBUF_WORDS * 4)
    .error "jmp_buf layout does not match PSX_JMPBUF_WORDS"
    .endif
