#!/usr/bin/env python3
"""Boot a disc image on the shipping build and judge the run (PATCH-10).

The acceptance for docs/spec/47-kernel-patch-surface.md: a title that patches the
kernel at run time (Ace Combat 2, SLPS-00830) must get through its pad init and
keep running, and a title that patches nothing (Tales of Phantasia, SLPS-01770)
must keep booting alongside. Discs are not repository material -- assets/ is
gitignored -- so a missing disc is a *skip*, not a failure, and CI without assets
stays green.

The judgement is deliberately simple, because the emulator's TTY log is the only
window into a headless run:

  fail  -- a CPU fault is in the log ("reserved opcode", "unknown instruction"),
           or the boot never handed over to the disc's program.
  pass  -- the program ran for the whole observation window without faulting.

The pad banners double as progress markers when present, but their absence is not
a failure: not every title uses the outdated driver.

Usage:
    tools/runtitle.py assets/SLPS-00830.CUE
    tools/runtitle.py assets/SLPS-01770.CUE --bios build-nost/bios.bin --seconds 60
"""

from __future__ import annotations

import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

FAULTS = ("reserved opcode", "unknown instruction", "Invalid PC")
HANDOVER = "tail: boot file"


def findEmulator(explicit: str | None) -> str:
    for candidate in (explicit, os.environ.get("PCSX_REDUX")):
        if candidate:
            path = pathlib.Path(candidate).expanduser()
            if path.is_file():
                return str(path)
            sys.exit(f"runtitle: {candidate} is not a file")
    for name in ("pcsx-redux", "PCSX-Redux-HEAD-x86_64.AppImage"):
        found = shutil.which(name)
        if found:
            return found
    sys.exit("runtitle: no emulator found. Pass --emulator or set $PCSX_REDUX; "
             "docs/emulator-harness.md §2 has the download.")


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("disc", type=pathlib.Path, help="CUE or ISO to boot")
    parser.add_argument("--bios", type=pathlib.Path,
                        default=pathlib.Path("build-nost/bios.bin"))
    parser.add_argument("--emulator")
    parser.add_argument("--seconds", type=int, default=90,
                        help="observation window after launch (default 90)")
    args = parser.parse_args()

    if not args.disc.is_file():
        # The disc is licensed material that cannot ship with the repository.
        print(f"runtitle: {args.disc} not present -- skipped, not failed")
        return 0
    if not args.bios.is_file():
        sys.exit(f"runtitle: {args.bios} does not exist -- build it first "
                 "(README.md 'Booting a disc')")

    emulator = findEmulator(args.emulator)
    with tempfile.TemporaryDirectory(prefix="runtitle-") as tmp:
        log = pathlib.Path(tmp) / "run.log"
        card = pathlib.Path(tmp) / "card.mcd"
        argv = [emulator, "-cli", "-logfile", str(log), "-interpreter",
                "-memcard1", str(card),
                "-iso", str(args.disc), "-bios", str(args.bios), "-run"]
        proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + args.seconds
            text = ""
            while time.monotonic() < deadline:
                time.sleep(2)
                text = log.read_text(errors="replace") if log.is_file() else ""
                if any(f in text for f in FAULTS):
                    break
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
        text = log.read_text(errors="replace") if log.is_file() else ""

    for fault in FAULTS:
        if fault in text:
            line = next(l for l in text.splitlines() if fault in l)
            print(f"runtitle: FAIL -- the CPU faulted: {line.strip()}")
            return 1
    if HANDOVER not in text:
        print("runtitle: FAIL -- the boot never handed over to the disc's program")
        return 1

    markers = [m for m in ("pad: type accepted", "pad: two-port controller driver")
               if m in text]
    detail = f", pad driver up ({len(markers)} marker(s))" if markers else ""
    print(f"runtitle: the title ran {args.seconds}s without faulting{detail}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
