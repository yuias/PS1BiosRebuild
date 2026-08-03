#!/usr/bin/env python3
"""Build the smallest ISO 9660 image the CD-ROM's file system can read.

docs/spec/39-cdrom-file-system.md, CDF-20a. The self-test's CD-ROM step opens and reads
a file off a real disc in the emulator, so the harness needs a disc -- and generating one
here is better than checking a binary into the tree: the layout is then visible, and it
matches the structures docs/analysis/49-cdrom-directory.md describes field for field.

Deliberately minimal. One primary volume descriptor, a terminator, a type-L path table
with the root in it, one directory and one file:

    LBA 0x10  primary volume descriptor
    LBA 0x11  volume descriptor set terminator
    LBA 0x12  type-L path table
    LBA 0x13  the root directory
    LBA 0x14  SYSTEM.CNF's data
    LBA 0x15  PSX.EXE: header sector, then one sector of program

Usage:

    tools/makeiso.py out.iso
"""

import argparse
import pathlib
import sys

SECTOR = 0x800

PVD_LBA = 0x10
TERMINATOR_LBA = 0x11
PATH_TABLE_LBA = 0x12
ROOT_LBA = 0x13
FILE_LBA = 0x14
EXE_LBA = 0x15
SECTORS = 0x17

# The self-test reads this back and checks its first four bytes, so the content is part
# of the contract between this file and src/kernel/self_test.cpp -- and the boot tail
# parses it for real (TAIL-6/TAIL-7), so this is shaped like a mastered disc's file:
# all four keys, because the parser zeroes the config words first and a file without
# TCB/EVENT lines therefore configures zero TCBs and zero events (the reference's
# parser does the same; shipped discs always carry all four lines).
SYSTEM_CNF = (b"BOOT=cdrom:\\PSX.EXE;1\r\n"
              b"TCB = 4\r\n"
              b"EVENT = 10\r\n"
              b"STACK = 801FFF00\r\n")

# TAIL-17's acceptance program: write POST 0xAA to 0x1F802041 and spin. Hand-encoded
# mipsel words so the harness needs no cross-assembler.
BOOT_POST_CODE = 0xAA
EXE_ENTRY = 0x80010000
EXE_TEXT = bytes()
for word in (
        0x3C081F80,   # lui   $t0, 0x1F80
        0x35082041,   # ori   $t0, $t0, 0x2041
        0x24090000 | BOOT_POST_CODE,  # addiu $t1, $zero, 0xAA
        0xA1090000,   # sb    $t1, 0($t0)
        0x1000FFFF,   # beq   $zero, $zero, .   (branch to self)
        0x00000000,   # nop                     (its delay slot)
):
    EXE_TEXT += word.to_bytes(4, "little")


def psxExe() -> bytes:
    """A PS-EXE: one header sector, one text sector.

    The loader reads the header from file offset 0x10 (LOAD-3) and never looks at a
    signature; the CD's read works in whole sectors, so t_size is one sector.
    """
    image = bytearray(2 * SECTOR)
    header = bytearray(0x3C)
    header[0x00:0x04] = le32(EXE_ENTRY)       # pc0
    header[0x08:0x0C] = le32(EXE_ENTRY)       # t_addr
    header[0x0C:0x10] = le32(SECTOR)          # t_size
    image[0x10:0x10 + len(header)] = header
    image[SECTOR:SECTOR + len(EXE_TEXT)] = EXE_TEXT
    return bytes(image)


def le32(value: int) -> bytes:
    return value.to_bytes(4, "little")


def both32(value: int) -> bytes:
    """ISO stores its 32-bit fields twice. The BIOS reads the little-endian half."""
    return value.to_bytes(4, "little") + value.to_bytes(4, "big")


def both16(value: int) -> bytes:
    return value.to_bytes(2, "little") + value.to_bytes(2, "big")


def dirRecord(lba: int, size: int, name: bytes, directory: bool) -> bytes:
    """A directory record: 33 fixed bytes, the name, then a pad to an even length."""
    length = 33 + len(name)
    length += length & 1
    rec = bytearray(length)
    rec[0] = length
    rec[1] = 0                                    # extended attribute length
    rec[2:10] = both32(lba)
    rec[10:18] = both32(size)
    rec[18:25] = bytes([0x7E, 1, 1, 0, 0, 0, 0])  # 2026-01-01 00:00:00 GMT
    rec[25] = 0x02 if directory else 0x00         # flags
    rec[26] = 0                                   # file unit size
    rec[27] = 0                                   # interleave gap
    rec[28:32] = both16(1)                        # volume sequence number
    rec[32] = len(name)
    rec[33:33 + len(name)] = name
    return bytes(rec)


def pathRecord(lba: int, parent: int, name: bytes) -> bytes:
    """A type-L path table record: 8 fixed bytes, the name, then a pad to even."""
    rec = bytearray(8 + len(name))
    rec[0] = len(name)
    rec[1] = 0
    rec[2:6] = le32(lba)
    rec[6:8] = parent.to_bytes(2, "little")
    rec[8:8 + len(name)] = name
    if len(rec) & 1:
        rec += b"\0"
    return bytes(rec)


def primaryVolumeDescriptor(pathTableBytes: int, rootRecord: bytes) -> bytes:
    pvd = bytearray(SECTOR)
    pvd[0] = 1                                    # descriptor type: primary
    pvd[1:6] = b"CD001"                           # what loadVolume checks for
    pvd[6] = 1                                    # version
    pvd[8:40] = b" " * 32                         # system identifier
    pvd[40:72] = b"PS1BIOSREBUILD".ljust(32)      # volume identifier
    pvd[80:88] = both32(SECTORS)                  # volume space size -- the stamp's seed
    pvd[120:124] = both16(1)                      # volume set size
    pvd[124:128] = both16(1)                      # volume sequence number
    pvd[128:132] = both16(SECTOR)                 # logical block size
    pvd[132:140] = both32(pathTableBytes)         # path table size
    pvd[140:144] = le32(PATH_TABLE_LBA)           # type-L path table -- the second read
    pvd[156:156 + len(rootRecord)] = rootRecord   # the root, whose extent is unaligned
    for start, end in ((190, 318), (318, 446), (446, 574), (574, 702), (702, 739)):
        pvd[start:end] = b" " * (end - start)
    pvd[881] = 1                                  # file structure version
    return bytes(pvd)


def build() -> bytes:
    image = bytearray(SECTORS * SECTOR)

    root = dirRecord(ROOT_LBA, SECTOR, b"\x00", True)

    exe = psxExe()

    directory = bytearray()
    directory += dirRecord(ROOT_LBA, SECTOR, b"\x00", True)   # "."
    directory += dirRecord(ROOT_LBA, SECTOR, b"\x01", True)   # ".."
    directory += dirRecord(FILE_LBA, len(SYSTEM_CNF), b"SYSTEM.CNF;1", False)
    directory += dirRecord(EXE_LBA, len(exe), b"PSX.EXE;1", False)
    if len(directory) > SECTOR:
        sys.exit("makeiso: the root directory does not fit in one sector")

    pathTable = pathRecord(ROOT_LBA, 1, b"\x00")

    image[PVD_LBA * SECTOR:PVD_LBA * SECTOR + SECTOR] = primaryVolumeDescriptor(
        len(pathTable), root)

    terminator = bytearray(SECTOR)
    terminator[0] = 0xFF
    terminator[1:6] = b"CD001"
    terminator[6] = 1
    image[TERMINATOR_LBA * SECTOR:TERMINATOR_LBA * SECTOR + SECTOR] = terminator

    image[PATH_TABLE_LBA * SECTOR:PATH_TABLE_LBA * SECTOR + len(pathTable)] = pathTable
    image[ROOT_LBA * SECTOR:ROOT_LBA * SECTOR + len(directory)] = directory
    image[FILE_LBA * SECTOR:FILE_LBA * SECTOR + len(SYSTEM_CNF)] = SYSTEM_CNF
    image[EXE_LBA * SECTOR:EXE_LBA * SECTOR + len(exe)] = exe
    return bytes(image)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", type=pathlib.Path)
    args = parser.parse_args()
    args.out.write_bytes(build())
    print(f"makeiso: wrote {args.out} ({SECTORS * SECTOR} bytes)")


if __name__ == "__main__":
    main()
