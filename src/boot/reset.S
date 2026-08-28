/*
 * Reset entry and early boot for the PSX BIOS.
 *
 * Implements docs/spec/01-boot-sequence.md, stages 1 through 5.
 *
 * Everything in this file runs from kseg1 (uncached ROM) with no stack, so it
 * must be assembly and must not call anything. `.set noreorder` is on
 * throughout: delay slots are written out explicitly because several of the
 * sequences here depend on exact instruction placement.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

/*
 * Report a boot stage. Written inline rather than calling postCode() because
 * most of this file runs with no stack and, before stage 3, no assumption that
 * $ra is expendable. $t8/$t9 are untouched by everything around the call sites.
 */
    .macro Post code
    li      $t9, PSX_POST_REGISTER
    addiu   $t8, $zero, \code
    sb      $t8, 0($t9)
    .endm

/* -------------------------------------------------------------------------- */
/* Stage 1: reset stub. Must stay below 0xBFC00100.                           */
/* -------------------------------------------------------------------------- */

    .section .reset, "ax", @progbits
    .globl _reset
    .type _reset, @function
_reset:
    li      $t1, PSX_MEMCTL_BASE

    /*
     * ROM access timing first: every instruction fetched from here on is
     * governed by it, and the power-on default is needlessly slow.
     */
    li      $t0, PSX_MEMCTL_BIOS_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_BIOS_DELAY_OFF($t1)
    nop

    /*
     * RAM window size. Must precede any RAM access: with the wrong window
     * configuration the 2 MiB region aliases and the stage 5 copy corrupts
     * itself.
     */
    li      $t0, PSX_MEMCTL_RAM_SIZE_VALUE
    sw      $t0, PSX_MEMCTL_RAM_SIZE_OFF($t1)
    nop

    j       romBootInit
    nop
    .size _reset, . - _reset

/*
 * The identification block that used to sit here is now kPsxRomId in
 * src/lib/system_info.cpp: A0(B4h) reports three of its fields, so it is a struct
 * with an ABI rather than two strings (SINF-2). The link script still pins it to
 * 0xBFC00100 through the same .romid section.
 */

/* -------------------------------------------------------------------------- */
/* Stages 2-5. Still ROM-resident and stackless.                              */
/* -------------------------------------------------------------------------- */

    .section .text.rom, "ax", @progbits
    .globl romBootInit
    .type romBootInit, @function
romBootInit:

    /* ---- Stage 2: memory controller ------------------------------------- */

    li      $t1, PSX_MEMCTL_BASE

    /*
     * COM_DELAY carries the divider the per-region delay fields are counted
     * against, so it has to be latched before any of them.
     */
    li      $t0, PSX_MEMCTL_COM_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_COM_DELAY_OFF($t1)

    li      $t0, PSX_MEMCTL_EXP1_BASE_VALUE
    sw      $t0, PSX_MEMCTL_EXP1_BASE_OFF($t1)
    li      $t0, PSX_MEMCTL_EXP2_BASE_VALUE
    sw      $t0, PSX_MEMCTL_EXP2_BASE_OFF($t1)
    li      $t0, PSX_MEMCTL_EXP1_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_EXP1_DELAY_OFF($t1)
    li      $t0, PSX_MEMCTL_SPU_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_SPU_DELAY_OFF($t1)
    li      $t0, PSX_MEMCTL_CDROM_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_CDROM_DELAY_OFF($t1)
    li      $t0, PSX_MEMCTL_EXP3_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_EXP3_DELAY_OFF($t1)
    li      $t0, PSX_MEMCTL_EXP2_DELAY_VALUE
    sw      $t0, PSX_MEMCTL_EXP2_DELAY_OFF($t1)

    /*
     * BIOS_DELAY is deliberately not rewritten here. Stage 1 already programmed
     * it, and storing to it changes the timing of the very fetches performing
     * the store.
     */

    /*
     * First point at which posting is possible: the Expansion 2 window that the
     * POST register lives in was only just programmed.
     */
    Post PSX_POST_MEMCTL_READY

    /* ---- Stage 3: clear every GPR --------------------------------------- */

    /*
     * Straight-line rather than a loop: a loop would need a counter register,
     * which would then be the one register left holding a non-zero value.
     */
    move    $at, $zero
    move    $v0, $zero
    move    $v1, $zero
    move    $a0, $zero
    move    $a1, $zero
    move    $a2, $zero
    move    $a3, $zero
    move    $t0, $zero
    move    $t1, $zero
    move    $t2, $zero
    move    $t3, $zero
    move    $t4, $zero
    move    $t5, $zero
    move    $t6, $zero
    move    $t7, $zero
    move    $s0, $zero
    move    $s1, $zero
    move    $s2, $zero
    move    $s3, $zero
    move    $s4, $zero
    move    $s5, $zero
    move    $s6, $zero
    move    $s7, $zero
    move    $t8, $zero
    move    $t9, $zero
    move    $k0, $zero
    move    $k1, $zero
    move    $gp, $zero
    move    $sp, $zero
    move    $fp, $zero
    move    $ra, $zero

    /* ---- Stage 4: cache initialisation ---------------------------------- */

    /*
     * Both cache arrays hold garbage at power-on. Setting Status.IsC isolates
     * the cache from memory so that stores land in the array being tested
     * instead of RAM; the BIU config register selects which array that is.
     *
     * $t4 holds the IsC-only Status value across both passes.
     */
    li      $t3, PSX_BIU_CONFIG
    li      $t4, PSX_SR_ISC

    /* Pass 1: invalidate the instruction cache tags. */
    li      $t0, PSX_BIU_TAGTEST_ICACHE
    sw      $t0, 0($t3)
    mtc0    $t4, $PSX_COP0_SR
    nop
    nop

    move    $t0, $zero
    li      $t1, PSX_CACHE_ARRAY_SIZE - PSX_CACHE_BLOCK_SIZE
1:  /* One store per 16-byte line is enough: this pass only writes tags. */
    sw      $zero, 0x00($t0)
    sw      $zero, 0x10($t0)
    sw      $zero, 0x20($t0)
    sw      $zero, 0x30($t0)
    sw      $zero, 0x40($t0)
    sw      $zero, 0x50($t0)
    sw      $zero, 0x60($t0)
    sw      $zero, 0x70($t0)
    bne     $t0, $t1, 1b
    addi    $t0, $t0, PSX_CACHE_BLOCK_SIZE

    mtc0    $zero, $PSX_COP0_SR
    nop

    /* Pass 2: clear the scratchpad contents. */
    li      $t0, PSX_BIU_TAGTEST_SCRATCH
    sw      $t0, 0($t3)
    mtc0    $t4, $PSX_COP0_SR
    nop
    nop

    move    $t0, $zero
    li      $t1, PSX_CACHE_ARRAY_SIZE - PSX_CACHE_BLOCK_SIZE
2:  /* Every word, not every line: the data here is read back as data. */
    sw      $zero, 0x00($t0)
    sw      $zero, 0x04($t0)
    sw      $zero, 0x08($t0)
    sw      $zero, 0x0C($t0)
    sw      $zero, 0x10($t0)
    sw      $zero, 0x14($t0)
    sw      $zero, 0x18($t0)
    sw      $zero, 0x1C($t0)
    sw      $zero, 0x20($t0)
    sw      $zero, 0x24($t0)
    sw      $zero, 0x28($t0)
    sw      $zero, 0x2C($t0)
    sw      $zero, 0x30($t0)
    sw      $zero, 0x34($t0)
    sw      $zero, 0x38($t0)
    sw      $zero, 0x3C($t0)
    sw      $zero, 0x40($t0)
    sw      $zero, 0x44($t0)
    sw      $zero, 0x48($t0)
    sw      $zero, 0x4C($t0)
    sw      $zero, 0x50($t0)
    sw      $zero, 0x54($t0)
    sw      $zero, 0x58($t0)
    sw      $zero, 0x5C($t0)
    sw      $zero, 0x60($t0)
    sw      $zero, 0x64($t0)
    sw      $zero, 0x68($t0)
    sw      $zero, 0x6C($t0)
    sw      $zero, 0x70($t0)
    sw      $zero, 0x74($t0)
    sw      $zero, 0x78($t0)
    sw      $zero, 0x7C($t0)
    bne     $t0, $t1, 2b
    addi    $t0, $t0, PSX_CACHE_BLOCK_SIZE

    mtc0    $zero, $PSX_COP0_SR
    nop

    /*
     * Drain the write buffer with uncached loads before caching goes live;
     * a store still in flight would otherwise be lost.
     */
    li      $t0, PSX_KSEG1_BASE
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    lw      $t1, 0($t0)
    nop

    li      $t0, PSX_BIU_OPERATIONAL
    sw      $t0, 0($t3)

    Post PSX_POST_CACHE_READY

    /* ---- COP0 quiesce ---------------------------------------------------- */

    /*
     * DCIC first: it is the enable register for the hardware breakpoints, so
     * clearing it disarms the address and mask registers before they are
     * touched. A stale breakpoint left over from a warm reset would otherwise
     * trap during the copy below.
     *
     * Each mtc0 is followed by a nop for the COP0 write hazard.
     */
    mtc0    $zero, $PSX_COP0_DCIC
    nop
    mtc0    $zero, $PSX_COP0_BPC
    nop
    mtc0    $zero, $PSX_COP0_BDA
    nop
    mtc0    $zero, $PSX_COP0_TAR
    nop
    mtc0    $zero, $PSX_COP0_BDAM
    nop
    mtc0    $zero, $PSX_COP0_BPCM
    nop
    mtc0    $zero, $PSX_COP0_SR
    nop
    mtc0    $zero, $PSX_COP0_CAUSE
    nop

    /* ---- Silence the SPU ------------------------------------------------- */

    /* Before any code can drive it, so a cold boot is quiet. */
    li      $t0, PSX_SPU_BASE
    sh      $zero, PSX_SPU_MAIN_VOL_L_OFF($t0)
    sh      $zero, PSX_SPU_MAIN_VOL_R_OFF($t0)
    sh      $zero, PSX_SPU_REVERB_VOL_L_OFF($t0)
    sh      $zero, PSX_SPU_REVERB_VOL_R_OFF($t0)

    /* ---- The RAM configuration block ------------------------------------- */

    /*
     * SINF-4: [0x60] is the RAM size in megabytes, which TAIL-14's SetMem rewrites and
     * shipped software reads directly; [0x64] and [0x68] are written by the reference
     * and read by nothing analysed. The reference writes all three at 0xBFC003E0, which
     * is here.
     *
     * SINF-4a: above warmBootStage5 on purpose. A0(A0h) re-enters below this point, so a
     * SetMem(8) survives a warm boot -- putting the write inside stage 5 would silently
     * put the machine back to 2 MiB.
     *
     * Through the uncached alias, as every other RAM write on this path is, and as
     * SetMem's own store is.
     */
    li      $t0, PSX_KSEG1_BASE
    li      $t1, PSX_RAM_MEGABYTES_VALUE
    sw      $t1, PSX_RAM_MEGABYTES_ADDR($t0)
    sw      $zero, PSX_RAM_CONFIG_1_ADDR($t0)
    li      $t1, PSX_RAM_CONFIG_2_VALUE
    sw      $t1, PSX_RAM_CONFIG_2_ADDR($t0)

    /* ---- Stage 5: zero BSS, then relocate the kernel --------------------- */

    /*
     * TAIL-15: A0(A0h) re-enters here with $s0 = 1; the cold path arrives with the
     * $s0 = 0 the register clear left. The flag rides a saved register through the
     * stage-6 installers (compiled C, so they preserve it) and becomes kernelInit's
     * argument. The .persist section sits outside __bss_start..__bss_end, so the
     * zeroing below does not touch the configuration a warm boot is reusing.
     */
    .globl warmBootStage5
warmBootStage5:

    /*
     * The kernel is linked for kuseg, so its uncached alias is the kseg1 base
     * added to the address rather than a bit set in it.
     */
    li      $t5, PSX_KSEG1_BASE

    /*
     * BSS is cleared through the uncached alias. The cache is live by now, but
     * going uncached here keeps every RAM write in this file on one path, and
     * the region is small enough that the speed difference does not matter.
     */
    la      $t0, __bss_start
    la      $t1, __bss_end
    or      $t0, $t0, $t5
    or      $t1, $t1, $t5
    beq     $t0, $t1, 4f
    nop
3:  sw      $zero, 0($t0)
    addiu   $t0, $t0, 4
    bne     $t0, $t1, 3b
    nop
4:

    /* A stack must exist before control reaches compiled code. */
    li      $sp, PSX_BOOT_STACK_TOP
    move    $fp, $sp
    /* $gp stays zero: the kernel is built with -G0 and has no small data. */

    /*
     * Copy the kernel from ROM to RAM. Bounds come from the link script so that
     * the copy stays correct as the kernel grows.
     *
     * The destination is the *uncached* alias of the kernel's link address. The
     * R3000A has no cache-invalidate instruction, so lines populated by writing
     * through kseg0 could not be flushed before the first fetch. Writing
     * uncached and entering uncached avoids the problem; the kernel switches to
     * cached execution itself once its vectors are installed.
     */
    la      $t0, __kernel_rom_start
    la      $t1, __kernel_ram_start
    la      $t2, __kernel_size
    or      $t1, $t1, $t5
    beq     $t2, $zero, 6f
    nop
5:  lw      $t6, 0($t0)
    addiu   $t0, $t0, 4
    addiu   $t2, $t2, -4
    sw      $t6, 0($t1)
    bne     $t2, $zero, 5b
    addiu   $t1, $t1, 4
6:
    Post PSX_POST_KERNEL_RELOCATED

    /* ---- Stage 6: publish the syscall interface -------------------------- */

    /*
     * Both installers are ordinary ROM functions and clobber the temporaries, so
     * nothing may be carried across them. They are called in this order because
     * installSyscallVectors ends in a cache flush, and the A0 table is data that
     * the flush is irrelevant to -- doing the table first would just mean
     * flushing after it for no reason.
     */
    jal     installSyscallVectors
    nop
    jal     installA0Table
    nop

    Post PSX_POST_SYSCALLS_READY

    /*
     * Enter the kernel through the uncached alias. The kernel's own first
     * instruction jumps to a kuseg address, and that is the switch into cached
     * execution.
     */
    la      $t0, kernelEntry
    li      $t5, PSX_KSEG1_BASE
    or      $t0, $t0, $t5
    jr      $t0
    move    $a0, $s0            /* TAIL-15: 0 cold, 1 warm; kernelEntry passes it on */
    .size romBootInit, . - romBootInit
