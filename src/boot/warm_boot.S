/*
 * A0(A0h): the warm boot, and the storage that survives it.
 *
 * Implements docs/spec/46-boot-tail.md, TAIL-15 and TAIL-15a.
 *
 * The reference's 0xBFC06CA4 re-relocates the kernel and re-runs the boot without
 * re-reading SYSTEM.CNF -- the configuration, the boot file's name and the argument
 * at 0x180 are reused from RAM, which is what lets software store a new boot name
 * (or SetConf) and warm-boot into it.
 *
 * Ours re-enters reset.S at stage 5 with the warm flag in $s0. A register, not RAM:
 * stage 5's own asm never touches $s0, the stage-6 installers are compiled C and
 * preserve it, and a flag that RAM never holds cannot be misread at power-on.
 */

#include <psx/hardware.inc>

    .set noreorder

/*
 * TAIL-15a: the boot configuration. After __bss_end, so stage 5's zeroing loop never
 * touches it, and NOLOAD (nobits), so it occupies no ROM. Uninitialised at power-on,
 * which is safe: every cold boot writes all of it before anything reads it.
 *
 * Layout is psxBootConfig[0] TCB count, [1] event count, [2] stack top
 * (<psx/system_cnf.hpp>), then the boot file's name.
 */
    .section .persist, "aw", @nobits
    .align 2
    .globl psxBootConfig
psxBootConfig:
    .space 12
    .size psxBootConfig, 12
    .globl psxBootName
psxBootName:
    .space 0x80
    .size psxBootName, 0x80

    .section .text.rom, "ax", @progbits
    .align 2

/*
 * TAIL-15: quiet the SPU, force kernel mode with interrupt line 2 masked, mark the
 * boot warm, and re-enter the reset path at stage 5. The SR write is the reference's
 * SR &= ~0x402 (docs/analysis/04 established why it precedes relocation: an interrupt
 * taken while the kernel image is being replaced would vector into the half written).
 */
    .globl psxWarmBoot
    .type psxWarmBoot, @function
psxWarmBoot:
    li      $t0, PSX_SPU_BASE
    sh      $zero, PSX_SPU_MAIN_VOL_L_OFF($t0)
    sh      $zero, PSX_SPU_MAIN_VOL_R_OFF($t0)
    sh      $zero, PSX_SPU_REVERB_VOL_L_OFF($t0)
    sh      $zero, PSX_SPU_REVERB_VOL_R_OFF($t0)

    mfc0    $t1, $PSX_COP0_SR
    nop
    li      $t2, ~0x402
    and     $t1, $t1, $t2
    mtc0    $t1, $PSX_COP0_SR
    nop

    li      $s0, 1
    j       warmBootStage5
    nop
    .size psxWarmBoot, . - psxWarmBoot
