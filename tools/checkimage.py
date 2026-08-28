#!/usr/bin/env python3
"""Check a built BIOS image against the requirements in docs/spec/.

This turns the specifications into something the build can enforce. The link
script already asserts the addresses it controls; this covers the parts it cannot
see -- table contents, dispatcher encodings, and the image's overall shape.

Symbol addresses come from the ELF, content from the flattened binary, because
several requirements are about what actually lands in the ROM.

Usage:
    tools/checkimage.py build/bios.elf build/bios.bin
"""

from __future__ import annotations

import argparse
import pathlib
import shutil
import struct
import subprocess
import sys

ROM_BASE = 0xBFC00000
ROM_SIZE = 0x80000

# From docs/spec/02-syscall-layer.md.
A0_TABLE = 0x200
A0_COUNT = 0xC0
B0_TABLE = 0x874
B0_COUNT = 0x5E
C0_TABLE = 0x674
C0_COUNT = 0x1E
C0_RESERVED = (B0_TABLE - C0_TABLE) // 4
KERNEL_BASE = 0x500
TRAMPOLINE_SIZE = 0x10

# From docs/spec/51-system-info.md, SINF-2. BOOT-4 fixes the address; the fields inside
# it are an interface because A0(B4h) reports three of them.
ROM_ID_BLOCK = 0xBFC00100

# From docs/spec/49-boot-screen.md, SCR-1a: 256 pixels wide over FONT-1's 16-pixel cell.
SCREEN_COLUMNS = 16

# From docs/spec/08-setjmp-longjmp.md, JMP-2. Register number -> buffer offset.
# setjmp/longjmp are assembly, so tests/ cannot reach them; decoding the offsets out
# of the image is what stands in for a runtime check (JMP-6).
JMPBUF_LAYOUT = {
    31: 0x00,  # $ra
    29: 0x04,  # $sp
    30: 0x08,  # $fp
    16: 0x0C,  # $s0
    17: 0x10,
    18: 0x14,
    19: 0x18,
    20: 0x1C,
    21: 0x20,
    22: 0x24,
    23: 0x28,  # $s7
    28: 0x2C,  # $gp
}
JMPBUF_BYTES = 0x30

# Slots whose occupant is pinned by spec, with the requirement each one comes from
# so a failure names the right document. Wiring a function to the wrong number
# produces an image that works until something calls it, so the mapping is worth
# asserting rather than eyeballing.
PINNED_A0_SLOTS: dict[int, tuple[str, str]] = {
    # docs/spec/46-boot-tail.md, TAIL-13 through TAIL-15: the boot configuration and
    # the warm boot, the four slots docs/analysis/61 §8 found the table survey missed.
    0x9C: ("psxSetConf", "TAIL-13"),
    0x9D: ("psxGetConf", "TAIL-13"),
    0x9F: ("psxSetMem", "TAIL-14"),
    0xA0: ("psxWarmBoot", "TAIL-15"),
    # docs/spec/43-program-loader.md, LOAD-1.
    0x41: ("psxLoadHeader", "LOAD-1"),
    0x42: ("psxLoad", "LOAD-1"),
    0x43: ("psxExec", "LOAD-1"),
    0x51: ("psxLoadExec", "LOAD-1"),
    # docs/spec/42-gpu.md, GPU-1.
    0x46: ("psxGpuWriteRect", "GPU-1"),
    0x47: ("psxGpuSendDma", "GPU-1"),
    0x48: ("psxGpuControl", "GPU-1"),
    0x49: ("psxGpuCommand", "GPU-1"),
    0x4A: ("psxGpuCommandWords", "GPU-1"),
    0x4B: ("psxGpuSendList", "GPU-1"),
    0x4C: ("psxGpuAbort", "GPU-1"),
    0x4D: ("psxGpuStatus", "GPU-1"),
    0x4E: ("psxGpuSync", "GPU-1"),
    # docs/spec/05-numeric-conversion.md, CVT-1. 0x0B (atof) and 0x13/0x14
    # (setjmp/longjmp) are absent: still on the stub.
    0x0A: ("psxTodigit", "CVT-1"),
    0x0C: ("psxStrtoul", "CVT-1"),
    0x0D: ("psxStrtol", "CVT-1"),
    0x0E: ("psxAbs", "CVT-1"),
    0x0F: ("psxLabs", "CVT-1"),
    0x10: ("psxAtoi", "CVT-1"),
    0x11: ("psxAtol", "CVT-1"),
    0x12: ("psxAtob", "CVT-1"),
    0x25: ("psxToupper", "CVT-1"),
    0x26: ("psxTolower", "CVT-1"),
    # docs/spec/08-setjmp-longjmp.md, JMP-1.
    0x13: ("psxSetjmp", "JMP-1"),
    0x14: ("psxLongjmp", "JMP-1"),
    # docs/spec/07-sort-and-search.md, SORT-1.
    0x31: ("psxQsort", "SORT-1"),
    0x35: ("psxLsearch", "SORT-1"),
    0x36: ("psxBsearch", "SORT-1"),
    # docs/spec/06-heap-and-random.md, RAND-1 and HEAP-1.
    0x2F: ("psxRand", "RAND-1"),
    0x30: ("psxSrand", "RAND-1"),
    0x33: ("psxMalloc", "HEAP-1"),
    0x34: ("psxFree", "HEAP-1"),
    0x37: ("psxCalloc", "HEAP-1"),
    0x38: ("psxRealloc", "HEAP-1"),
    0x39: ("psxInitHeap", "HEAP-1"),
    # docs/spec/04-string-functions.md, STR-1. 0x23 (strtok) is intentionally
    # absent: it stays on the unimplemented stub, see STR-9.
    0x15: ("psxStrcat", "STR-1"),
    0x16: ("psxStrncat", "STR-1"),
    0x17: ("psxStrcmp", "STR-1"),
    0x18: ("psxStrncmp", "STR-1"),
    0x19: ("psxStrcpy", "STR-1"),
    0x1A: ("psxStrncpy", "STR-1"),
    0x1B: ("psxStrlen", "STR-1"),
    0x1C: ("psxIndex", "STR-1"),
    0x1D: ("psxRindex", "STR-1"),
    0x1E: ("psxStrchr", "STR-1"),
    0x1F: ("psxStrrchr", "STR-1"),
    0x20: ("psxStrpbrk", "STR-1"),
    0x21: ("psxStrspn", "STR-1"),
    0x22: ("psxStrcspn", "STR-1"),
    0x24: ("psxStrstr", "STR-1"),
    0x27: ("psxBcopy", "MEM-1"),
    0x28: ("psxBzero", "MEM-1"),
    0x29: ("psxBcmp", "MEM-1"),
    0x2A: ("psxMemcpy", "MEM-1"),
    0x2B: ("psxMemset", "MEM-1"),
    0x2C: ("psxMemmove", "MEM-1"),
    0x2D: ("psxMemcmp", "MEM-1"),
    0x2E: ("psxMemchr", "MEM-1"),
    # docs/spec/23-console-and-init.md, CON-1.
    0x99: ("psxAddDummyTtyDevice", "CON-1"),
    # docs/spec/27-serial-console.md, SIO-1.
    0x98: ("psxAddConsoleDevice", "SIO-1"),
    # docs/spec/33-card-directory.md, DIR-12 and DIR-4.
    0x97: ("psxAddMemCardDevice", "DIR-12"),
    0xA7: ("psxCardCallbackDone", "DIR-4"),
    0xA8: ("psxCardCallbackFailed", "DIR-4"),
    0xA9: ("psxCardCallbackTimeout", "DIR-4"),
    0xAA: ("psxCardCallbackNewCard", "DIR-4"),
    0xAB: ("psxCardInfoOperation", "DIR-8c"),
    0xAD: ("psxCardAuto", "DIR-5c"),
    # docs/spec/37-cdrom-interrupts.md, CDI-1.
    0x90: ("psxCdIrqVerifier", "CDI-1"),
    0x91: ("psxCdDmaIrqVerifier", "CDI-1"),
    0x92: ("psxCdIrqHandler", "CDI-1"),
    0x93: ("psxCdDmaIrqHandler", "CDI-1"),
    0x9E: ("psxSetCdIrqAutoAck", "CDI-6a"),
    0xA2: ("psxEnqueueCdIntr", "CDI-3"),
    0xA3: ("psxDequeueCdIntr", "CDI-3"),
    # docs/spec/38-cdrom-commands.md, CDC-1.
    0x78: ("psxCdAsyncSeek", "CDC-1"),
    0x7C: ("psxCdAsyncGetStatus", "CDC-1"),
    0x7E: ("psxCdAsyncRead", "CDC-1"),
    0x81: ("psxCdAsyncSetMode", "CDC-1"),
    0x94: ("psxCdGetLastError", "CDC-1"),
    0x95: ("psxCdInitDriver", "CDC-1"),
    # docs/spec/39-cdrom-file-system.md, CDF-1. Four of these are duplicate pairs --
    # A0(54h)/A0(71h) and A0(56h)/A0(72h) are the same function, and A0(62h)-A0(64h)
    # publish three device entry points raw.
    0x54: ("psxCdFsInit", "CDF-1"),
    0x71: ("psxCdFsInit", "CDF-1"),
    0x56: ("psxCdFsDeinit", "CDF-1"),
    0x72: ("psxCdFsDeinit", "CDF-1"),
    0x62: ("psxCdFsFirstFile", "CDF-1"),
    0x63: ("psxCdFsNextFile", "CDF-1"),
    0x64: ("psxCdFsSetDir", "CDF-1"),
    # docs/spec/50-published-aliases.md, ALIAS-1. The three above are the same thing and
    # predate the requirement; these are the rest of it. Each is one implementation with
    # two publications -- here and in its device's operation table (ALIAS-1b) -- so a pin
    # that named the wrong function would leave the device working and the alias lying.
    0x5B: ("psxSerialInit", "ALIAS-1"),
    0x5C: ("psxSerialOpen", "ALIAS-1"),
    0x5D: ("psxSerialTransfer", "ALIAS-1"),
    0x5E: ("psxSerialIoctl", "ALIAS-1"),
    0x5F: ("psxCdFsOpen", "ALIAS-1"),
    0x60: ("psxCdFsRead", "ALIAS-1"),
    0x61: ("psxCdFsClose", "ALIAS-1"),
    0x65: ("psxCardDeviceOpen", "ALIAS-1"),
    0x66: ("psxCardDeviceRead", "ALIAS-1"),
    0x67: ("psxCardDeviceWrite", "ALIAS-1"),
    0x68: ("psxCardDeviceClose", "ALIAS-1"),
    0x69: ("psxCardDeviceFirstFile", "ALIAS-1"),
    0x6A: ("psxCardDeviceNextFile", "ALIAS-1"),
    0x6B: ("psxCardDeviceDelete", "ALIAS-1"),
    0x6C: ("psxCardDeviceUndelete", "ALIAS-1"),
    0x6D: ("psxCardDeviceFormat", "ALIAS-1"),
    0x6E: ("psxCardDeviceRename", "ALIAS-1"),
    0x6F: ("psxClearFileError", "ALIAS-2"),
    0x96: ("psxAddCdRomDevice", "CDF-1"),
    0xA4: ("psxCdFileFirstSector", "CDF-1"),
    0xA5: ("psxCdReadSectors", "CDF-1"),
    0xA6: ("psxCdWaitDrive", "CDF-1"),
    # docs/spec/36-card-async-api.md, AOP-5 .. AOP-7. 0x55 and 0x70 are one function.
    0x55: ("psxCardLoadBothChannels", "AOP-7"),
    0x70: ("psxCardLoadBothChannels", "AOP-7"),
    0xAC: ("psxCardStartLoad", "AOP-5"),
    0xAF: ("psxCardStartWriteTest", "AOP-6"),
    0xAE: ("psxCardCallbackFifth", "DIR-4"),
    # docs/spec/28-io-abort.md, ABORT-1.
    0xB2: ("psxIoAbortExit", "ABORT-1"),
    # docs/spec/51-system-info.md, SINF-1.
    0xB4: ("psxGetSystemInfo", "SINF-1"),
    # docs/spec/25-printf.md, PRN-1.
    0x3F: ("psxPrintf", "PRN-1"),
    0x44: ("flushCache", "SYS-9"),
    0x45: ("installSyscallVectors", "SYS-9"),
}

# Kernel-resident tables. Unlike the A0 slots these hold kernel addresses, so the
# ROM-residency check does not apply to them.
# docs/analysis/51-published-stubs.md. Twenty-three table entries in the reference point at
# a four-instruction thunk that calls the slot itself, so calling one loops forever. They
# are reserved numbers, not defects (51 SS1), and HEAP-9's decision is that ours stay on
# the unimplemented stub -- which returns.
#
# Pinned so that a later group cannot quietly fill one: putting a real function in one of
# these means deciding that the reference publishes it for something, and that decision
# should be visible in a diff.
SELF_CALLING_SLOTS: dict[str, tuple[int, ...]] = {
    "A0": (0x3A, 0x40, 0x4F, 0x50, 0x52, 0x53, 0x9A, 0x9B, 0xA1),
    "B0": (0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x21, 0x22, 0x23, 0x2A, 0x2B, 0x52, 0x5A),
    "C0": (0x0B,),
}

# docs/spec/50-published-aliases.md, ALIAS-4a. Slots the reference fills with its own
# two-instruction do-nothing -- 0xBFC06FDC in ROM, 0x35A4 in the kernel -- both of which
# return zero. Ours answer zero too, which is what separates them from SELF_CALLING_SLOTS
# above: there the reference hangs and -1 is an improvement, here it does not and -1 would
# be a deviation.
#
# Pinned in the same spirit and for the same reason (ALIAS-4b): a three-way assignment
# that is only a convention is one refactor away from being two-way again.
NO_OP_SLOTS: dict[str, tuple[int, ...]] = {
    "A0": (*range(0x00, 0x0A), *range(0x3B, 0x3F), *range(0x57, 0x5B),
           *range(0x73, 0x78), *range(0x79, 0x7C), 0x7D, 0x7F, 0x80,
           *range(0x82, 0x90), 0xB0, 0xB1, 0xB3),
    "C0": (0x0E, 0x0F, 0x10, 0x11, 0x14),
}

PINNED_B0_SLOTS: dict[int, tuple[str, str]] = {
    # docs/spec/40-gets-and-exit.md, STD-1.
    0x38: ("psxExit", "STD-1"),
    0x3E: ("psxGets", "STD-1"),
    # docs/spec/12-threads.md, THR-1.
    0x0E: ("psxOpenTh", "THR-1"),
    0x0F: ("psxCloseTh", "THR-1"),
    0x10: ("psxChangeTh", "THR-1"),
    # docs/spec/16-root-counters.md, RCNT-1.
    0x02: ("psxSetRCnt", "RCNT-1"),
    0x03: ("psxGetRCnt", "RCNT-1"),
    0x04: ("psxStartRCnt", "RCNT-1"),
    0x05: ("psxStopRCnt", "RCNT-1"),
    0x06: ("psxResetRCnt", "RCNT-1"),
    # docs/spec/15-deliver-event.md, DLV-1.
    0x07: ("psxDeliverEvent", "DLV-1"),
    # docs/spec/20-device-table.md, DEV-1.
    0x47: ("psxAddDevice", "DEV-1"),
    0x48: ("psxRemoveDevice", "DEV-1"),
    0x49: ("psxPrintInstalledDevices", "DEV-1"),
    # docs/spec/21-file-descriptor-table.md, FD-1. The six other fd-taking slots stay on
    # the stub: each dispatches through a device entry point that is not established yet.
    0x54: ("psxGetErrno", "FD-1"),
    0x55: ("psxGetError", "FD-1"),
    # docs/spec/41-controller-pad.md, PAD-1.
    0x12: ("psxInitPad", "PAD-1"),
    0x13: ("psxStartPad", "PAD-1"),
    0x14: ("psxStopPad", "PAD-1"),
    0x15: ("psxSetupPad", "PAD-1"),
    0x16: ("psxUpdatePad", "PAD-1"),
    # docs/spec/45-shift-jis-font.md, FONT-1.
    0x51: ("psxSjisGlyphAddress", "FONT-1"),
    0x53: ("psxSjisGlyphIndex", "FONT-1"),
    # docs/spec/44-kernel-allocator.md, KMEM-1.
    0x00: ("psxKernelMalloc", "KMEM-1"),
    0x01: ("psxKernelFree", "KMEM-1"),
    # docs/spec/29-card-request-queue.md, CARD-1.
    0x4A: ("psxInitCard", "CARD-1"),
    0x4B: ("psxStartCard", "CARD-1"),
    0x4C: ("psxStopCard", "CARD-1"),
    0x4D: ("psxCardInfo", "CARD-1"),
    0x4E: ("psxCardWrite", "CARD-1"),
    0x4F: ("psxCardRead", "CARD-1"),
    0x50: ("psxNewCard", "CARD-1"),
    0x58: ("psxCardPort", "CARD-1"),
    0x5B: ("psxChangeClearPad", "CARD-1"),
    0x5C: ("psxCardState", "CARD-1"),
    0x5D: ("psxCardWait", "CARD-1"),
    # docs/spec/22-file-functions.md, FILE-1. B0(38h) exit is not in the group.
    0x32: ("psxOpen", "FILE-1"),
    0x33: ("psxLseek", "FILE-1"),
    0x34: ("psxRead", "FILE-1"),
    0x35: ("psxWrite", "FILE-1"),
    0x36: ("psxClose", "FILE-1"),
    0x37: ("psxIoctl", "FILE-1"),
    0x39: ("psxIsatty", "FILE-1"),
    # docs/spec/35-directory-api.md, DAPI-1. Eight slots, one device entry point each.
    0x40: ("psxFileOp40", "DAPI-1"),
    0x41: ("psxFormatDevice", "DAPI-1"),
    0x42: ("psxFirstFile", "DAPI-1"),
    0x43: ("psxNextFile", "DAPI-1"),
    0x44: ("psxRenameFile", "DAPI-1"),
    0x45: ("psxDeleteFile", "DAPI-1"),
    0x46: ("psxUndeleteFile", "DAPI-1"),
    0x59: ("psxFileOp4C", "DAPI-1"),
    # docs/spec/24-character-io.md, CHR-1. 0x3E (gets) stays on the stub, see CHR-8.
    0x3A: ("psxGetc", "CHR-1"),
    0x3B: ("psxPutc", "CHR-1"),
    0x3C: ("psxGetchar", "CHR-1"),
    0x3D: ("psxPutchar", "CHR-1"),
    0x3F: ("psxPuts", "CHR-1"),
    # docs/spec/17-wait-and-undeliver.md, WAIT-1.
    0x0A: ("psxWaitEvent", "WAIT-1"),
    0x20: ("psxUnDeliverEvent", "WAIT-1"),
    # docs/spec/11-event-descriptors.md, EVT-1.
    0x08: ("psxOpenEvent", "EVT-1"),
    0x09: ("psxCloseEvent", "EVT-1"),
    0x0B: ("psxTestEvent", "EVT-1"),
    0x0C: ("psxEnableEvent", "EVT-1"),
    0x0D: ("psxDisableEvent", "EVT-1"),
    # docs/spec/09-exception-entry.md, EXC-1.
    0x17: ("kernelReturnFromException", "EXC-1"),
    0x18: ("kernelSetDefaultExitFromException", "EXC-1"),
    0x19: ("kernelSetCustomExitFromException", "EXC-1"),
    # docs/spec/02-syscall-layer.md, SYS-3.
    0x56: ("getC0TableAddr", "SYS-3"),
    0x57: ("getB0TableAddr", "SYS-3"),
}

PINNED_C0_SLOTS: dict[int, tuple[str, str]] = {
    # docs/spec/50-published-aliases.md, ALIAS-3. CON-5's opener, which C0(12h) already
    # calls; the slot is the part that was missing.
    0x13: ("psxOpenStandardDescriptors", "ALIAS-3"),
    # docs/spec/14-interrupt-nodes.md, IRQ-1.
    0x00: ("psxEnqueueTimerAndVblankIrqs", "IRQ-1"),
    # docs/spec/13-syscall-handler.md, SYSC-1.
    0x01: ("psxEnqueueSyscallHandler", "SYSC-1"),
    # docs/spec/16-root-counters.md, RCNT-1.
    0x0A: ("psxChangeClearRCnt", "RCNT-1"),
    # docs/spec/19-default-interrupts.md, DEFI-1.
    0x0C: ("psxInitDefInt", "DEFI-1"),
    0x0D: ("psxSetIrqAutoAck", "DEFI-1"),
    # docs/spec/22-file-functions.md, FILE-1.
    0x16: ("psxSyncOpenFiles", "FILE-1"),
    # docs/spec/23-console-and-init.md, CON-1.
    0x12: ("psxInitFileSystem", "CON-1"),
    0x1B: ("psxInitConsole", "CON-1"),
    # docs/spec/33-card-directory.md, DIR-10. Kernel-resident because C0 entry points
    # are, and reached from the ROM-resident lookup through the vector.
    0x1A: ("psxSetCardFindMode", "DIR-10"),
    0x1D: ("psxCardFindMode", "DIR-10"),
    # docs/spec/26-console-ring.md, RING-1.
    0x15: ("psxCdevInput", "RING-1"),
    0x17: ("psxCircGetc", "RING-1"),
    0x18: ("psxCircPutc", "RING-1"),
    0x19: ("psxIoAbort", "RING-1"),
    # docs/spec/12-threads.md, THR-1.
    0x05: ("psxFindFreeThread", "THR-1"),
    # docs/spec/11-event-descriptors.md, EVT-1.
    0x04: ("psxFindFreeEvent", "EVT-1"),
    # docs/spec/10-exception-chains.md, CHAIN-1.
    0x02: ("psxSysEnqIntRP", "CHAIN-1"),
    0x03: ("psxSysDeqIntRP", "CHAIN-1"),
    0x06: ("kernelExceptionHandler", "EXC-1"),
    0x07: ("installExceptionVectors", "SYS-10"),
    0x1C: ("adjustA0Table", "SYS-7"),
}

failures: list[str] = []


def check(condition: bool, requirement: str, detail: str) -> None:
    if not condition:
        failures.append(f"{requirement}: {detail}")


def toolPath(name: str) -> str:
    for candidate in (f"{name}-22", name):
        found = shutil.which(candidate)
        if found:
            return found
    sys.exit(f"checkimage: cannot find {name} on PATH")


def readSymbols(elf: pathlib.Path) -> dict[str, int]:
    out = subprocess.run([toolPath("llvm-nm"), str(elf)],
                         check=True, capture_output=True, text=True).stdout
    symbols: dict[str, int] = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            symbols[parts[2]] = int(parts[0], 16)
    return symbols


def readSymbolSizes(elf: pathlib.Path) -> dict[str, int]:
    """Sizes from the ELF symbol table, for checks that need a function's last word."""
    out = subprocess.run([toolPath("llvm-readelf"), "--symbols", str(elf)],
                         check=True, capture_output=True, text=True).stdout
    sizes: dict[str, int] = {}
    for line in out.splitlines():
        parts = line.split()
        # Num: Value Size Type Bind Vis Ndx Name
        if len(parts) >= 8 and parts[0].endswith(":"):
            try:
                sizes[parts[7]] = int(parts[2], 0)
            except ValueError:
                continue
    return sizes


def readFunctions(elf: pathlib.Path) -> list[tuple[str, int, int]]:
    """(name, address, size) for every sized FUNC symbol.

    Scanning by function rather than by section is what keeps constants out: `.kernel`
    holds code and data in one section, and a lookup table decodes as a perfectly
    plausible jump instruction.
    """
    out = subprocess.run([toolPath("llvm-readelf"), "--symbols", str(elf)],
                         check=True, capture_output=True, text=True).stdout
    functions: list[tuple[str, int, int]] = []
    for line in out.splitlines():
        parts = line.split()
        # Num: Value Size Type Bind Vis Ndx Name
        if len(parts) < 8 or not parts[0].endswith(":") or parts[3] != "FUNC":
            continue
        try:
            addr, size = int(parts[1], 16), int(parts[2], 0)
        except ValueError:
            continue
        if size:
            functions.append((parts[7], addr, size))
    return functions


class Rom:
    """The flattened image, addressable by both ROM and kernel-RAM address."""

    def __init__(self, binary: pathlib.Path, symbols: dict[str, int],
                 symbol_sizes: dict[str, int] | None = None):
        self.data = binary.read_bytes()
        self.symbols = symbols
        self.symbols_size = symbol_sizes or {}
        # The kernel's ROM offset is the difference between its load address and
        # the ROM base; the link script exports the load address for the
        # relocator, so it is available here too.
        self.kernel_rom = symbols["__kernel_rom_start"] - ROM_BASE
        self.kernel_size = symbols["__kernel_size"]

    def romWord(self, cpu_addr: int) -> int:
        off = cpu_addr - ROM_BASE
        return struct.unpack("<I", self.data[off:off + 4])[0]

    def romBytes(self, cpu_addr: int, count: int) -> bytes:
        off = cpu_addr - ROM_BASE
        return self.data[off:off + count]

    def kernelWord(self, ram_addr: int) -> int:
        off = self.kernel_rom + (ram_addr - KERNEL_BASE)
        return struct.unpack("<I", self.data[off:off + 4])[0]

    def isKernelAddr(self, v: int) -> bool:
        return KERNEL_BASE <= v < KERNEL_BASE + self.kernel_size and v % 4 == 0

    def isRomAddr(self, v: int) -> bool:
        return ROM_BASE <= v < ROM_BASE + ROM_SIZE and v % 4 == 0


def checkImageShape(rom: Rom) -> None:
    check(len(rom.data) == ROM_SIZE, "image",
          f"size is {len(rom.data)}, expected {ROM_SIZE}")

    # BOOT-1: the first instruction stores to the BIOS delay register. Encoded as
    # `lui $t1, 0x1F80` -- the reset stub loads the memory controller base first.
    first = rom.romWord(ROM_BASE)
    check((first >> 16) == 0x3C09 and (first & 0xFFFF) == 0x1F80, "BOOT-1",
          f"first instruction is {first:#010x}, expected `lui $t1, 0x1F80`")

    check(rom.symbols["_reset"] == ROM_BASE, "BOOT-1",
          f"_reset is at {rom.symbols['_reset']:#x}")

    # BOOT-3: stage 1 must not reach the identification block. Stage 2 is the
    # first thing after it, so its address bounds the stub.
    boot_init = rom.symbols.get("romBootInit")
    check(boot_init is not None and boot_init >= 0xBFC00100, "BOOT-3",
          f"romBootInit is at {boot_init if boot_init is None else hex(boot_init)}, "
          f"so the reset stub overlaps 0xBFC00100")


def checkTrampolines(rom: Rom) -> None:
    # SYS-2/SYS-3: four 16-byte trampolines, the last three of which the ROM
    # installer block-copies to 0xA0.
    expected = {
        "kernelEntry": KERNEL_BASE,
        "trampolineA0": KERNEL_BASE + 1 * TRAMPOLINE_SIZE,
        "trampolineB0": KERNEL_BASE + 2 * TRAMPOLINE_SIZE,
        "trampolineC0": KERNEL_BASE + 3 * TRAMPOLINE_SIZE,
    }
    for name, addr in expected.items():
        check(rom.symbols.get(name) == addr, "SYS-2",
              f"{name} is at {rom.symbols.get(name, 0):#x}, expected {addr:#x}")


def dispatcherBase(rom: Rom, dispatcher_addr: int) -> int | None:
    """Recover the table base a dispatcher uses.

    Matches the same instruction sequence the analysis tooling looks for in the
    reference ROMs, so a passing check means our dispatchers are recognisable in
    exactly the same way.
    """
    w0 = rom.kernelWord(dispatcher_addr)
    w1 = rom.kernelWord(dispatcher_addr + 4)
    w2 = rom.kernelWord(dispatcher_addr + 8)
    w3 = rom.kernelWord(dispatcher_addr + 12)
    if w1 != 0x00094880:        # sll $t1, $t1, 2
        return None
    if w2 != 0x01094020:        # add $t0, $t0, $t1
        return None
    if w3 != 0x8D080000:        # lw $t0, 0($t0)
        return None
    if (w0 & 0xFFFF0000) != 0x24080000:   # addiu $t0, $zero, imm
        return None
    return w0 & 0xFFFF


def checkDispatchers(rom: Rom) -> None:
    for name, want in (("dispatchA0", A0_TABLE), ("dispatchB0", B0_TABLE),
                       ("dispatchC0", C0_TABLE)):
        addr = rom.symbols.get(name)
        if addr is None:
            check(False, "SYS-3", f"{name} is missing")
            continue
        got = dispatcherBase(rom, addr)
        check(got == want, "SYS-3",
              f"{name} table base is {got if got is None else hex(got)}, "
              f"expected {want:#x}")


def checkTables(rom: Rom) -> None:
    stub = rom.symbols.get("syscallUnimplemented")
    check(stub is not None, "SYS-6", "syscallUnimplemented is missing")

    # SYS-3: the two static tables must be at their ABI addresses.
    check(rom.symbols.get("kC0Table") == C0_TABLE, "SYS-3",
          f"kC0Table is at {rom.symbols.get('kC0Table', 0):#x}")
    check(rom.symbols.get("kB0Table") == B0_TABLE, "SYS-3",
          f"kB0Table is at {rom.symbols.get('kB0Table', 0):#x}")

    # SYS-6: no null slots anywhere, including the C0 table's reserved tail.
    for name, base, count in (("C0", C0_TABLE, C0_RESERVED),
                              ("B0", B0_TABLE, B0_COUNT)):
        for i in range(count):
            v = rom.kernelWord(base + i * 4)
            check(v != 0, "SYS-6", f"{name}({i:02X}h) is null")
            check(rom.isKernelAddr(v) or rom.isRomAddr(v), "SYS-6",
                  f"{name}({i:02X}h) = {v:#010x} is not a code address")

    # SYS-5: the A0 master fills the table region exactly.
    master = rom.symbols.get("kA0Master")
    check(master is not None, "SYS-5", "kA0Master is missing")
    if master is None:
        return
    for i in range(A0_COUNT):
        v = rom.romWord(master + i * 4)
        check(v != 0, "SYS-6", f"A0({i:02X}h) is null")
        check(rom.isKernelAddr(v) or rom.isRomAddr(v), "SYS-6",
              f"A0({i:02X}h) = {v:#010x} is not a code address")

    # The word just past the master must not be part of it -- that is the
    # off-by-one the reference v4.x ROMs have.
    check(A0_TABLE + A0_COUNT * 4 == KERNEL_BASE, "SYS-5",
          "A0 table does not end exactly at the kernel base")

    # The kernel tables' pinned slots. Same reasoning as the A0 ones: a slot wired to
    # the wrong function works until something calls it. These hold kernel addresses,
    # so the residency check is the opposite of the A0 one.
    for table_base, pinned, table_name in (
            (B0_TABLE, PINNED_B0_SLOTS, "B0"),
            (C0_TABLE, PINNED_C0_SLOTS, "C0")):
        for slot, (name, requirement) in pinned.items():
            want = rom.symbols.get(name)
            if want is None:
                check(False, requirement, f"{name} is missing")
                continue
            got = rom.kernelWord(table_base + slot * 4)
            check(got == want, requirement,
                  f"{table_name}({slot:02X}h) = {got:#010x}, expected {name} "
                  f"at {want:#010x}")
            check(rom.isKernelAddr(want), requirement,
                  f"{name} at {want:#010x} is not in the relocated kernel")

    # FONT-6: the generated glyph blocks are present, ROM-resident and the right size.
    # A build whose font failed to regenerate would otherwise link an old or truncated
    # table and nothing else would notice.
    fontBlocks = (
        ("kPsxFontNonKanjiBlock", 524 * 30),
        ("kPsxFontKanjiBlock", 2965 * 30),
    )
    for name, size in fontBlocks:
        addr = rom.symbols.get(name)
        if addr is None:
            check(False, "FONT-6", f"{name} is missing")
            continue
        check(rom.isRomAddr(addr), "FONT-6", f"{name} at {addr:#010x} is not ROM-resident")
        # A block of the right size cannot be all zero: the map is dense, so every cell
        # holds a glyph, and a run of 30 zero bytes at the end would mean a short file.
        tail = rom.romBytes(addr + size - 30, 30)
        check(any(tail), "FONT-6", f"{name}'s last glyph is blank -- the table is short")

    # The pinned slots hold the right function, and A-functions are ROM-resident.
    stub = rom.symbols.get("syscallUnimplemented")
    if stub is None:
        check(False, "STUB-1", "syscallUnimplemented is missing")
    else:
        # The A0 master lives in ROM and the other two in the relocated kernel, so the two
        # halves are read through different accessors.
        for table_name, slots in SELF_CALLING_SLOTS.items():
            for slot in slots:
                if table_name == "A0":
                    got = rom.romWord(master + slot * 4)
                else:
                    base = B0_TABLE if table_name == "B0" else C0_TABLE
                    got = rom.kernelWord(base + slot * 4)
                check(got == stub, "STUB-1",
                      f"{table_name}({slot:02X}h) = {got:#010x}, expected the "
                      f"unimplemented stub -- docs/analysis/51-published-stubs.md")

    # ALIAS-4b: the other half of the assignment. Checked against a different symbol, so
    # a stub accidentally collapsed into one function fails here rather than passing both.
    noop = rom.symbols.get("syscallNoOp")
    if noop is None:
        check(False, "ALIAS-4", "syscallNoOp is missing")
    else:
        check(noop != stub, "ALIAS-4", "syscallNoOp and syscallUnimplemented are one symbol")
        for table_name, slots in NO_OP_SLOTS.items():
            for slot in slots:
                if table_name == "A0":
                    got = rom.romWord(master + slot * 4)
                else:
                    got = rom.kernelWord(C0_TABLE + slot * 4)
                check(got == noop, "ALIAS-4",
                      f"{table_name}({slot:02X}h) = {got:#010x}, expected the no-op stub "
                      f"-- docs/spec/50-published-aliases.md")

    for slot, (name, requirement) in PINNED_A0_SLOTS.items():
        want = rom.symbols.get(name)
        if want is None:
            check(False, requirement, f"{name} is missing")
            continue
        got = rom.romWord(master + slot * 4)
        check(got == want, requirement,
              f"A0({slot:02X}h) = {got:#010x}, expected {name} at {want:#010x}")
        # A-functions execute in place from ROM; a slot pointing into the relocated
        # kernel would mean the function landed in the wrong section.
        check(rom.isRomAddr(want), requirement,
              f"{name} at {want:#010x} is not ROM-resident")


def decodeKernelStores(rom: Rom, addr: int, count: int, base_reg: int,
                       max_offset: int | None = None) -> dict[int, int]:
    """Decode `sw` instructions based on `base_reg` into {register: offset}.

    Kernel-address variant of decodeMemoryOps, and it scans rather than requiring
    consecutive stores, because the handler interleaves them with other work.

    max_offset excludes stores at or above it *while scanning*, not afterwards: a
    register used as scratch to fill a later slot would otherwise overwrite its own
    genuine save entry.
    """
    found: dict[int, int] = {}
    for i in range(count):
        word = rom.kernelWord(addr + i * 4)
        if (word >> 26) != 0x2B:            # sw
            continue
        if ((word >> 21) & 0x1F) != base_reg:
            continue
        offset = word & 0xFFFF
        if max_offset is not None and offset >= max_offset:
            continue
        found[(word >> 16) & 0x1F] = offset
    return found


def decodeMemoryOps(rom: Rom, addr: int, count: int,
                    opcode: int) -> dict[int, int]:
    """Decode `count` consecutive sw/lw instructions into {register: offset}.

    Stops at the first instruction that is not the expected opcode based at $a0, so a
    reordered or missing store shows up as a short result rather than a wrong one.
    """
    found: dict[int, int] = {}
    for i in range(count):
        word = rom.romWord(addr + i * 4)
        if (word >> 26) != opcode:
            continue
        base = (word >> 21) & 0x1F
        if base != 4:            # $a0, the buffer pointer
            continue
        reg = (word >> 16) & 0x1F
        found[reg] = word & 0xFFFF
    return found


def checkSetjmpLayout(rom: Rom) -> None:
    """JMP-2/JMP-3: buffer offsets and return values, read out of the image."""
    for name, opcode, label in (("psxSetjmp", 0x2B, "sw"),
                                ("psxLongjmp", 0x23, "lw")):
        addr = rom.symbols.get(name)
        if addr is None:
            check(False, "JMP-1", f"{name} is missing")
            continue
        check(rom.isRomAddr(addr), "JMP-1",
              f"{name} at {addr:#010x} is not ROM-resident")

        # A generous window: the bodies are 13-14 instructions.
        got = decodeMemoryOps(rom, addr, 16, opcode)
        for reg, offset in JMPBUF_LAYOUT.items():
            actual = got.get(reg)
            check(actual == offset, "JMP-2",
                  f"{name}: ${reg} is at offset "
                  f"{'absent' if actual is None else hex(actual)}, "
                  f"expected {offset:#x} ({label})")
        extra = set(got) - set(JMPBUF_LAYOUT)
        check(not extra, "JMP-2",
              f"{name} touches unexpected registers {sorted(extra)}")
        for offset in got.values():
            check(offset < JMPBUF_BYTES, "JMP-2",
                  f"{name}: offset {offset:#x} is past the {JMPBUF_BYTES:#x}-byte buffer")

    # JMP-3: setjmp returns $zero, longjmp returns $a1.
    #
    # Decoded rather than compared against a literal word, because `move` has no
    # encoding of its own: the reference assembler picked `addu rd, rs, $zero` and
    # clang picks `or rd, rs, $zero`. Both are accepted -- the choice is not
    # observable, and pinning one would fail on a toolchain change for no reason.
    def isMoveToV0(word: int, source_reg: int) -> bool:
        if (word >> 26) != 0:                    # SPECIAL
            return False
        if (word & 0x3F) not in (0x21, 0x25):    # addu, or
            return False
        rs = (word >> 21) & 0x1F
        rt = (word >> 16) & 0x1F
        rd = (word >> 11) & 0x1F
        return rs == source_reg and rt == 0 and rd == 2

    setjmp = rom.symbols.get("psxSetjmp")
    if setjmp is not None:
        # The move sits in the delay slot of the final `jr`, i.e. last of 14.
        word = rom.romWord(setjmp + 13 * 4)
        check(isMoveToV0(word, 0), "JMP-3",
              f"setjmp does not end by moving $zero into $v0 (got {word:#010x})")

    longjmp = rom.symbols.get("psxLongjmp")
    if longjmp is not None:
        word = rom.romWord(longjmp)
        check(isMoveToV0(word, 5), "JMP-3",
              f"longjmp does not start by moving $a1 into $v0 (got {word:#010x})")


def checkExceptionEntry(rom: Rom) -> None:
    """EXC-3 and EXC-8, decoded out of the image."""
    handler = rom.symbols.get("kernelExceptionHandler")
    if handler is None:
        check(False, "EXC-1", "kernelExceptionHandler is missing")
    else:
        # EXC-3: every GPR except $zero saved at N * 4 from $k0, plus the five named
        # slots. The offsets are ABI -- an installed handler reads them -- so a
        # transposition here is a silent corruption of somebody else's registers.
        # Restricted to the GPR region: the named slots at 0x80+ are written from
        # whatever scratch register is free, so counting those as register saves would
        # attribute them to the wrong register.
        saves = decodeKernelStores(rom, handler, 90, base_reg=26,
                                   max_offset=0x80)
        # $zero has nothing to save, and $k0 is the base register the sequence is built
        # on, so it cannot save itself. Both slots stay untouched, as in the reference.
        for reg in range(1, 32):
            if reg == 26:
                continue
            actual = saves.get(reg)
            check(actual == reg * 4, "EXC-3",
                  f"handler saves ${reg} at "
                  f"{'nothing' if actual is None else hex(actual)}, "
                  f"expected {reg * 4:#x}")
        check(0 not in saves, "EXC-3", "handler writes $zero's slot")
        check(26 not in saves, "EXC-3",
              "handler writes $k0's slot, which the reference leaves dead")

    ret = rom.symbols.get("kernelReturnFromException")
    if ret is None:
        check(False, "EXC-1", "kernelReturnFromException is missing")
        return

    # EXC-8: must end `jr $k0` then `rfe` in the delay slot. Checked mechanically
    # because getting it wrong returns to user code still in kernel mode with
    # interrupts masked -- a failure that surfaces long after the exception.
    size = rom.symbols_size.get("kernelReturnFromException")
    if size is None or size < 8:
        check(False, "EXC-8", "kernelReturnFromException has no size information")
        return
    jr_word = rom.kernelWord(ret + size - 8)
    rfe_word = rom.kernelWord(ret + size - 4)
    check(jr_word == 0x03400008, "EXC-8",
          f"kernelReturnFromException does not end with `jr $k0` "
          f"(got {jr_word:#010x})")
    check(rfe_word == 0x42000010, "EXC-8",
          f"`rfe` is not in the delay slot of the return (got {rfe_word:#010x})")


# PATCH-2: the exception entry's first fourteen words, byte-fixed because libpad
# copies exactly this image over them (docs/spec/47-kernel-patch-surface.md).
PATCH_ENTRY_IMAGE = [
    0x00000000, 0x00000000, 0x241A0100, 0x8F5A0008,
    0x00000000, 0x8F5A0000, 0x00000000, 0x235A0008,
    0xAF410004, 0xAF420008, 0xAF43000C, 0xAF5F007C,
    0x40026800, 0x00000000,
]


def checkPatchSurface(rom: Rom) -> None:
    """PATCH-1..8: the offsets and site shapes games patch (docs/spec/47)."""
    need = ("kernelExceptionHandler", "kernelExceptionHookSlot",
            "kernelExceptionBulkSave", "psxChangeClearPad", "psxPadTickTailBlock",
            "psxPadPollArm", "psxPadPollDisarm", "psxPadControlAckWindow",
            "psxPadExceptionRoutine", "psxPadExceptionMaskCheck",
            "psxPadExceptionDeliver")
    missing = [n for n in need if n not in rom.symbols]
    if missing:
        check(False, "PATCH-1", f"patch-surface symbols missing: {missing}")
        return
    s = rom.symbols
    e = s["kernelExceptionHandler"]
    b = s["psxChangeClearPad"]
    x = s["psxPadExceptionRoutine"]

    # PATCH-1: every anchor-relative offset, in one place.
    for name, anchor, off, req in (
            ("kernelExceptionHookSlot", e, 0x70, "PATCH-4"),
            ("kernelExceptionBulkSave", e, 0xB0, "PATCH-3"),
            ("psxPadTickTailBlock", b, 0x594, "PATCH-6"),
            ("psxPadPollArm", b, 0x884, "PATCH-7"),
            ("psxPadPollDisarm", b, 0x894, "PATCH-7"),
            ("psxPadControlAckWindow", b, 0x9C8, "PATCH-8"),
            ("psxPadExceptionMaskCheck", x, 0x28, "PATCH-5"),
            ("psxPadExceptionDeliver", x, 0x3C, "PATCH-5")):
        check(s[name] - anchor == off, req,
              f"{name} is at +{s[name] - anchor:#x}, expected +{off:#x}")

    # PATCH-2: the entry is the patch's own image, word for word.
    for i, want in enumerate(PATCH_ENTRY_IMAGE):
        got = rom.kernelWord(e + i * 4)
        check(got == want, "PATCH-2",
              f"entry word at +{i * 4:#04x} is {got:#010x}, expected {want:#010x}")

    # PATCH-3/4: the sixteen slack slots ship as NOPs; the hook pair is a runtime
    # write, so the built image must hold the unpatched state.
    for i in range(16):
        got = rom.kernelWord(e + 0x70 + i * 4)
        check(got == 0, "PATCH-3",
              f"entry slack at +{0x70 + i * 4:#x} is {got:#010x}, expected NOP")

    # PATCH-5: the routine's contract slots. Bit 15 of its address must be clear
    # because games reassemble the installed lui/addiu pair unsigned while the CPU
    # sign-extends the addiu.
    check(x & 0x8000 == 0, "PATCH-5",
          f"pad exception routine at {x:#x} would sign-extend in the hook pair")
    check(rom.kernelWord(x + 0x08) == 0x3C031F80, "PATCH-5",
          "routine does not load the I/O base into $v1 at +0x08")
    check(rom.kernelWord(x + 0x38) == 0, "PATCH-5",
          "the replaceable block's fifth word is not a NOP")

    # PATCH-6: eleven words, loads and stores only -- nothing a NOP replacement
    # could strand or a later instruction could depend on.
    for i in range(11):
        got = rom.kernelWord(b + 0x594 + i * 4)
        check(got >> 26 in (0x23, 0x29), "PATCH-6",
              f"poll block word at +{0x594 + i * 4:#x} is {got:#010x}, "
              f"not a load or store")

    # PATCH-7: leaves -- the return sits where the caller's delay-slot store needs it.
    check(rom.kernelWord(b + 0x884 + 8) == 0x03E00008, "PATCH-7",
          "arm leaf's third word is not `jr $ra`")
    check(rom.kernelWord(b + 0x894 + 4) == 0x03E00008, "PATCH-7",
          "disarm leaf's second word is not `jr $ra`")

    # PATCH-8: the displaced word must be position-independent; `lui` is. Nothing
    # after the window may depend on the $ra the caller passed in -- the game's
    # detour enters the window through a jalr, repointing $ra into the window --
    # so the return must reload it from the parking slot first.
    check(rom.kernelWord(b + 0x9C8) == 0x3C041F80, "PATCH-8",
          "detour window's first word is not `lui $a0, 0x1F80`")
    reload_lui = rom.kernelWord(b + 0x9DC)
    check(reload_lui >> 16 == 0x3C08, "PATCH-8",
          "the word past the window does not begin the $ra reload")
    check(rom.kernelWord(b + 0x9E8) == 0x03E00008, "PATCH-8",
          "detour site's return is not at +0x9E8, after the $ra reload")


def checkJumpRegions(rom: Rom, functions: list[tuple[str, int, int]]) -> None:
    """SYS-11: no `j`/`jal` may leave the region it was emitted in.

    `j`/`jal` carry a 26-bit word target and take the top four address bits from the PC,
    so a call between ROM (`0xBFC00000`) and the relocated kernel (`0x00000500`) cannot
    be encoded. The linker does not diagnose it -- it wraps the target and emits a call
    into nothing, which surfaces much later as a reserved-instruction exception a long
    way from the cause.

    This check exists because fifteen such calls shipped past the link script, `tests/`
    and every other check here; see `docs/emulator-harness.md` §4.
    """
    starts = {addr: name for name, addr, _ in functions}

    for name, addr, size in functions:
        in_rom = rom.isRomAddr(addr)
        for offset in range(0, size, 4):
            pc = addr + offset
            word = rom.romWord(pc) if in_rom else rom.kernelWord(pc)
            if (word >> 26) not in (2, 3):          # j, jal
                continue
            target = (pc & 0xF0000000) | ((word & 0x03FFFFFF) << 2)
            if (rom.isRomAddr(target) if in_rom else rom.isKernelAddr(target)):
                continue
            # Reinterpreting the target in the other region recovers what was meant,
            # which is the only genuinely useful half of this diagnostic.
            meant = (target & 0x0FFFFFFF) if in_rom else (target | 0xB0000000)
            callee = starts.get(meant)
            check(False, "SYS-11",
                  f"{name}+{offset:#x} jumps to {target:#010x}, which is in neither "
                  f"region -- it meant {meant:#010x}"
                  f"{'' if callee is None else f' ({callee})'}. A direct jump cannot "
                  f"cross between ROM and the kernel; see SYS-11b.")


def checkSpinsContainLoads(rom: Rom, name: str, requirement: str) -> None:
    """WAIT-3a, CARD-5b: every loop in a spin must contain a load.

    The spin is ended only by an interrupt writing the descriptor's status, so nothing in
    tests/ can reach it -- the same position setjmp and the exception entry are in, and
    the same answer: decode the built image instead (JMP-6, EXC-9).

    A hoisted status read is the failure this exists for, and it leaves a loop body with
    no memory access in it at all, which is mechanical to spot.
    """
    addr = rom.symbols.get(name)
    size = rom.symbols_size.get(name)
    if addr is None or not size:
        check(False, requirement, f"{name} is missing or has no size information")
        return

    words = [rom.kernelWord(addr + off) for off in range(0, size, 4)]

    LOADS = {0x20, 0x21, 0x23, 0x24, 0x25}      # lb, lh, lw, lbu, lhu
    # I-type conditional branches, plus REGIMM (bltz/bgez), all with a 16-bit word offset
    # relative to the delay slot. A backward `j` would not be a compiler-emitted loop here.
    BRANCHES = {0x01, 0x04, 0x05, 0x06, 0x07}

    loops = 0
    for index, word in enumerate(words):
        if (word >> 26) not in BRANCHES:
            continue
        offset = word & 0xFFFF
        if offset < 0x8000:                     # forward branch or self
            continue
        target = index + 1 + (offset - 0x10000)
        if target < 0:
            continue
        loops += 1
        # The delay slot executes as part of the loop, so it counts as body.
        body = words[target:index + 2]
        check(any((w >> 26) in LOADS for w in body), requirement,
              f"{name} loops at +{target * 4:#x} with no load in the body -- "
              f"the status read has been hoisted and the spin cannot terminate")

    check(loops > 0, requirement, f"{name} contains no loop at all")


def checkFlushCacheIsUncached(rom: Rom) -> None:
    # A cache-invalidating routine cannot run from a cached address. ROM is kseg1
    # and never cached, so requiring it to live there is the check.
    addr = rom.symbols.get("flushCache")
    check(addr is not None and rom.isRomAddr(addr), "SYS-10",
          f"flushCache is at {addr if addr is None else hex(addr)}, "
          f"which is not ROM-resident")


# SHELL-8 and SCR-8: neither the shell nor the screen is a published function, and both
# have to execute from ROM -- psxBootTail reaches them by `jal` (SYS-11).
BOOT_SHELL_SYMBOLS = ("psxBootShell", "psxBootShellProbe", "psxCdAsyncGetId",
                      "psxRomCdAsyncGetId", "psxBootScreen", "psxRomSjisGlyphAddress",
                      "psxScreenWideCode", "psxScreenExpandGlyph", "psxScreenLineLength")


def checkBootShell(rom: Rom) -> None:
    """SHELL-8: the shell is ROM-resident, and neither half of it is published."""
    for name in BOOT_SHELL_SYMBOLS:
        addr = rom.symbols.get(name)
        if addr is None:
            check(False, "SHELL-8", f"{name} is missing")
            continue
        # SYS-11a: psxBootTail calls into this and a `jal` cannot cross the region
        # boundary, so a kernel-resident shell would be the SYS-11 fault again.
        check(rom.isRomAddr(addr), "SHELL-8",
              f"{name} at {addr:#010x} is not ROM-resident")

    # SHELL-5: psxCdAsyncGetId is ours and has no slot number in the reference. Putting
    # it in a table would claim an address shipped software may have its own plans for,
    # and "not published" has to be a property of the built image rather than a habit.
    unpublished = {rom.symbols[name] for name in BOOT_SHELL_SYMBOLS
                   if name in rom.symbols}
    master = rom.symbols.get("kA0Master")
    if master is not None:
        for slot in range(A0_COUNT):
            entry = rom.romWord(master + slot * 4)
            check(entry not in unpublished, "SHELL-5",
                  f"A0({slot:02X}h) points at the shell's own code at {entry:#010x}")
    for table, base, count in (("B0", B0_TABLE, B0_COUNT),
                               ("C0", C0_TABLE, C0_RESERVED)):
        for slot in range(count):
            entry = rom.kernelWord(base + slot * 4)
            check(entry not in unpublished, "SHELL-5",
                  f"{table}({slot:02X}h) points at the shell's own code at {entry:#010x}")


def reportSlotCounts(rom: Rom) -> None:
    """Print how each table's slots are spent.

    docs/project-state.md quotes these numbers and README.md repeats them. Deriving them
    here rather than by hand is the point: three categories that a reader cannot tell
    apart by eye -- a real function, ALIAS-4's no-op and SYS-6's stub -- are exactly the
    kind of thing a prose count drifts on.
    """
    stub = rom.symbols.get("syscallUnimplemented")
    noop = rom.symbols.get("syscallNoOp")
    master = rom.symbols.get("kA0Master")
    if stub is None or noop is None or master is None:
        return
    rows = []
    for name, count in (("A0", A0_COUNT), ("B0", B0_COUNT), ("C0", C0_COUNT)):
        real = stubbed = nooped = 0
        for slot in range(count):
            if name == "A0":
                entry = rom.romWord(master + slot * 4)
            else:
                base = B0_TABLE if name == "B0" else C0_TABLE
                entry = rom.kernelWord(base + slot * 4)
            if entry == stub:
                stubbed += 1
            elif entry == noop:
                nooped += 1
            else:
                real += 1
        rows.append(f"{name} {real}/{count} implemented, {nooped} no-op, {stubbed} stub")
    print("checkimage: " + "; ".join(rows))

    # Which of the two configurations this is. The gated build asserts the harness disc's
    # SYSTEM.CNF and halts at POST 0xEE against any other disc, so a gated image in a
    # directory meant to hold the shipping one looks exactly like a boot regression --
    # and CMake will not say so: `-DPSX_SELF_TEST=OFF-DPSX_SELF_TEST=OFF`, which is what a
    # collapsed line continuation produces, caches as a truthy string and configures ON.
    gated = any(name.endswith("runSelfTestEv") for name in rom.symbols)
    print("checkimage: self-test " + ("linked in -- this is the gated build"
                                      if gated else
                                      "absent -- this is the shipping build"))


def checkRomIdBlock(rom: Rom) -> None:
    """SINF-2: the identification block is an interface, so its layout is checked.

    tests/ builds the same struct and so cannot notice a link script that moved it, a
    field reordered under it, or a string long enough to run into the next one. All three
    are decoded out of the image here instead.
    """
    base = rom.symbols.get("kPsxRomId")
    check(base == ROM_ID_BLOCK, "SINF-2",
          f"kPsxRomId is at {base or 0:#x}, expected {ROM_ID_BLOCK:#x}")
    if base is None:
        return

    # SINF-2b: packed decimal, so every nibble has to be a digit -- a hex constant that
    # crept in reads as a date and is not one.
    date = rom.romWord(base)
    digits = f"{date:08x}"
    check(all(c.isdigit() for c in digits), "SINF-2b",
          f"the date word {date:#010x} is not packed decimal")
    month = int(digits[4:6]) if digits[4:6].isdigit() else 0
    day = int(digits[6:8]) if digits[6:8].isdigit() else 0
    check(1 <= month <= 12 and 1 <= day <= 31, "SINF-2b",
          f"the date word {date:#010x} is not a date")

    # SINF-2c: reproduced from the reference, which has 3 in every image.
    check(rom.romWord(base + 4) == 3, "SINF-2c",
          f"kPsxRomId.kind is {rom.romWord(base + 4)}, expected 3")

    # SINF-2, SINF-3: the two strings at the offsets A0(B4h) index 2 and a caller that
    # knows the layout read them at. Each must be terminated inside its own field.
    for offset, size, name in ((0x08, 0x24, "project"), (0x2C, 0x24, "board")):
        field = rom.romBytes(base + offset, size)
        check(0 in field, "SINF-2",
              f"kPsxRomId.{name} is not NUL-terminated inside its {size:#x} bytes")
        text = field.split(b"\0")[0]
        check(len(text) > 0, "SINF-2", f"kPsxRomId.{name} is empty")
        check(all(0x20 <= b < 0x7F for b in text), "SINF-2",
              f"kPsxRomId.{name} = {text!r} is not printable")


def checkBuildStamp(rom: Rom) -> None:
    """SCR-7: the boot screen's third line carries the commit, and it is really in there.

    A generated header is easy to get wrong in a way that still builds -- an empty define,
    a stale file left behind by an older configure. What the screen prints is a string in
    the image, so that is what gets checked.
    """
    marker = b"BUILD "
    at = rom.data.find(marker)
    if at < 0:
        check(False, "SCR-7", "the boot screen's build line is not in the image")
        return
    end = rom.data.find(b"\0", at)
    stamp = rom.data[at + len(marker):end] if end > 0 else b""
    check(len(stamp) > 0, "SCR-7", "the build line carries no stamp at all")
    # SCR-1a: sixteen columns, six of them spent on "BUILD ".
    check(len(stamp) <= SCREEN_COLUMNS - len(marker), "SCR-7",
          f"the stamp {stamp!r} does not fit the screen's {SCREEN_COLUMNS} columns")
    check(all(0x20 <= b < 0x7F for b in stamp), "SCR-7",
          f"the stamp {stamp!r} is not printable")


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("elf", type=pathlib.Path)
    parser.add_argument("binary", type=pathlib.Path)
    args = parser.parse_args()

    symbols = readSymbols(args.elf)
    rom = Rom(args.binary, symbols, readSymbolSizes(args.elf))
    functions = readFunctions(args.elf)

    checkImageShape(rom)
    checkTrampolines(rom)
    checkDispatchers(rom)
    checkTables(rom)
    checkSetjmpLayout(rom)
    checkExceptionEntry(rom)
    checkPatchSurface(rom)
    checkBootShell(rom)
    checkRomIdBlock(rom)
    checkBuildStamp(rom)
    checkJumpRegions(rom, functions)
    checkSpinsContainLoads(rom, "psxWaitEvent", "WAIT-3a")
    checkSpinsContainLoads(rom, "psxCardWait", "CARD-5b")
    checkFlushCacheIsUncached(rom)

    if failures:
        print(f"checkimage: {len(failures)} requirement(s) not met:",
              file=sys.stderr)
        for f in failures:
            print(f"  {f}", file=sys.stderr)
        return 1

    print("checkimage: all checked requirements met")
    reportSlotCounts(rom)
    return 0


if __name__ == "__main__":
    sys.exit(main())
