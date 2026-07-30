/*
 * The A0 jump table's ROM-resident master copy.
 *
 * Implements docs/spec/02-syscall-layer.md, SYS-5 and SYS-6.
 *
 * The A0 table is the only one of the three that needs installing, because most
 * A-functions are ROM-resident rather than part of the relocated kernel image.
 * Only their address table has to be moved somewhere the dispatcher can reach.
 *
 * A consequence worth knowing: A-functions execute from kseg1 and so run
 * uncached, which makes them markedly slower than B- or C-functions. Anything
 * performance-sensitive belongs behind B0 or C0.
 */

#include <psx/hardware.inc>

    .macro Unimplemented n
    .rept \n
    .word syscallUnimplemented
    .endr
    .endm

    .section .rodata.rom, "a", @progbits
    .align 2
    .globl kA0Master
kA0Master:
    /*
     * A0(00h)-A0(09h): file I/O. These are aliases of B0(32h)-B0(3Bh); C0(1Ch)
     * overwrites them with the B0 pointers at init, so whatever sits here is
     * only in effect for the window between installA0Table and that call.
     */
    Unimplemented 0x0A

    Unimplemented 0x1D                  /* A0(0Ah)-A0(26h) */

    /*
     * Memory primitives. Note the argument orders differ between the two copy
     * functions -- see docs/spec/03-memory-primitives.md.
     */
    .word psxBcopy                      /* A0(27h)  (src, dst, n) */
    .word psxBzero                      /* A0(28h) */
    .word psxBcmp                       /* A0(29h) */
    .word psxMemcpy                     /* A0(2Ah)  (dst, src, n) */
    .word psxMemset                     /* A0(2Bh) */
    .word psxMemmove                    /* A0(2Ch) */
    .word psxMemcmp                     /* A0(2Dh) */
    .word psxMemchr                     /* A0(2Eh) */

    Unimplemented 0x0C                  /* A0(2Fh)-A0(3Ah) */

    /* A0(3Bh)-A0(3Eh): character I/O. Aliases of B0(3Ch)-B0(3Fh). */
    Unimplemented 0x04

    Unimplemented 0x05                  /* A0(3Fh)-A0(43h) */
    .word flushCache                    /* A0(44h) */
    .word installSyscallVectors         /* A0(45h) */
    Unimplemented 0x7A                  /* A0(46h)-A0(BFh) */

    .set kA0MasterEntries, (. - kA0Master) / 4
    .ifne kA0MasterEntries - PSX_A0_COUNT
    .error "A0 master entry count does not match PSX_A0_COUNT"
    .endif
