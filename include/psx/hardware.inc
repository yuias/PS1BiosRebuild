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

/* ---- Exception entry ----------------------------------------------------- */

/*
 * Low-memory pointers the exception handler follows. Both are ABI: software installs
 * its own chain nodes (so it reads the table pointer) and inspects the interrupted
 * thread's registers (so it follows the process control block).
 */
#define PSX_EXC_CHAIN_TABLE_PTR 0x00000100
#define PSX_EXC_CHAIN_TABLE_BYTES_PTR 0x00000104
#define PSX_EXC_PCB_PTR 0x00000108
#define PSX_EXC_PCB_BYTES_PTR 0x0000010C

/*
 * TAIL-14, TAIL-7: two words the boot publishes for the loaded program -- the RAM
 * size in megabytes A0(9Fh) stores, and the BOOT line's argument string.
 */
#define PSX_RAM_MEGABYTES_ADDR 0x00000060
#define PSX_BOOT_ARGUMENT_ADDR 0x00000180

/*
 * SINF-4: the two words next to it, and the three values the cold boot writes. The
 * reference writes 2, 0 and 0xFF at 0xBFC003E0; A0(B4h) index 5 reads the first back and
 * nothing analysed reads the other two.
 */
#define PSX_RAM_CONFIG_1_ADDR 0x00000064
#define PSX_RAM_CONFIG_2_ADDR 0x00000068
#define PSX_RAM_MEGABYTES_VALUE 2
#define PSX_RAM_CONFIG_2_VALUE 0xFF

/* Four priority chains, one pointer plus one reserved word each. */
#define PSX_EXC_CHAIN_COUNT 4
#define PSX_EXC_CHAIN_STRIDE 8
#define PSX_EXC_CHAIN_TABLE_BYTES (PSX_EXC_CHAIN_COUNT * PSX_EXC_CHAIN_STRIDE)

/* Chain node: {next, handler, verifier}. */
#define PSX_EXC_NODE_NEXT 0x0
#define PSX_EXC_NODE_HANDLER 0x4
#define PSX_EXC_NODE_VERIFIER 0x8

/*
 * Register save area, relative to the base the handler keeps in $k0, which is
 * TCB + PSX_TCB_REGS. Register N lives at N * 4, so only the trailing slots need
 * names. Offsets are observable: an installed handler reads them.
 */
#define PSX_TCB_REGS 0x08
#define PSX_SAVE_EPC 0x80
#define PSX_SAVE_HI 0x84
#define PSX_SAVE_LO 0x88
#define PSX_SAVE_SR 0x8C
#define PSX_SAVE_CAUSE 0x90
#define PSX_TCB_BYTES 0x9C

/*
 * Cause.ExcCode bits 2..5. Zero means an interrupt, which is the only case the GTE
 * EPC fixup applies to.
 */
#define PSX_CAUSE_EXCCODE_LOW 0x3C

/*
 * (instruction >> 24) & 0xFE for a COP2 *operation* -- opcode 0x12 with bit 25 set,
 * i.e. a GTE command rather than a coprocessor register move.
 */
#define PSX_COP2_OP_TAG 0x4A

/* ---- Interrupt controller and root counters ------------------------------ */

#define PSX_IRQ_BASE 0x1F801070
#define PSX_IRQ_STAT_OFF 0x00
#define PSX_IRQ_MASK_OFF 0x04

/*
 * Three root counters, 0x10 apart. VBLANK is not one of them, despite being reported under
 * the fourth root counter's event class -- see docs/spec/14-interrupt-nodes.md, IRQ-3.
 */
#define PSX_RCNT_BASE 0x1F801100
#define PSX_RCNT_STRIDE 0x10
#define PSX_RCNT_COUNT 3
#define PSX_RCNT_COUNT_OFF 0x00
#define PSX_RCNT_MODE_OFF 0x04
#define PSX_RCNT_TARGET_OFF 0x08

/* ---- Thread control blocks ----------------------------------------------- */

/*
 * ABI, same shape as the event table below: base plus a byte count.
 *
 * Note a free TCB has status 0x1000, not zero -- the opposite of an event descriptor.
 * See docs/spec/12-threads.md, THR-4.
 */
#define PSX_THREAD_TABLE_PTR 0x00000110
#define PSX_THREAD_TABLE_BYTES_PTR 0x00000114

/* ---- Event descriptors --------------------------------------------------- */

/*
 * ABI: software reads both to walk the descriptor table itself. The second is a byte
 * count, not a descriptor count -- see docs/spec/11-event-descriptors.md, EVT-2.
 */
#define PSX_EVENT_TABLE_PTR 0x00000120
#define PSX_EVENT_TABLE_BYTES_PTR 0x00000124

/*
 * The same convention again, for the file control block and device tables --
 * docs/spec/21-file-descriptor-table.md FD-2b and docs/spec/20-device-table.md DEV-2a.
 *
 * Unlike the event table's, these are write-only: the kernel's own lookups use their
 * own base, so repointing either word does not move the table it describes.
 */
#define PSX_FILE_TABLE_PTR 0x00000140
#define PSX_FILE_TABLE_BYTES_PTR 0x00000144
#define PSX_DEVICE_TABLE_PTR 0x00000150
#define PSX_DEVICE_TABLE_BYTES_PTR 0x00000154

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
 * The serial console's own codes, reproduced from the reference rather than chosen
 * (docs/spec/27-serial-console.md, SIO-6c). They sit between the boot block and the
 * self-test block, so nothing of ours collides. Unit 1's setBaud posts SERIAL_BAUD + 1,
 * which is SERIAL_READY -- the collision is the reference's and is kept.
 */
#define PSX_POST_SERIAL_BAUD 0x0A
#define PSX_POST_SERIAL_READY 0x0B
#define PSX_POST_SERIAL_OPEN 0x0C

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

/*
 * The boot tail's codes are the reference's own (docs/analysis/61 §3): 7 before the
 * shell runs, 8 after it returns, 9 before the disc's configuration is read. TAIL-1.
 *
 * SHELL-7: 7 is now a state the machine can sit in for as long as the drive is empty,
 * which no earlier version of this image could do.
 */
#define PSX_POST_TAIL_ENTERED 0x07
#define PSX_POST_TAIL_SHELL_DONE 0x08
#define PSX_POST_TAIL_CONFIG 0x09

/*
 * TAIL-4: every boot-stage failure. The reference writes 0x0F and hangs in a
 * self-calling slot; the stage numbers it computes are never observable.
 */
#define PSX_POST_BOOT_ERROR 0x0F

/*
 * The boot self-test's own block -- docs/spec/18-boot-self-test.md, SELF-1. Each step
 * depends on the ones before it, so the last code seen names the first thing that broke.
 */
#define PSX_POST_SELFTEST_STARTED 0xE0
#define PSX_POST_SELFTEST_THREAD 0xE1
#define PSX_POST_SELFTEST_SYSCALL 0xE2
#define PSX_POST_SELFTEST_EVENT 0xE3
#define PSX_POST_SELFTEST_TIMER 0xE4
#define PSX_POST_SELFTEST_DELIVERED 0xE5
#define PSX_POST_SELFTEST_DEFAULT_DELIVERED 0xE6
#define PSX_POST_SELFTEST_DEVICE 0xE7
#define PSX_POST_SELFTEST_FILE 0xE8
#define PSX_POST_SELFTEST_TABLES 0xE9
#define PSX_POST_SELFTEST_FILEIO 0xEA
#define PSX_POST_SELFTEST_CONSOLE 0xEB
#define PSX_POST_SELFTEST_STDIO 0xEC
#define PSX_POST_SELFTEST_PRINTF 0xED
#define PSX_POST_SELFTEST_SERIAL 0xEF
#define PSX_POST_SELFTEST_CARD 0xF0
#define PSX_POST_SELFTEST_CARD_DIR 0xF1
#define PSX_POST_SELFTEST_CDROM 0xF2
#define PSX_POST_SELFTEST_CDROM_FS 0xF3
#define PSX_POST_SELFTEST_EXIT 0xF4
#define PSX_POST_SELFTEST_PAD 0xF5
#define PSX_POST_SELFTEST_GPU 0xF6
#define PSX_POST_SELFTEST_LIBRARY 0xF7
#define PSX_POST_SELFTEST_ALIASES 0xF8
/*
 * The step block is 0xE0..0xEF with 0xEE excluded. PASSED moved to 0xEF when step 13
 * landed and to 0xF0 when step 14 did, because 0xEE is FAILED and SELF-1 requires a pass
 * never to be mistakable for one -- a new step takes the next free step code, not 0xEE.
 * It moved again to 0xF2 when step 15, DIR-14's, landed, to 0xF3 for CDC-17's, and to
 * 0xF4 for CDF-20a's, to 0xF5 for STD-8a's, to 0xF6 for PAD-10's, to 0xF7 for GPU-10's,
 * to 0xF8 for SELF-9's, and to 0xF9 for ALIAS-6's.
 */
#define PSX_POST_SELFTEST_FAILED 0xEE
#define PSX_POST_SELFTEST_PASSED 0xF9

/* Distinct high codes so a stall is immediately distinguishable from progress. */
/* ABORT-4: an I/O abort unwound to the boot. Distinct from a fault and from a halt. */
#define PSX_POST_IO_ABORT 0xFD

#define PSX_POST_UNHANDLED_EXCEPTION 0xFE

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

/* ---- Controller / memory card port (0x1F801040) -------------------------- */

/*
 * The port the memory card transport drives -- docs/spec/30-card-scheduler.md, SCHED-4.
 * Distinct from both the serial port at 0x1F801050 and the DUART at 0x1F802020.
 * Its interrupt is I_STAT bit 7, not bit 8.
 */
#define PSX_CARD_PORT_BASE 0x1F801040

/* ---- Serial console DUART (0x1F802020) ----------------------------------- */

/*
 * An SCN2681 in the Expansion 2 window, not the SIO port at 0x1F801050 -- the image
 * names the part itself, in "tty(s2681) bad function". Two channels, byte-wide
 * registers. See docs/spec/27-serial-console.md, SIO-2.
 */
#define PSX_DUART_BASE 0x1F802020
#define PSX_DUART_CHANNEL_STRIDE 0x08

/* ---- CD-ROM (0x1F801800) -------------------------------------------------- */

/*
 * Four byte-wide registers whose meaning depends on the index written to the first --
 * docs/spec/37-cdrom-interrupts.md, CDI-2. The reference keeps these four addresses,
 * DICR and I_STAT in a table of pointers in ROM data at 0xBFC0DF50 and loads one before
 * every access; ours are constants behind an accessor, which is the same single point of
 * substitution.
 *
 * Its interrupt is I_STAT bit 2, and the DMA channel that carries its data is bit 3.
 */
#define PSX_CD_BASE 0x1F801800
#define PSX_CD_INDEX_OFF 0x00
#define PSX_CD_REG1_OFF 0x01
#define PSX_CD_REG2_OFF 0x02
#define PSX_CD_REG3_OFF 0x03

#define PSX_IRQ_CD 0x04
#define PSX_IRQ_CD_DMA 0x08

/* DMA. DICR's high byte holds the per-channel flags and bit 31 the master flag. */
#define PSX_DICR 0x1F8010F4
#define PSX_DICR_ACK_CD 0x88000000

/*
 * Channel 3 is the CD-ROM's -- docs/spec/38-cdrom-commands.md, CDC-13. DPCR holds every
 * channel's priority and enable in one word, which is why the init writes it whole.
 */
#define PSX_DPCR 0x1F8010F0
#define PSX_DMA3_MADR 0x1F8010B0
#define PSX_DMA3_BCR 0x1F8010B4
#define PSX_DMA3_CHCR 0x1F8010B8

/* GPU-1a: channel 2 is the GPU's, and GP1 reads back as GPUSTAT. */
#define PSX_GPU_GP0 0x1F801810
#define PSX_GPU_GP1 0x1F801814
#define PSX_DMA2_MADR 0x1F8010A0
#define PSX_DMA2_BCR 0x1F8010A4
#define PSX_DMA2_CHCR 0x1F8010A8

#define PSX_DPCR_INIT_VALUE 0x9099
#define PSX_DPCR_CD_ENABLE 0x8000
#define PSX_DICR_ENABLE_CD 0x00880000
#define PSX_DMA3_BCR_ONE_BLOCK 0x00010000
#define PSX_DMA3_CHCR_READ 0x11000000

/*
 * CDC-12b: the driver rewrites two of the memory controller's delay registers before
 * every sector, and neither value is the one the boot path installed above -- the CD's
 * differs by a nibble and COM_DELAY's is a different number entirely.
 */
#define PSX_MEMCTL_CDROM_DELAY_READ_VALUE 0x00020943
#define PSX_MEMCTL_COM_DELAY_READ_VALUE 0x0000132C

/* ---- SPU ----------------------------------------------------------------- */

#define PSX_SPU_BASE 0x1F801C00
#define PSX_SPU_MAIN_VOL_L_OFF 0x180
#define PSX_SPU_MAIN_VOL_R_OFF 0x182
#define PSX_SPU_REVERB_VOL_L_OFF 0x184
#define PSX_SPU_REVERB_VOL_R_OFF 0x186

#endif /* PSX_HARDWARE_INC */
