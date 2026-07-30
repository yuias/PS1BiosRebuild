#!/usr/bin/env python3
"""Dump the A0/B0/C0 syscall jump tables out of a PSX BIOS image.

The three tables live in different places and get there by different routes:

  A0  copied at init from a ROM-resident master to RAM 0x200. Most entries point
      back into ROM, so those functions execute uncached in place.
  B0  static inside the kernel image, already at its final RAM address.
  C0  static inside the kernel image, likewise.

Nothing here is hardcoded per image. The table bases are recovered from the
dispatcher instruction sequence, and the A0 master's extent from the installer's
copy bounds, so the tool works unchanged on images whose layout differs --
SCPH-1000's A0 master sits at a different address and holds two fewer entries
than the v4.x ones.

Usage:
    tools/dumpvectors.py assets/SCPH-7000.bin
    tools/dumpvectors.py assets/SCPH-7000.bin --table a0
    tools/dumpvectors.py assets/SCPH-7000.bin --layout
    tools/dumpvectors.py assets/SCPH-7000.bin --compare assets/SCPH-1000.bin
"""

from __future__ import annotations

import argparse
import pathlib
import struct
import sys

ROM_BASE = 0xBFC00000
ROM_SIZE = 0x80000

# The kernel image's location in ROM and the address it is relocated to. Both are
# recovered from the ROM's own relocator rather than assumed.
KERNEL_RAM_DEFAULT = 0x500

# --- Instruction encodings used for pattern matching -------------------------
#
# Matching on encodings rather than on disassembled text keeps this independent
# of llvm-objdump's formatting.

SLL_T1_T1_2 = 0x00094880   # sll $t1, $t1, 2
ADD_T0_T0_T1 = 0x01094020  # add $t0, $t0, $t1
LW_T0_0_T0 = 0x8D080000    # lw  $t0, 0($t0)

MASK_HI16 = 0xFFFF0000


def lui(rt: int, imm: int) -> int:
    return 0x3C000000 | (rt << 16) | (imm & 0xFFFF)


def addiuOp(rt: int, rs: int) -> int:
    """Upper half of `addiu rt, rs, imm`, for masked comparison."""
    return 0x24000000 | (rs << 21) | (rt << 16)


def signed16(v: int) -> int:
    return v - 0x10000 if v & 0x8000 else v


class Image:
    def __init__(self, path: pathlib.Path):
        self.path = path
        self.data = path.read_bytes()
        if len(self.data) != ROM_SIZE:
            sys.exit(f"dumpvectors: {path} is {len(self.data)} bytes, "
                     f"expected {ROM_SIZE}")
        count = ROM_SIZE // 4
        self.words = struct.unpack(f"<{count}I", self.data)

        self.kernel_rom, self.kernel_size, self.kernel_ram = self._findRelocator()
        self.a0_src, self.a0_end = self._findA0Installer()
        self.vec_src, self.vec_end, self.vec_dst = self._findVectorInstaller()
        self.a0_base, self.b0_base, self.c0_base = self._findDispatchers()

    # -- raw access ----------------------------------------------------------

    def romWord(self, cpu_addr: int) -> int:
        return self.words[(cpu_addr - ROM_BASE) // 4]

    def kernelWord(self, ram_addr: int) -> int:
        off = self.kernel_rom + (ram_addr - self.kernel_ram)
        return self.words[off // 4]

    # -- structure discovery -------------------------------------------------

    def _findRelocator(self) -> tuple[int, int, int]:
        """Recover (rom offset, byte count, ram address) of the kernel image.

        The relocator loads the ROM source with `lui $a0, 0xBFCn`, the length
        with `ori $a2, $zero, imm`, and the destination with
        `lui $a1, 0xA000` / `addiu $a1, $a1, imm`.
        """
        for i in range(len(self.words) - 5):
            if (self.words[i] & MASK_HI16) != (lui(4, 0) & MASK_HI16):
                continue
            src_hi = self.words[i] & 0xFFFF
            if not 0xBFC0 <= src_hi <= 0xBFC7:
                continue
            if self.words[i + 1] != lui(5, 0xA000):
                continue
            window = self.words[i + 2:i + 6]
            length = ram = None
            for w in window:
                if (w & 0xFFFF0000) == 0x34060000:            # ori $a2, $zero, imm
                    length = w & 0xFFFF
                elif (w & MASK_HI16) == addiuOp(5, 5):        # addiu $a1, $a1, imm
                    ram = signed16(w & 0xFFFF)
            if length and ram is not None:
                rom_off = ((src_hi << 16) - ROM_BASE) & 0xFFFFFFFF
                return rom_off, length, ram
        sys.exit(f"dumpvectors: could not locate the kernel relocator in "
                 f"{self.path.name}")

    def _findCopyLoop(self, dst_imm: int,
                      src_hi: int) -> tuple[int, int]:
        """Find `lui $a0,hi; lui $a1,hi; addiu $a0..; addiu $a1..; addiu $a2,$zero,dst`.

        Returns the (source, end) bounds the loop copies from.
        """
        want_dst = 0x24060000 | (dst_imm & 0xFFFF)  # addiu $a2, $zero, dst_imm
        for i in range(4, len(self.words)):
            if self.words[i] != want_dst:
                continue
            a, b, c, d = self.words[i - 4:i]
            if a != lui(4, src_hi) or b != lui(5, src_hi):
                continue
            if (c & MASK_HI16) != addiuOp(4, 4):
                continue
            if (d & MASK_HI16) != addiuOp(5, 5):
                continue
            base = src_hi << 16
            return base + signed16(c & 0xFFFF), base + signed16(d & 0xFFFF)
        sys.exit(f"dumpvectors: could not locate the copy loop targeting "
                 f"{dst_imm:#x} in {self.path.name}")

    def _findA0Installer(self) -> tuple[int, int]:
        return self._findCopyLoop(dst_imm=0x200, src_hi=0xBFC0)

    def _findVectorInstaller(self) -> tuple[int, int, int]:
        src, end = self._findCopyLoop(dst_imm=0xA0, src_hi=0xA000)
        return src, end, 0xA0

    def _findDispatchers(self) -> tuple[int, int, int]:
        """Recover the three table bases from the dispatcher stubs.

        Every dispatcher ends with the same three instructions:
            sll $t1, $t1, 2 ; add $t0, $t0, $t1 ; lw $t0, 0($t0)
        The base is loaded immediately before, either as a single
        `addiu $t0, $zero, imm` or as `lui $t0, 0` + `addiu $t0, $t0, imm`.
        """
        bases: list[tuple[int, int]] = []  # (kernel ram addr of stub, base)
        start = self.kernel_rom // 4
        stop = (self.kernel_rom + self.kernel_size) // 4
        for i in range(start, stop - 2):
            if (self.words[i] != SLL_T1_T1_2
                    or self.words[i + 1] != ADD_T0_T0_T1
                    or self.words[i + 2] != LW_T0_0_T0):
                continue
            prev = self.words[i - 1]
            if (prev & 0xFFFF0000) == 0x24080000:        # addiu $t0, $zero, imm
                base = signed16(prev & 0xFFFF)
                stub = i - 1
            elif (prev & MASK_HI16) == addiuOp(8, 8):    # addiu $t0, $t0, imm
                base = signed16(prev & 0xFFFF)
                stub = i - 2
            else:
                continue
            ram = self.kernel_ram + (stub * 4 - self.kernel_rom)
            bases.append((ram, base))

        if len(bases) < 3:
            sys.exit(f"dumpvectors: found {len(bases)} dispatchers in "
                     f"{self.path.name}, expected 3")
        # The vector installer copies three consecutive 16-byte trampolines, so
        # the dispatchers appear in A0, B0, C0 order by address.
        bases.sort()
        return bases[0][1], bases[1][1], bases[2][1]

    # -- tables --------------------------------------------------------------

    def a0Table(self) -> list[int]:
        count = (self.a0_end - self.a0_src) // 4
        return [self.romWord(self.a0_src + i * 4) for i in range(count)]

    def _kernelTable(self, base: int, limit: int) -> list[int]:
        """Read a table until the first address that is not a plausible entry.

        Entries are kernel-space code addresses; null slots are unimplemented
        functions and do not terminate the table.
        """
        lo = self.kernel_ram
        hi = self.kernel_ram + self.kernel_size
        out: list[int] = []
        addr = base
        while addr < limit:
            v = self.kernelWord(addr)
            if v != 0 and not (lo <= v < hi and v % 4 == 0):
                break
            out.append(v)
            addr += 4
        # Trailing nulls are reserved space, not entries.
        while out and out[-1] == 0:
            out.pop()
        return out

    def b0Table(self) -> list[int]:
        return self._kernelTable(self.b0_base,
                                 self.kernel_ram + self.kernel_size)

    def c0Table(self) -> list[int]:
        # The C0 table is followed by the B0 table, so stop there.
        return self._kernelTable(self.c0_base, self.b0_base)

    # -- reporting -----------------------------------------------------------

    def classify(self, v: int) -> str:
        if v == 0:
            return "null"
        if ROM_BASE <= v < ROM_BASE + ROM_SIZE:
            return "ROM"
        if self.kernel_ram <= v < self.kernel_ram + self.kernel_size:
            return "kernel"
        if v < self.kernel_ram:
            return "lowmem"
        return "?"

    def printLayout(self) -> None:
        print(f"=== {self.path.name} ===")
        print(f"  kernel image     ROM {ROM_BASE + self.kernel_rom:#010x}"
              f" + {self.kernel_size:#x} -> RAM {self.kernel_ram:#x}")
        print(f"  A0 master        {self.a0_src:#010x} .. {self.a0_end:#010x}"
              f"  ({(self.a0_end - self.a0_src) // 4} entries) -> RAM 0x200")
        print(f"  syscall vectors  {self.vec_src:#010x} .. {self.vec_end:#010x}"
              f"  -> RAM {self.vec_dst:#x}"
              f"  ({(self.vec_end - self.vec_src) // 16} x 16 bytes)")
        print(f"  A0 table base    {self.a0_base:#06x}")
        print(f"  B0 table base    {self.b0_base:#06x}"
              f"  ({len(self.b0Table())} entries)")
        print(f"  C0 table base    {self.c0_base:#06x}"
              f"  ({len(self.c0Table())} entries)")


def dumpTable(image: Image, name: str, entries: list[int], note: str) -> None:
    print(f"=== {name} table: {len(entries)} entries ({note}) ===")
    counts: dict[str, int] = {}
    for i, v in enumerate(entries):
        where = image.classify(v)
        counts[where] = counts.get(where, 0) + 1
        print(f"  {name}({i:02X}h)  " + ("--" if v == 0
                                         else f"{v:#010x}  {where}"))
    print("  -- " + ", ".join(f"{k}={v}" for k, v in sorted(counts.items()))
          + "\n")


def compare(a: Image, b: Image) -> None:
    a.printLayout()
    b.printLayout()
    print()
    for name in ("A0", "B0", "C0"):
        ta = getattr(a, f"{name.lower()}Table")()
        tb = getattr(b, f"{name.lower()}Table")()
        print(f"=== {name}: {a.path.name} vs {b.path.name} ===")
        if len(ta) != len(tb):
            print(f"  entry count: {len(ta)} vs {len(tb)}")
        diffs = 0
        for i, (va, vb) in enumerate(zip(ta, tb)):
            if va != vb:
                diffs += 1
                print(f"  {name}({i:02X}h)  {va:#010x} ({a.classify(va)})"
                      f"  ->  {vb:#010x} ({b.classify(vb)})")
        print(f"  -- {min(len(ta), len(tb)) - diffs} identical, "
              f"{diffs} differ\n")


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", type=pathlib.Path)
    parser.add_argument("--table", choices=("a0", "b0", "c0", "all"),
                        default="all")
    parser.add_argument("--layout", action="store_true",
                        help="print discovered addresses only")
    parser.add_argument("--compare", type=pathlib.Path)
    args = parser.parse_args()

    image = Image(args.image)

    if args.compare:
        compare(image, Image(args.compare))
        return 0

    image.printLayout()
    print()
    if args.layout:
        return 0

    if args.table in ("a0", "all"):
        dumpTable(image, "A0", image.a0Table(),
                  f"master {image.a0_src:#x}, installed to "
                  f"{image.a0_base:#x}")
    if args.table in ("b0", "all"):
        dumpTable(image, "B0", image.b0Table(),
                  f"static at {image.b0_base:#x}")
    if args.table in ("c0", "all"):
        dumpTable(image, "C0", image.c0Table(),
                  f"static at {image.c0_base:#x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
