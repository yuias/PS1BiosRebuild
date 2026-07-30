/*
 * printf, as reached from the relocated kernel.
 *
 * Implements docs/spec/25-printf.md, PRN-11a.
 *
 * printf is A0(3Fh) and therefore ROM-resident (SYS-10); the kernel cannot `jal` at it
 * (SYS-11). Everywhere else that boundary is crossed with a C wrapper holding inline
 * asm, but printf is variadic and a wrapper would have to know how many arguments there
 * are in order to pass them on.
 *
 * So this is a tail jump and not a call: $a0-$a3 and the stack are left exactly as the
 * caller set them up, $ra still points at the caller, and printf returns straight there.
 * That is the same three instructions the reference uses at 0x6AE0, and it is why the
 * reference can call printf from kernel code at all.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .text, "ax", @progbits

    .globl psxKernelPrintf
    .type psxKernelPrintf, @function
psxKernelPrintf:
    /* $t0/$t1 are the dispatcher's scratch (SYS-4), so clobbering them is expected. */
    addiu   $t0, $zero, PSX_VECTOR_A0
    jr      $t0
    addiu   $t1, $zero, 0x3F
    .size psxKernelPrintf, . - psxKernelPrintf
