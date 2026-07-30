#!/usr/bin/env python3
"""Locate jump tables in a PSX kernel image by scanning for pointer runs.

A jump table is a contiguous run of words that are all plausible code addresses
within the image. Scanning for such runs finds every table mechanically, without
having to follow the control flow that installs them -- useful when a table is
populated at runtime and never appears as a literal in the disassembly.

Zero words are tolerated inside a run because unimplemented table slots are left
null, and a null slot in the middle of a table must not split it.

Usage:
    tools/findtables.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500
"""

from __future__ import annotations

import argparse
import pathlib
import struct
import sys

# Below this length a pointer run is more likely to be incidental data than a
# table. Tuned so the smallest real table in the kernel (0x1E entries) is well
# clear of the threshold while stray 4-8 word coincidences are dropped.
MIN_RUN_ENTRIES = 12


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", type=pathlib.Path)
    parser.add_argument("--slice", nargs=2, metavar=("OFFSET", "LENGTH"),
                        type=lambda s: int(s, 0), required=True)
    parser.add_argument("--vma", type=lambda s: int(s, 0), required=True)
    parser.add_argument("--min-entries", type=int, default=MIN_RUN_ENTRIES)
    args = parser.parse_args()

    offset, length = args.slice
    data = args.image.read_bytes()[offset:offset + length]
    if len(data) != length:
        sys.exit(f"findtables: slice exceeds {args.image}")

    base, end = args.vma, args.vma + length
    words = struct.unpack(f"<{length // 4}I", data[:length // 4 * 4])

    def isPointer(v: int) -> bool:
        return v == 0 or (base <= v < end and v % 4 == 0)

    runs = []
    run_start = None
    for i, v in enumerate(words):
        if isPointer(v):
            if run_start is None:
                run_start = i
        else:
            if run_start is not None:
                runs.append((run_start, i))
                run_start = None
    if run_start is not None:
        runs.append((run_start, len(words)))

    print(f"image {args.image.name} slice {offset:#x}+{length:#x} "
          f"at vma {base:#x}..{end:#x}")
    print(f"runs of >= {args.min_entries} pointer-like words:\n")

    for start, stop in runs:
        entries = stop - start
        if entries < args.min_entries:
            continue
        # A run that is entirely null is padding, not a table.
        nonzero = sum(1 for v in words[start:stop] if v)
        if nonzero == 0:
            continue
        print(f"  {base + start * 4:#08x} .. {base + stop * 4:#08x}  "
              f"{entries:4d} entries, {nonzero:4d} populated, "
              f"{entries - nonzero:4d} null")

    return 0


if __name__ == "__main__":
    sys.exit(main())
