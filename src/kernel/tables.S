/*
 * The B0 and C0 jump tables.
 *
 * Implements docs/spec/02-syscall-layer.md, SYS-3, SYS-6 and SYS-7.
 *
 * Both tables are part of the kernel image and are pinned by the link script to
 * the addresses the platform ABI fixes. They need no installation step -- the
 * relocator puts them where the dispatchers already look.
 *
 * Slots for functions we have not written yet hold `syscallUnimplemented` rather
 * than zero. The reference ROMs leave zeros here, which turns a call to a
 * missing function into a jump to address 0; there is nothing to gain from
 * reproducing that.
 */

#include <psx/hardware.inc>

    /* Fill \n consecutive slots with the unimplemented stub. */
    .macro Unimplemented n
    .rept \n
    .word syscallUnimplemented
    .endr
    .endm

    /*
     * ALIAS-4: slots the reference fills with its own two-instruction do-nothing
     * at kernel 0x35A4. It returns zero and so does ours; the stub above is for
     * entries the reference crashes or hangs on.
     */
    .macro NoOp n
    .rept \n
    .word syscallNoOp
    .endr
    .endm

/* -------------------------------------------------------------------------- */
/* C0 table -- 0x1E defined entries in a 0x80-entry region.                   */
/* -------------------------------------------------------------------------- */

    .section .kernel.c0table, "a", @progbits
    .align 2
    .globl kC0Table
kC0Table:
    .word psxEnqueueTimerAndVblankIrqs   /* C0(00h) */
    .word psxEnqueueSyscallHandler       /* C0(01h) */
    .word psxSysEnqIntRP                /* C0(02h) */
    .word psxSysDeqIntRP                /* C0(03h) */
    .word psxFindFreeEvent              /* C0(04h) */
    .word psxFindFreeThread             /* C0(05h) */
    .word kernelExceptionHandler        /* C0(06h) */
    .word installExceptionVectors       /* C0(07h) */
    .word psxSysInitMemory              /* C0(08h) -- KMEM-1 */
    /*
     * ALIAS-5: the reference points C0(09h) at the kernel image's first
     * instruction, which is the relocator's entry rather than a function with a
     * signature. What a caller would be asking for is unestablished.
     */
    Unimplemented 0x01                  /* C0(09h) */
    .word psxChangeClearRCnt            /* C0(0Ah) */
    Unimplemented 0x01                  /* C0(0Bh) */
    .word psxInitDefInt                 /* C0(0Ch) */
    .word psxSetIrqAutoAck              /* C0(0Dh) */
    NoOp 0x04                           /* C0(0Eh)-C0(11h) */
    .word psxInitFileSystem             /* C0(12h) */
    /* ALIAS-3: CON-5's routine, which C0(12h) above already calls. */
    .word psxOpenStandardDescriptors    /* C0(13h) */
    NoOp 0x01                           /* C0(14h) */
    .word psxCdevInput                  /* C0(15h) */
    .word psxSyncOpenFiles              /* C0(16h) */
    .word psxCircGetc                   /* C0(17h) */
    .word psxCircPutc                   /* C0(18h) */
    .word psxIoAbort                    /* C0(19h) */
    .word psxSetCardFindMode            /* C0(1Ah) */
    .word psxInitConsole                /* C0(1Bh) */
    .word adjustA0Table                 /* C0(1Ch) */
    .word psxCardFindMode               /* C0(1Dh) */

    .set kC0TableDefined, (. - kC0Table) / 4
    .ifne kC0TableDefined - PSX_C0_COUNT
    .error "C0 table entry count does not match PSX_C0_COUNT"
    .endif

    /*
     * Reserved remainder. The B0 table sits at a fixed address 0x200 bytes after
     * this one, and the kernel image has to stay contiguous for the relocator's
     * flat copy, so the gap is filled here rather than left as a hole.
     */
    Unimplemented (PSX_C0_RESERVED - PSX_C0_COUNT)

/* -------------------------------------------------------------------------- */
/* B0 table -- 0x5E entries.                                                  */
/* -------------------------------------------------------------------------- */

    .section .kernel.b0table, "a", @progbits
    .align 2
    .globl kB0Table
kB0Table:
    /* docs/spec/44-kernel-allocator.md, KMEM-1. */
    .word psxKernelMalloc               /* B0(00h) */
    .word psxKernelFree                 /* B0(01h) */
    .word psxSetRCnt                    /* B0(02h) */
    .word psxGetRCnt                    /* B0(03h) */
    .word psxStartRCnt                  /* B0(04h) */
    .word psxStopRCnt                   /* B0(05h) */
    .word psxResetRCnt                  /* B0(06h) */
    .word psxDeliverEvent               /* B0(07h) */
    .word psxOpenEvent                  /* B0(08h) */
    .word psxCloseEvent                 /* B0(09h) */
    .word psxWaitEvent                  /* B0(0Ah) */
    .word psxTestEvent                  /* B0(0Bh) */
    .word psxEnableEvent                /* B0(0Ch) */
    .word psxDisableEvent               /* B0(0Dh) */
    .word psxOpenTh                     /* B0(0Eh) */
    .word psxCloseTh                    /* B0(0Fh) */
    .word psxChangeTh                   /* B0(10h) */
    Unimplemented 0x01                  /* B0(11h) */
    .word psxInitPad                    /* B0(12h) */
    .word psxStartPad                   /* B0(13h) */
    .word psxStopPad                    /* B0(14h) */
    .word psxSetupPad                   /* B0(15h) */
    .word psxUpdatePad                  /* B0(16h) */
    .word kernelReturnFromException      /* B0(17h) */
    .word kernelSetDefaultExitFromException  /* B0(18h) */
    .word kernelSetCustomExitFromException   /* B0(19h) */
    Unimplemented 0x06                  /* B0(1Ah)-B0(1Fh) */
    .word psxUnDeliverEvent             /* B0(20h) */
    Unimplemented 0x11                  /* B0(21h)-B0(31h) */
    .word psxOpen                       /* B0(32h) */
    .word psxLseek                      /* B0(33h) */
    .word psxRead                       /* B0(34h) */
    .word psxWrite                      /* B0(35h) */
    .word psxClose                      /* B0(36h) */
    .word psxIoctl                      /* B0(37h) */
    .word psxExit                       /* B0(38h) */
    .word psxIsatty                     /* B0(39h) */
    .word psxGetc                       /* B0(3Ah) */
    .word psxPutc                       /* B0(3Bh) */
    .word psxGetchar                    /* B0(3Ch) */
    .word psxPutchar                    /* B0(3Dh) */
    /* STD-2b: CHR-8 is closed. */
    .word psxGets                       /* B0(3Eh) */
    .word psxPuts                       /* B0(3Fh) */
    .word psxFileOp40                   /* B0(40h) */
    .word psxFormatDevice               /* B0(41h) */
    .word psxFirstFile                  /* B0(42h) */
    .word psxNextFile                   /* B0(43h) */
    .word psxRenameFile                 /* B0(44h) */
    .word psxDeleteFile                 /* B0(45h) */
    .word psxUndeleteFile               /* B0(46h) */
    .word psxAddDevice                  /* B0(47h) */
    .word psxRemoveDevice               /* B0(48h) */
    .word psxPrintInstalledDevices      /* B0(49h) */
    .word psxInitCard                   /* B0(4Ah) */
    .word psxStartCard                  /* B0(4Bh) */
    .word psxStopCard                   /* B0(4Ch) */
    .word psxCardInfo                   /* B0(4Dh) */
    .word psxCardWrite                  /* B0(4Eh) */
    .word psxCardRead                   /* B0(4Fh) */
    .word psxNewCard                    /* B0(50h) */
    /* docs/spec/45-shift-jis-font.md, FONT-1. B0(52h) is a reserved stub. */
    .word psxSjisGlyphAddress           /* B0(51h) */
    Unimplemented 0x01                  /* B0(52h) */
    .word psxSjisGlyphIndex             /* B0(53h) */
    .word psxGetErrno                   /* B0(54h) */
    .word psxGetError                   /* B0(55h) */
    .word getC0TableAddr                /* B0(56h) */
    .word getB0TableAddr                /* B0(57h) */
    .word psxCardPort                   /* B0(58h) */
    .word psxFileOp4C                   /* B0(59h) */
    Unimplemented 0x01                  /* B0(5Ah) */
    .word psxChangeClearPad             /* B0(5Bh) */
    .word psxCardState                  /* B0(5Ch) */
    .word psxCardWait                   /* B0(5Dh) */

    .set kB0TableEntries, (. - kB0Table) / 4
    .ifne kB0TableEntries - PSX_B0_COUNT
    .error "B0 table entry count does not match PSX_B0_COUNT"
    .endif
