/*
 * Boot status (POST) reporting.
 *
 * Implements docs/spec/01-boot-sequence.md, BOOT-12.
 *
 * ROM-resident because it must stay callable from the earliest point the
 * Expansion 2 window is programmed, which is well before the kernel exists, and
 * because it must keep working if the kernel has wedged.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .text.rom, "ax", @progbits

/*
 * void postCode(uint32_t code)
 *
 * Leaf function, touches only $t0/$t1 and needs no stack, so it is safe to call
 * from anywhere including an exception path.
 */
    .globl postCode
    .type postCode, @function
postCode:
    li      $t0, PSX_POST_REGISTER
    andi    $t1, $a0, 0xFF
    jr      $ra
    sb      $t1, 0($t0)
    .size postCode, . - postCode
