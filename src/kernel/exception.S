/*
 * Exception vector installation.
 *
 * Implements docs/spec/02-syscall-layer.md, SYS-10.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .text, "ax", @progbits

/* kernelExceptionHandler now lives in src/kernel/exception_entry.S. */

/*
 * The template installed at both exception vectors.
 *
 * $k0 is the only register this may touch. An exception interrupts arbitrary
 * code, and every register except $k0/$k1 belongs to that code -- the ABI
 * reserves these two for exactly this reason. Clobbering, say, $t0 here would
 * corrupt whatever the interrupted program had in it.
 */
    .section .rodata, "a", @progbits
    .align 2
    .globl kExceptionTrampoline
kExceptionTrampoline:
    lui     $k0, %hi(kernelExceptionHandler)
    addiu   $k0, $k0, %lo(kernelExceptionHandler)
    jr      $k0
    nop
kExceptionTrampolineEnd:

    .section .text, "ax", @progbits

/*
 * C0(07h) -- install the exception vectors.
 *
 * The same trampoline goes to both 0x00000000 and 0x00000080. The R3000A takes
 * most exceptions to 0x80, but a few paths land at 0x00, and having both point
 * at the handler means an unexpected vector is still recoverable.
 */
    .globl installExceptionVectors
    .type installExceptionVectors, @function
installExceptionVectors:
    addiu   $sp, $sp, -0x18
    sw      $ra, 0x14($sp)

    la      $t0, kExceptionTrampoline
    li      $t1, PSX_VECTOR_RESET
    li      $t2, PSX_TRAMPOLINE_SIZE
1:  lw      $t3, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -4
    sw      $t3, 0($t1)
    bne     $t2, $zero, 1b
    addiu   $t1, $t1, 4

    la      $t0, kExceptionTrampoline
    li      $t1, PSX_VECTOR_EXCEPTION
    li      $t2, PSX_TRAMPOLINE_SIZE
2:  lw      $t3, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -4
    sw      $t3, 0($t1)
    bne     $t2, $zero, 2b
    addiu   $t1, $t1, 4

    /*
     * The vectors were just written as data. Until the instruction cache is
     * invalidated, a fetch from 0x80 may still return whatever was cached for
     * that address earlier in boot.
     *
     * SYS-11b: reached through A0(44h) rather than by name. flushCache is in ROM
     * and must stay there to run uncached (SYS-10), and this code is in the
     * relocated kernel -- `jal` cannot cross between the two, and the linker
     * silently wraps the target rather than saying so. The vector is in low
     * memory, so `jalr` reaches it, and the trampoline crosses into ROM with
     * `lui`/`addiu`/`jr`.
     */
    li      $t0, PSX_VECTOR_A0
    jalr    $t0
    addiu   $t1, $zero, 0x44        /* delay slot: A0(44h) = flushCache */

    lw      $ra, 0x14($sp)
    addiu   $sp, $sp, 0x18
    jr      $ra
    nop
    .size installExceptionVectors, . - installExceptionVectors
