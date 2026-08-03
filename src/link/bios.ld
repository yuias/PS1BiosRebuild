/*
 * Link script for the 512 KiB PSX BIOS image.
 *
 * Two logical images share one ROM:
 *
 *   1. ROM-resident code. Runs in place from kseg1 (0xBFC00000, uncached). The
 *      reset path lives here, and so does anything that must not be cached --
 *      most notably flushCache itself.
 *   2. The kernel. Linked for kuseg (0x00000500) but *stored* in ROM, so its VMA
 *      and LMA differ. The reset path copies it into RAM before handing over.
 *
 * The kernel is linked for kuseg rather than kseg0 because the syscall tables
 * hold absolute addresses that software reads back, and the reference ROMs
 * publish them as bare 0x0000xxxx. The PSX's R3000A has no TLB, so kuseg is
 * direct-mapped and cached -- 0x500, 0x80000500 and 0xA0000500 are the same
 * memory, cached-kuseg, cached-kseg0 and uncached respectively.
 *
 * The linker computes the relocation bounds via LOADADDR(), so the relocator
 * never hardcodes a ROM offset or a length.
 */

ENTRY(_reset)

/*
 * Fixed low-memory addresses. These are platform ABI, not our choice: shipped
 * software calls the vectors directly and patches the tables in place. Kept in
 * sync with include/psx/hardware.inc.
 */
__vector_a0 = 0x000000A0;
__a0_table = 0x00000200;
__a0_table_end = 0x00000500;
__c0_table = 0x00000674;
__b0_table = 0x00000874;
__kernel_base = 0x00000500;

MEMORY
{
    rom (rx)  : ORIGIN = 0xBFC00000, LENGTH = 512K
    /*
     * RAM below the kernel base holds the exception vectors, the syscall
     * trampolines and the A0 table. All of it is written at runtime, so the ROM
     * image carries nothing for it and the region is excluded here.
     */
    ram (rwx) : ORIGIN = 0x00000500, LENGTH = 2M - 0x500
}

SECTIONS
{
    /*
     * The R3000A fetches its first instruction from 0xBFC00000, so the reset
     * stub must be the very first thing in the image.
     */
    .reset : ALIGN(4)
    {
        KEEP(*(.reset))
    } > rom

    /*
     * Board identification block. The hardware does not read this; it exists so
     * a dumped image is identifiable, and it occupies the region the retail ROM
     * uses for the same purpose.
     */
    .romid 0xBFC00100 : ALIGN(4)
    {
        KEEP(*(.romid))
    } > rom

    .romtext : ALIGN(4)
    {
        *(.text.rom .text.rom.*)
    } > rom

    .romrodata : ALIGN(4)
    {
        *(.rodata.rom .rodata.rom.*)
    } > rom

    /*
     * Kernel image: VMA in RAM, LMA in ROM.
     *
     * Layout inside this section is constrained. The trampolines must come first
     * because the ROM installer block-copies three of them out of it by address,
     * and the two jump tables sit at addresses the ABI fixes. The gaps between
     * them are padded here rather than left as holes, because the relocator does
     * one flat copy and so VMA and LMA have to advance together.
     */
    .kernel __kernel_base : ALIGN(4)
    {
        __kernel_ram_start = .;

        KEEP(*(.kernel.trampolines))
        *(.kernel.dispatch)

        . = __c0_table;
        KEEP(*(.kernel.c0table))

        . = __b0_table;
        KEEP(*(.kernel.b0table))

        *(.text .text.*)
        *(.rodata .rodata.* .srodata .srodata.*)
        *(.data .data.* .sdata .sdata.*)
        /*
         * The MIPS backend emits a .got with its reserved entries even under
         * -fno-pic -G0. Left unplaced, lld appends it as its own segment with an
         * LMA in RAM, which makes the flattened image span from RAM to ROM.
         */
        *(.got .got.plt .igot .igot.plt)
        . = ALIGN(4);
        __kernel_ram_end = .;
    } > ram AT > rom

    __kernel_rom_start = LOADADDR(.kernel);
    __kernel_size = __kernel_ram_end - __kernel_ram_start;

    /* Zero-initialised kernel state. Present in RAM only, never in the ROM. */
    .bss (NOLOAD) : ALIGN(4)
    {
        __bss_start = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > ram

    /*
     * TAIL-15a: the boot configuration, which a warm boot reuses. After __bss_end so
     * stage 5's zeroing never touches it; uninitialised at power-on, and every cold
     * boot writes it before anything reads it.
     */
    .persist (NOLOAD) : ALIGN(4)
    {
        *(.persist)
        __persist_end = .;
    } > ram

    /*
     * Version banner. The retail v4.x ROMs keep their version string at a fixed
     * offset near the end of the image and several tools look for it there, so we
     * mirror the placement.
     */
    .romversion 0xBFC7FF32 : ALIGN(2)
    {
        KEEP(*(.romversion))
    } > rom

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame_hdr)
        *(.MIPS.abiflags)
        *(.reginfo .gnu.attributes)
        *(.pdr)
        *(.mdebug .mdebug.*)
    }
}

/* BOOT-3: the reset stub must not reach the identification block. */
ASSERT(SIZEOF(.reset) <= 0x100,
       "reset stub overruns the identification block at 0xBFC00100")

/* SYS-2/SYS-3: the ABI-fixed addresses must actually be where we claim. */
ASSERT(ADDR(.kernel) == __kernel_base, "kernel image is not at 0x500")
ASSERT(kernelEntry == __kernel_base, "kernelEntry is not first in the image")
ASSERT(trampolineA0 == __kernel_base + 0x10,
       "A0 trampoline is not at the offset the ROM installer copies from")
ASSERT(kC0Table == __c0_table, "C0 table is not at 0x674")
ASSERT(kB0Table == __b0_table, "B0 table is not at 0x874")

/* SYS-5: the A0 master must fill the table region exactly, no more. */
ASSERT(__a0_table + 0xC0 * 4 == __a0_table_end,
       "A0 table region is not 0xC0 entries")

ASSERT(ADDR(.romversion) + SIZEOF(.romversion) <= 0xBFC80000,
       "version banner overruns the end of the ROM")
ASSERT(LOADADDR(.kernel) + SIZEOF(.kernel) <= 0xBFC7FF32,
       "kernel image collides with the version banner")

/* TAIL-9: the kernel heap lives at 0xE000-0xFFFF; growing into it must not be silent. */
ASSERT(__persist_end <= 0xE000,
       "kernel BSS/persist reaches the kernel heap at 0xE000")

/* PATCH-2/3: the exception entry's game-visible slots (docs/spec/47). */
ASSERT(kernelExceptionHookSlot - kernelExceptionHandler == 0x70,
       "exception hook slot is not at C0(06h) + 0x70")
ASSERT(kernelExceptionBulkSave - kernelExceptionHandler == 0xB0,
       "exception bulk saves are not at C0(06h) + 0xB0")

/* PATCH-5..8: the pad patch surface's anchor-relative offsets (docs/spec/47). */
ASSERT(psxPadTickTailBlock - psxChangeClearPad == 0x594,
       "NOP-able poll block is not at B0(5Bh) + 0x594")
ASSERT(psxPadPollArm - psxChangeClearPad == 0x884,
       "arm leaf is not at B0(5Bh) + 0x884")
ASSERT(psxPadPollDisarm - psxChangeClearPad == 0x894,
       "disarm leaf is not at B0(5Bh) + 0x894")
ASSERT(psxPadControlAckWindow - psxChangeClearPad == 0x9C8,
       "detour window is not at B0(5Bh) + 0x9C8")
ASSERT(psxPadExceptionMaskCheck - psxPadExceptionRoutine == 0x28,
       "replaceable block is not at the pad exception routine + 0x28")
ASSERT(psxPadExceptionDeliver - psxPadExceptionRoutine == 0x3C,
       "deliver path is not at the pad exception routine + 0x3C")
ASSERT((psxPadExceptionRoutine & 0x8000) == 0,
       "pad exception routine's low half would sign-extend in the installed pair")
