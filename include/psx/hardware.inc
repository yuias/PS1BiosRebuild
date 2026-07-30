/*
 * Hardware definitions shared between assembly and C++.
 *
 * Plain `#define`s so that .S files can use them directly; the C++ side wraps
 * them in `constexpr` in <psx/hardware.hpp>.
 *
 * Values are documented in docs/analysis/02-boot-sequence.md and specified in
 * docs/spec/01-boot-sequence.md.
 */

#ifndef PSX_HARDWARE_INC
#define PSX_HARDWARE_INC

/* ---- Address space segments ---------------------------------------------- */

#define PSX_KSEG0_BASE 0x80000000 /* cached   */
#define PSX_KSEG1_BASE 0xA0000000 /* uncached */

/* OR a kseg0 address with this to obtain its uncached alias. */
#define PSX_UNCACHED_BIT 0x20000000

#define PSX_RAM_SIZE_BYTES 0x00200000 /* 2 MiB on retail hardware */
#define PSX_BOOT_STACK_TOP 0x801FFF00 /* 0x100 bytes of headroom */

/* ---- Non-local jumps ----------------------------------------------------- */

/*
 * jmp_buf size, in words: $ra, $sp, $fp, $s0..$s7, $gp.
 *
 * Lives here rather than in <psx/setjmp.hpp> because src/lib/setjmp.S asserts against
 * it, and assembly cannot include a C++ header. The size is part of the interface --
 * callers declare the buffer themselves.
 */
#define PSX_JMPBUF_WORDS 12

/* ---- Boot status (POST) register ----------------------------------------- */

/*
 * A byte-wide register in the Expansion 2 window. Development units drive a
 * 7-segment display from it and emulators expose its value, which makes it the
 * only way to observe boot progress without a debugger attached.
 *
 * Writes are only meaningful once EXP2_BASE and EXP2_DELAY have been programmed,
 * so nothing may post before stage 2 of the reset path.
 */
#define PSX_POST_REGISTER 0x1F802041

/*
 * Our own stage numbering. The reference ROMs use two unrelated schemes in the
 * same boot (0x0F/0x0E then 0x01..0x06); one monotonic sequence is easier to read
 * off a stalled console.
 */
#define PSX_POST_MEMCTL_READY 0x01
#define PSX_POST_CACHE_READY 0x02
#define PSX_POST_KERNEL_RELOCATED 0x03
#define PSX_POST_SYSCALLS_READY 0x04
#define PSX_POST_KERNEL_ENTERED 0x05
#define PSX_POST_VECTORS_READY 0x06

/* Distinct high codes so a stall is immediately distinguishable from progress. */
#define PSX_POST_UNHANDLED_EXCEPTION 0xFE
#define PSX_POST_HALTED 0xFF

/* ---- Syscall layer ------------------------------------------------------- */

/*
 * These addresses are part of the platform ABI, not an internal choice. Shipped
 * software calls the vectors directly and patches the tables in place, so both
 * the locations and the entry counts are fixed. See docs/spec/02-syscall-layer.md.
 */

#define PSX_VECTOR_RESET 0x00000000
#define PSX_VECTOR_EXCEPTION 0x00000080
#define PSX_VECTOR_A0 0x000000A0
#define PSX_VECTOR_B0 0x000000B0
#define PSX_VECTOR_C0 0x000000C0

#define PSX_TRAMPOLINE_SIZE 0x10

#define PSX_A0_TABLE 0x00000200
#define PSX_A0_COUNT 0xC0 /* 192; fills 0x200..0x4FF exactly */

#define PSX_C0_TABLE 0x00000674
#define PSX_C0_COUNT 0x1E /* 30 defined */

#define PSX_B0_TABLE 0x00000874
#define PSX_B0_COUNT 0x5E /* 94 */

/*
 * The C0 table's slot is 0x200 bytes wide even though only 0x1E entries are
 * defined, because the B0 table follows at a fixed address. The remainder is
 * reserved and filled with the unimplemented stub.
 */
#define PSX_C0_RESERVED ((PSX_B0_TABLE - PSX_C0_TABLE) / 4)

/* Kernel image base. kuseg, so table entries read back as bare 0x0000xxxx. */
#define PSX_KERNEL_BASE 0x00000500

/* ---- Memory controller (0x1F801000) -------------------------------------- */

#define PSX_MEMCTL_BASE 0x1F801000

#define PSX_MEMCTL_EXP1_BASE_OFF 0x00
#define PSX_MEMCTL_EXP2_BASE_OFF 0x04
#define PSX_MEMCTL_EXP1_DELAY_OFF 0x08
#define PSX_MEMCTL_EXP3_DELAY_OFF 0x0C
#define PSX_MEMCTL_BIOS_DELAY_OFF 0x10
#define PSX_MEMCTL_SPU_DELAY_OFF 0x14
#define PSX_MEMCTL_CDROM_DELAY_OFF 0x18
#define PSX_MEMCTL_EXP2_DELAY_OFF 0x1C
#define PSX_MEMCTL_COM_DELAY_OFF 0x20
#define PSX_MEMCTL_RAM_SIZE_OFF 0x60

/*
 * Boot-time values. These describe the physical bus: window sizes and access
 * timings that the hardware requires, not policy we are free to choose.
 */
#define PSX_MEMCTL_EXP1_BASE_VALUE 0x1F000000
#define PSX_MEMCTL_EXP2_BASE_VALUE 0x1F802000
#define PSX_MEMCTL_EXP1_DELAY_VALUE 0x0013243F
#define PSX_MEMCTL_EXP3_DELAY_VALUE 0x00003022
#define PSX_MEMCTL_BIOS_DELAY_VALUE 0x0013243F
#define PSX_MEMCTL_SPU_DELAY_VALUE 0x200931E1
#define PSX_MEMCTL_CDROM_DELAY_VALUE 0x00020843
#define PSX_MEMCTL_EXP2_DELAY_VALUE 0x00070777
#define PSX_MEMCTL_COM_DELAY_VALUE 0x00031125
#define PSX_MEMCTL_RAM_SIZE_VALUE 0x00000B88

/* ---- Bus interface unit / cache control ---------------------------------- */

/*
 * Not a COP0 register and not in the 0x1F80xxxx peripheral window; the BIU
 * config register lives alone at the top of the address space.
 */
#define PSX_BIU_CONFIG 0xFFFE0130

#define PSX_BIU_TAGTEST_ICACHE 0x00000804
#define PSX_BIU_TAGTEST_SCRATCH 0x00000800
#define PSX_BIU_OPERATIONAL 0x0001E988

#define PSX_CACHE_ARRAY_SIZE 0x1000 /* 4 KiB, both arrays */
#define PSX_CACHE_LINE_SIZE 0x10
#define PSX_CACHE_BLOCK_SIZE 0x80 /* unrolled per loop iteration */

/* ---- COP0 ---------------------------------------------------------------- */

#define PSX_COP0_BPC 3
#define PSX_COP0_BDA 5
#define PSX_COP0_TAR 6
#define PSX_COP0_DCIC 7
#define PSX_COP0_BADVADDR 8 /* read-only */
#define PSX_COP0_BDAM 9
#define PSX_COP0_BPCM 11
#define PSX_COP0_SR 12
#define PSX_COP0_CAUSE 13
#define PSX_COP0_EPC 14

#define PSX_SR_ISC 0x00010000 /* isolate cache from memory */

/* ---- SPU ----------------------------------------------------------------- */

#define PSX_SPU_BASE 0x1F801C00
#define PSX_SPU_MAIN_VOL_L_OFF 0x180
#define PSX_SPU_MAIN_VOL_R_OFF 0x182
#define PSX_SPU_REVERB_VOL_L_OFF 0x184
#define PSX_SPU_REVERB_VOL_R_OFF 0x186

#endif /* PSX_HARDWARE_INC */
