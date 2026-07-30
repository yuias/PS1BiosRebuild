/*
 * C0(1Ch) -- point the A0 table's file and character I/O slots at the kernel's
 * B0 implementations.
 *
 * Implements docs/spec/02-syscall-layer.md, SYS-7.
 *
 * The A0 and B0 tables deliberately share implementations for these functions:
 * A0(00h) *is* B0(32h). Rather than duplicate the pointers, the B0 table is the
 * single source and its entries are copied across.
 *
 * The function has to exist even though the same result could be baked into the
 * A0 master at build time, because software calls it directly to undo its own
 * patches to those slots.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

/* B0 slots that own the shared implementations. */
#define B0_FILE_FIRST 0x32
#define B0_FILE_COUNT 0x0A
#define B0_CHAR_FIRST 0x3C
#define B0_CHAR_COUNT 0x04

/* A0 slots they are published under. */
#define A0_FILE_FIRST 0x00
#define A0_CHAR_FIRST 0x3B

    .section .text, "ax", @progbits

    .globl adjustA0Table
    .type adjustA0Table, @function
adjustA0Table:
    /*
     * $t0 source, $t1 destination, $t2 remaining words, $t3 scratch.
     * Both copies are short and word-aligned; no need for anything cleverer.
     */
    la      $t0, kB0Table + B0_FILE_FIRST * 4
    li      $t1, PSX_A0_TABLE + A0_FILE_FIRST * 4
    li      $t2, B0_FILE_COUNT
1:  lw      $t3, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -1
    sw      $t3, 0($t1)
    bne     $t2, $zero, 1b
    addiu   $t1, $t1, 4

    la      $t0, kB0Table + B0_CHAR_FIRST * 4
    li      $t1, PSX_A0_TABLE + A0_CHAR_FIRST * 4
    li      $t2, B0_CHAR_COUNT
2:  lw      $t3, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -1
    sw      $t3, 0($t1)
    bne     $t2, $zero, 2b
    addiu   $t1, $t1, 4

    /*
     * No cache flush: the A0 table is data that the dispatcher loads with `lw`,
     * not instructions that get fetched.
     */
    jr      $ra
    nop
    .size adjustA0Table, . - adjustA0Table
