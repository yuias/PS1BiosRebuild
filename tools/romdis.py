#!/usr/bin/env python3
"""Disassemble a raw PSX image, or a slice of one, at a chosen VMA.

llvm-objdump has no equivalent of GNU objdump's `-b binary`, so the image is
wrapped into an ELF via an `.incbin` stub and placed at the requested address by
an explicit link script. Everything then reads as ordinary MIPS with correct
branch and jump targets.

The default VMA is 0xBFC00000, where the ROM is mapped. Regions that are copied
elsewhere before running must be disassembled at the address they run from, or
every computed jump target is wrong -- the kernel image is the main example:

    # whole ROM, at its reset address
    tools/romdis.py assets/SCPH-7000.bin

    # ROM offset range
    tools/romdis.py assets/SCPH-7000.bin --range 0x150 0x260

    # the kernel: ROM 0x10000..+0x8BF0, but it runs from 0x500 (kuseg)
    tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500

`--range` is always given in run-time addresses, never file offsets, so it reads
the same as the addresses in the output:

    tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 \
        --range 0xeb0 0xf20
"""

from __future__ import annotations

import argparse
import pathlib
import shutil
import subprocess
import sys
import tempfile

DEFAULT_VMA = 0xBFC00000
LLVM_SUFFIX = "-22"


def toolPath(name: str) -> str:
    for candidate in (f"{name}{LLVM_SUFFIX}", name):
        found = shutil.which(candidate)
        if found:
            return found
    sys.exit(f"romdis: cannot find {name}{LLVM_SUFFIX} or {name} on PATH")


def buildWrapperElf(blob: pathlib.Path, vma: int,
                    workdir: pathlib.Path) -> pathlib.Path:
    stub = workdir / "wrap.S"
    # as_posix(): a Windows path's backslashes would be read as escapes inside the
    # assembler string literal. Forward slashes work on every host.
    stub.write_text(
        '.section .image, "ax"\n'
        f'.incbin "{blob.resolve().as_posix()}"\n'
    )

    # An explicit output-section address keeps lld from reserving space for the
    # ELF headers ahead of the contents, which would shift every address.
    script = workdir / "wrap.ld"
    script.write_text(f"SECTIONS {{ .image {vma:#x} : {{ *(.image) }} }}\n")

    obj = workdir / "wrap.o"
    elf = workdir / "wrap.elf"

    subprocess.run(
        [toolPath("clang"), "--target=mipsel-none-elf", "-march=mips1",
         "-c", str(stub), "-o", str(obj)],
        check=True, stderr=subprocess.DEVNULL,
    )
    subprocess.run(
        [toolPath("ld.lld"), "-T", str(script), "-o", str(elf), str(obj),
         "-e", hex(vma)],
        check=True, stderr=subprocess.DEVNULL,
    )
    return elf


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", type=pathlib.Path)
    parser.add_argument("--vma", type=lambda s: int(s, 0), default=DEFAULT_VMA,
                        help=f"address the code runs from (default {DEFAULT_VMA:#x})")
    parser.add_argument("--slice", nargs=2, metavar=("OFFSET", "LENGTH"),
                        type=lambda s: int(s, 0),
                        help="carve a sub-region out of the file first")
    parser.add_argument("--range", nargs=2, metavar=("START", "END"),
                        type=lambda s: int(s, 0),
                        help="limit output to this run-time address range")
    args = parser.parse_args()

    data = args.image.read_bytes()
    if args.slice:
        offset, length = args.slice
        if offset + length > len(data):
            sys.exit(f"romdis: slice {offset:#x}+{length:#x} exceeds "
                     f"{args.image} ({len(data):#x} bytes)")
        data = data[offset:offset + length]

    cmd_tail = []
    if args.range:
        start, end = args.range
        cmd_tail = [f"--start-address={start:#x}", f"--stop-address={end:#x}"]

    with tempfile.TemporaryDirectory(prefix="romdis-") as tmp:
        tmpdir = pathlib.Path(tmp)
        blob = tmpdir / "image.bin"
        blob.write_bytes(data)
        elf = buildWrapperElf(blob, args.vma, tmpdir)
        subprocess.run(
            [toolPath("llvm-objdump"), "-d", "--mcpu=mips1",
             "--no-show-raw-insn", "--print-imm-hex", str(elf), *cmd_tail],
            check=True,
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
