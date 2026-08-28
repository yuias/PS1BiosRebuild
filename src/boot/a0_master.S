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

    /*
     * ALIAS-4: slots the reference fills with its own two-instruction
     * do-nothing at 0xBFC06FDC. It returns zero, so ours does too -- there is no
     * crash here to improve on.
     */
    .macro NoOp n
    .rept \n
    .word syscallNoOp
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
     *
     * ALIAS-4a: the reference's do-nothing occupies that window, so this is a
     * NoOp run rather than an Unimplemented one, even though nothing observes it.
     */
    NoOp 0x0A

    /* Character classification and numeric conversion. */
    .word psxTodigit                    /* A0(0Ah) */
    /*
     * A0(0Bh) atof: forwards to A0(32h) strtod in the reference, which needs
     * software floating point. Out of scope until that group exists.
     */
    Unimplemented 0x01                  /* A0(0Bh) */
    .word psxStrtoul                    /* A0(0Ch) */
    .word psxStrtol                     /* A0(0Dh) */
    .word psxAbs                        /* A0(0Eh) */
    .word psxLabs                       /* A0(0Fh) */
    .word psxAtoi                       /* A0(10h) */
    .word psxAtol                       /* A0(11h) */
    .word psxAtob                       /* A0(12h) */
    .word psxSetjmp                     /* A0(13h) */
    .word psxLongjmp                    /* A0(14h) */

    /*
     * String functions. index/strchr and rindex/strrchr are aliases -- the
     * reference has byte-identical bodies at both slots, so both point at one
     * implementation here.
     */
    .word psxStrcat                     /* A0(15h) */
    .word psxStrncat                    /* A0(16h) */
    .word psxStrcmp                     /* A0(17h) */
    .word psxStrncmp                    /* A0(18h) */
    .word psxStrcpy                     /* A0(19h) */
    .word psxStrncpy                    /* A0(1Ah) */
    .word psxStrlen                     /* A0(1Bh) */
    .word psxIndex                      /* A0(1Ch) */
    .word psxRindex                     /* A0(1Dh) */
    .word psxStrchr                     /* A0(1Eh) */
    .word psxStrrchr                    /* A0(1Fh) */
    .word psxStrpbrk                    /* A0(20h) */
    .word psxStrspn                     /* A0(21h) */
    .word psxStrcspn                    /* A0(22h) */
    /*
     * A0(23h) strtok: left unimplemented on purpose. The reference copies its
     * input into a fixed kernel buffer instead of tokenising in place, and that
     * behaviour is not yet established -- see STR-9.
     */
    Unimplemented 0x01                  /* A0(23h) */
    .word psxStrstr                     /* A0(24h) */

    .word psxToupper                    /* A0(25h) */
    .word psxTolower                    /* A0(26h) */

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

    .word psxRand                       /* A0(2Fh) */
    .word psxSrand                      /* A0(30h) */
    .word psxQsort                      /* A0(31h) */
    Unimplemented 0x01                  /* A0(32h) strtod: needs soft float */
    .word psxMalloc                     /* A0(33h) */
    .word psxFree                       /* A0(34h) */
    .word psxLsearch                    /* A0(35h) */
    .word psxBsearch                    /* A0(36h) */
    .word psxCalloc                     /* A0(37h) */
    .word psxRealloc                    /* A0(38h) */
    .word psxInitHeap                   /* A0(39h) */
    /*
     * A0(3Ah): the reference binds this to a thunk that re-enters A0(3Ah), so
     * calling it hangs. HEAP-9 keeps it on the stub, which at least returns.
     */
    Unimplemented 0x01                  /* A0(3Ah) */

    /* A0(3Bh)-A0(3Eh): character I/O. Aliases of B0(3Ch)-B0(3Fh); C0(1Ch)
     * overwrites these too, so ALIAS-4a's reasoning above applies unchanged. */
    NoOp 0x04

    .word psxPrintf                     /* A0(3Fh) */
    Unimplemented 0x01                  /* A0(40h) */
    /* docs/spec/43-program-loader.md, LOAD-1. */
    .word psxLoadHeader                 /* A0(41h) */
    .word psxLoad                       /* A0(42h) */
    .word psxExec                       /* A0(43h) */
    .word flushCache                    /* A0(44h) */
    .word installSyscallVectors         /* A0(45h) */
    /* docs/spec/42-gpu.md, GPU-1. */
    .word psxGpuWriteRect               /* A0(46h) */
    .word psxGpuSendDma                 /* A0(47h) */
    .word psxGpuControl                 /* A0(48h) */
    .word psxGpuCommand                 /* A0(49h) */
    .word psxGpuCommandWords            /* A0(4Ah) */
    .word psxGpuSendList                /* A0(4Bh) */
    .word psxGpuAbort                   /* A0(4Ch) */
    .word psxGpuStatus                  /* A0(4Dh) */
    .word psxGpuSync                    /* A0(4Eh) */
    Unimplemented 0x02                  /* A0(4Fh)-A0(50h) */
    .word psxLoadExec                   /* A0(51h) -- LOAD-1 */
    Unimplemented 0x02                  /* A0(52h)-A0(53h) */
    /*
     * CDF-1: the CD-ROM file system's init and deinit, published twice each --
     * A0(54h)/A0(71h) and A0(56h)/A0(72h) are the same two functions.
     */
    .word psxCdFsInit                   /* A0(54h) */
    /* AOP-7: A0(55h) and A0(70h) are the same function. */
    .word psxCardLoadBothChannels       /* A0(55h) */
    .word psxCdFsDeinit                 /* A0(56h) */
    NoOp 0x04                           /* A0(57h)-A0(5Ah) */
    /*
     * ALIAS-1: A0(5Bh)-A0(6Eh) publish the three device drivers' entry points a
     * second time, as plain A0 numbers. CDF-1 already did this for A0(62h)-A0(64h)
     * on the reasoning that they keep the device signature; that reasoning covers
     * all of them (ALIAS-1a), so a caller of A0(65h) passes a file control block.
     */
    .word psxSerialInit                 /* A0(5Bh) */
    .word psxSerialOpen                 /* A0(5Ch) */
    .word psxSerialTransfer             /* A0(5Dh) */
    .word psxSerialIoctl                /* A0(5Eh) */
    .word psxCdFsOpen                   /* A0(5Fh) */
    .word psxCdFsRead                   /* A0(60h) */
    .word psxCdFsClose                  /* A0(61h) */
    .word psxCdFsFirstFile              /* A0(62h) */
    .word psxCdFsNextFile               /* A0(63h) */
    .word psxCdFsSetDir                 /* A0(64h) */
    .word psxCardDeviceOpen             /* A0(65h) */
    .word psxCardDeviceRead             /* A0(66h) */
    .word psxCardDeviceWrite            /* A0(67h) */
    .word psxCardDeviceClose            /* A0(68h) */
    .word psxCardDeviceFirstFile        /* A0(69h) */
    .word psxCardDeviceNextFile         /* A0(6Ah) */
    .word psxCardDeviceDelete           /* A0(6Bh) */
    .word psxCardDeviceUndelete         /* A0(6Ch) */
    .word psxCardDeviceFormat           /* A0(6Dh) */
    .word psxCardDeviceRename           /* A0(6Eh) */
    /*
     * ALIAS-2: not in any device's operation table, and published only here.
     * Which subsystem owns it is unestablished; what it does is not.
     */
    .word psxClearFileError             /* A0(6Fh) */
    .word psxCardLoadBothChannels       /* A0(70h) */
    .word psxCdFsInit                   /* A0(71h) */
    .word psxCdFsDeinit                 /* A0(72h) */
    NoOp 0x05                           /* A0(73h)-A0(77h) */
    /*
     * CDC-1: the CD-ROM's command interface. A0(78h) is the only one that may start
     * while something else is running, and only over a caller-driven read (CDC-8).
     */
    .word psxCdAsyncSeek                /* A0(78h) */
    NoOp 0x03                           /* A0(79h)-A0(7Bh) */
    .word psxCdAsyncGetStatus           /* A0(7Ch) */
    NoOp 0x01                           /* A0(7Dh) */
    .word psxCdAsyncRead                /* A0(7Eh) */
    NoOp 0x02                           /* A0(7Fh)-A0(80h) */
    .word psxCdAsyncSetMode             /* A0(81h) */
    NoOp 0x0E                           /* A0(82h)-A0(8Fh) */
    /* CDI-1: the CD-ROM's two chain pairs -- verifier, verifier, handler, handler. */
    .word psxCdIrqVerifier              /* A0(90h) */
    .word psxCdDmaIrqVerifier           /* A0(91h) */
    .word psxCdIrqHandler               /* A0(92h) */
    .word psxCdDmaIrqHandler            /* A0(93h) */
    .word psxCdGetLastError             /* A0(94h) */
    .word psxCdInitDriver               /* A0(95h) */
    /* STD-5: C0(12h) calls this and A0(97h) at the end of the file-system init, so the
     * boot registers "cdrom" the way it registers "tty". */
    .word psxAddCdRomDevice             /* A0(96h) */
    .word psxAddMemCardDevice           /* A0(97h) */
    .word psxAddConsoleDevice           /* A0(98h) */
    .word psxAddDummyTtyDevice          /* A0(99h) */
    Unimplemented 0x02                  /* A0(9Ah)-A0(9Bh): self-calling slots, 51 */
    /* TAIL-13: the boot configuration, and the setup rerun SetConf triggers. */
    .word psxSetConf                    /* A0(9Ch) */
    .word psxGetConf                    /* A0(9Dh) */
    .word psxSetCdIrqAutoAck            /* A0(9Eh) */
    .word psxSetMem                     /* A0(9Fh), TAIL-14 */
    .word psxWarmBoot                   /* A0(A0h), TAIL-15 */
    Unimplemented 0x01                  /* A0(A1h): self-calling, 51 */
    /* CDI-3: both nodes at once, and neither call deregisters first. */
    .word psxEnqueueCdIntr              /* A0(A2h) */
    .word psxDequeueCdIntr              /* A0(A3h) */
    /* CDF-1: the drive-facing three. CDF-10: A0(A4h) tests the lookup's answer
     * against 0 where open tests -1. */
    .word psxCdFileFirstSector          /* A0(A4h) */
    .word psxCdReadSectors              /* A0(A5h) */
    .word psxCdWaitDrive                /* A0(A6h) */
    /* DIR-4: the five outcome slots the transport calls and the waits read. */
    .word psxCardCallbackDone           /* A0(A7h) */
    .word psxCardCallbackFailed         /* A0(A8h) */
    .word psxCardCallbackTimeout        /* A0(A9h) */
    .word psxCardCallbackNewCard        /* A0(AAh) */
    .word psxCardInfoOperation          /* A0(ABh) */
    .word psxCardStartLoad              /* A0(ACh) */
    .word psxCardAuto                   /* A0(ADh) */
    .word psxCardCallbackFifth          /* A0(AEh) */
    .word psxCardStartWriteTest         /* A0(AFh) */
    NoOp 0x02                           /* A0(B0h)-A0(B1h) */
    .word psxIoAbortExit                /* A0(B2h) */
    NoOp 0x01                           /* A0(B3h) */
    /*
     * A0(B4h) is a real function this project has not written; A0(B5h)-A0(BFh)
     * are null in every reference image, and SYS-6 deviates from that because a
     * null slot jumps to address zero. Both keep the -1 stub (ALIAS-5).
     */
    Unimplemented 0x0C                  /* A0(B4h)-A0(BFh) */

    .set kA0MasterEntries, (. - kA0Master) / 4
    .ifne kA0MasterEntries - PSX_A0_COUNT
    .error "A0 master entry count does not match PSX_A0_COUNT"
    .endif
