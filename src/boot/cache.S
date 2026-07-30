/*
 * A0(44h) -- flush the instruction cache.
 *
 * This function is ROM-resident on purpose, and not by convenience.
 *
 * Invalidating the instruction cache means writing its tag array with
 * Status.IsC set, which makes every store land in the cache instead of memory.
 * Code doing that cannot itself be running from a cached address: it would be
 * invalidating the lines it is being fetched from. ROM is mapped at 0xBFCxxxxx,
 * which is kseg1 and therefore never cached, so a routine living here is safe.
 * The reference ROMs place A0(44h) in ROM for the same reason.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .text.rom, "ax", @progbits

    .globl flushCache
    .type flushCache, @function
flushCache:
    /*
     * Interrupts must be off for the duration: an exception taken while IsC is
     * set would vector into code that cannot be fetched correctly.
     */
    mfc0    $t0, $PSX_COP0_SR
    nop
    mtc0    $zero, $PSX_COP0_SR
    nop

    /*
     * Drain the write buffer first. Callers typically arrive here having just
     * written instructions as data; once IsC is set our stores go to the cache
     * array and stop pushing anything through the buffer, so anything still
     * pending would sit there across the whole invalidation. An uncached load
     * forces it out.
     */
    li      $t1, PSX_KSEG1_BASE
    lw      $t2, 0($t1)
    nop

    li      $t1, PSX_BIU_CONFIG
    li      $t2, PSX_BIU_TAGTEST_ICACHE
    sw      $t2, 0($t1)

    li      $t2, PSX_SR_ISC
    mtc0    $t2, $PSX_COP0_SR
    nop
    nop

    /* One store per 16-byte line marks that line invalid. */
    move    $t2, $zero
    li      $t3, PSX_CACHE_ARRAY_SIZE - PSX_CACHE_BLOCK_SIZE
1:  sw      $zero, 0x00($t2)
    sw      $zero, 0x10($t2)
    sw      $zero, 0x20($t2)
    sw      $zero, 0x30($t2)
    sw      $zero, 0x40($t2)
    sw      $zero, 0x50($t2)
    sw      $zero, 0x60($t2)
    sw      $zero, 0x70($t2)
    bne     $t2, $t3, 1b
    addi    $t2, $t2, PSX_CACHE_BLOCK_SIZE

    mtc0    $zero, $PSX_COP0_SR
    nop

    li      $t2, PSX_BIU_OPERATIONAL
    sw      $t2, 0($t1)

    /* Restore the caller's interrupt state, whatever it was. */
    mtc0    $t0, $PSX_COP0_SR
    nop
    jr      $ra
    nop
    .size flushCache, . - flushCache
