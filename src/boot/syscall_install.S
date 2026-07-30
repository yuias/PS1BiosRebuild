/*
 * Installers for the syscall vectors and the A0 jump table.
 *
 * Implements docs/spec/02-syscall-layer.md, SYS-5 and SYS-9.
 *
 * Both live in ROM. installSyscallVectors is published as A0(45h) and so must
 * remain callable after boot; installA0Table is only reachable from the boot
 * path, but keeping the pair together makes the ownership obvious -- the A0
 * table's contents are a ROM asset, so ROM installs them.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .text.rom, "ax", @progbits

/*
 * A0(45h) -- copy the three dispatcher trampolines to 0xA0/0xB0/0xC0.
 *
 * The source is read through the uncached alias. During boot the kernel has just
 * been written to RAM uncached, so the cache holds nothing for those addresses;
 * a cached read could return a line left over from earlier in boot rather than
 * the trampolines that were just placed there.
 */
    .globl installSyscallVectors
    .type installSyscallVectors, @function
installSyscallVectors:
    addiu   $sp, $sp, -0x18
    sw      $ra, 0x14($sp)

    la      $t0, trampolineA0
    li      $t4, PSX_KSEG1_BASE
    or      $t0, $t0, $t4
    li      $t1, PSX_VECTOR_A0
    li      $t2, PSX_TRAMPOLINE_SIZE * 3
1:  lw      $t3, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -4
    sw      $t3, 0($t1)
    bne     $t2, $zero, 1b
    addiu   $t1, $t1, 4

    /*
     * The trampolines were stored as data but will be fetched as instructions,
     * so the instruction cache has to be invalidated before anyone calls them.
     */
    jal     flushCache
    nop

    lw      $ra, 0x14($sp)
    addiu   $sp, $sp, 0x18
    jr      $ra
    nop
    .size installSyscallVectors, . - installSyscallVectors

/*
 * Copy the A0 master table from ROM to 0x200.
 *
 * The length comes from PSX_A0_COUNT, and a build-time assertion in the link
 * script checks the master is exactly that long. The v4.x reference ROMs use a
 * literal end address that is one word past the table and overwrite the first
 * word of the kernel image at 0x500; deriving the count avoids that class of
 * mistake entirely.
 */
    .globl installA0Table
    .type installA0Table, @function
installA0Table:
    la      $t0, kA0Master
    li      $t1, PSX_A0_TABLE
    li      $t2, PSX_A0_COUNT
1:  lw      $t3, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -1
    sw      $t3, 0($t1)
    bne     $t2, $zero, 1b
    addiu   $t1, $t1, 4

    /* Table entries are read with `lw`, never fetched. No flush needed. */
    jr      $ra
    nop
    .size installA0Table, . - installA0Table
