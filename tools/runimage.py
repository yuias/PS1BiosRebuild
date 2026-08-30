#!/usr/bin/env python3
"""Boot a built image in PCSX-Redux and check the POST trace.

The third verification gate, after src/link/bios.ld's assertions and
tools/checkimage.py. Those two read the image; this one runs it, which is the only
way to reach a `syscall`, an `rfe`, a hardware register or an interrupt.

What it checks is the sequence of writes to the boot-status register (BOOT-12), which
PCSX-Redux prints as `BIOS Trace1: 0xNN`. The image's own self-test
(docs/spec/18-boot-self-test.md) drives the interesting half.

The emulator is not a build dependency -- it is a separate download, see
docs/emulator-harness.md. Point at it with --emulator or $PCSX_REDUX.

Usage:
    tools/runimage.py build/bios.bin
    PCSX_REDUX=~/PCSX-Redux-HEAD-x86_64.AppImage tools/runimage.py build/bios.bin
"""

from __future__ import annotations

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

import makeiso

# docs/spec/01-boot-sequence.md BOOT-12, then docs/spec/18-boot-self-test.md SELF-1.
# Every step depends on the ones before it, so the last code reached names the first
# thing that broke -- which is why this is a sequence and not a set.
EXPECTED = [
    (0x01, "memory controller ready"),
    (0x02, "cache ready"),
    (0x03, "kernel relocated"),
    (0x04, "syscall vectors ready"),
    (0x05, "kernel entered"),
    (0x06, "exception vectors ready"),
    (0xE0, "self-test started"),
    (0xE1, "OpenTh allocated and CloseTh released a TCB"),
    (0xE2, "a syscall was dispatched and returned through rfe"),
    (0xE3, "an event descriptor was opened and armed"),
    (0xE4, "a root counter was configured and unmasked"),
    (0xE5, "a timer interrupt delivered its event and was acknowledged"),
    (0xE6, "the same tick also arrived through the default interrupt node"),
    (0xE7, "a device was added and removed, and its hooks ran"),
    (0xE8, "B0(54h) and B0(55h) answered through the syscall vector"),
    (0xE9, "the file and device tables are published in low memory"),
    (0xEA, "a file was opened, written and closed through a device"),
    (0xEB, "the boot's own console answers on stdin and stdout"),
    (0xEC, "putchar expanded a tab, sent CRLF and tracked its column"),
    (0xED, "printf formatted through the A0 vector"),
    # SIO-6c: the serial driver's own codes, reproduced from the reference. Two opens --
    # stdin then stdout -- each posting open, setBaud and ready. Unit 0's setBaud posts
    # 0x0A; on unit 1 it would post 0x0B twice, which is the reference's own collision.
    (0x0C, "the serial console's stdin open reached the device"),
    (0x0A, "and configured unit 0's baud rate"),
    (0x0B, "and finished the channel"),
    (0x0C, "the same three for stdout"),
    (0x0A, ""),
    (0x0B, ""),
    (0xEF, "the serial console installed and opened on both descriptors"),
    (0xF0, "a memory card answered a whole 140-step read on a CPU"),
    (0xF1, "open(\"bu00:\") read the card's directory and did not find the name"),
    (0xF2, "the CD-ROM answered an Init on a CPU -- the project's first real device"),
    (0xF3, "a file was opened and read off an ISO 9660 disc"),
    (0xF4, "exit closed everything and put the console back"),
    (0xF5, "the controller pad polled both ports from the frame interrupt"),
    (0xF6, "the GPU answered a reset, a status read, both syncs and both DMA transfers"),
    (0xF7, "the string, memory, conversion, heap, sort and random libraries ran on a CPU"),
    (0xF8, "the published aliases answer, and the RAM configuration block is written"),
    (0xF9, "self-test passed"),
    # The boot tail (docs/spec/46-boot-tail.md). Its codes are the reference's own.
    (0x07, "boot tail entered -- the shell waits here for a disc (SHELL-1)"),
    (0x08, "the shell found one and returned"),
    (0x09, "reading the disc's configuration"),
    # tools/makeiso.py's acceptance program: SYSTEM.CNF was parsed, the kernel tables
    # rebuilt from it, PSX.EXE loaded off the disc, and Exec reached its entry point.
    (0xAA, "the boot file is running -- the image boots software"),
]

# Codes that mean the run failed in a way worth naming rather than just diffing.
FATAL = {
    0xEE: "self-test failed -- see the code before it for the step",
    0xFE: "unhandled exception",
    0x0F: "a boot stage failed (TAIL-4) -- see the code before it for the stage",
}

TRACE = re.compile(r"BIOS Trace1: (0x[0-9a-fA-F]+)")


def findEmulator(explicit: str | None) -> str:
    for candidate in (explicit, os.environ.get("PCSX_REDUX")):
        if candidate:
            path = pathlib.Path(candidate).expanduser()
            if path.is_file():
                return str(path)
            sys.exit(f"runimage: {candidate} is not a file")
    for name in ("pcsx-redux", "PCSX-Redux-HEAD-x86_64.AppImage"):
        found = shutil.which(name)
        if found:
            return found
    sys.exit("runimage: no emulator found. Pass --emulator or set $PCSX_REDUX; "
             "docs/emulator-harness.md §2 has the download.")


# Codes after which nothing more will ever be posted, so the run can be stopped.
TERMINAL = {EXPECTED[-1][0]} | set(FATAL)


def run(emulator: str, image: pathlib.Path, timeout: int) -> tuple[list[int], str]:
    """Boot the image and collect its POST trace.

    Two things shape this. The image ends by spinning, deliberately, so the emulator
    never exits by itself and has to be stopped once there is nothing more to see. And
    its stdout is fully buffered when it is not a terminal -- a pipe stays empty for the
    entire run -- so `-logfile` is the only output that arrives while it is still going.
    Polling that file gives a fast pass and a bounded failure.
    """
    # -cli selects the text UI, so no GL context is created and no display is needed.
    # -interpreter traces more usefully than the recompiler when something faults.
    with tempfile.TemporaryDirectory() as scratch:
        log = pathlib.Path(scratch) / "pcsx-redux.log"
        # A scratch memory card, because the self-test really does write to one now:
        # DIR-9's directory load sends the header back to frame 0x3F, so a run pointed at
        # the user's own card would edit it. One per run also makes the card's state
        # reproducible, which is what step 15 depends on.
        # CDF-20a: a disc, for the same reason as the scratch card -- step 17 opens and
        # reads a file off one, and pointing the emulator at whatever happened to be
        # inserted would make the step's result the user's business rather than ours.
        # tools/makeiso.py builds it, so the layout is in the tree and not a blob.
        iso = pathlib.Path(scratch) / "selftest.iso"
        iso.write_bytes(makeiso.build())
        argv = [emulator, "-cli", "-logfile", str(log), "-interpreter",
                "-memcard1", str(pathlib.Path(scratch) / "card1.mcd"),
                "-iso", str(iso),
                "-bios", str(image.resolve()), "-run"]
        proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL,
                                stderr=subprocess.STDOUT)
        deadline = time.monotonic() + timeout
        text = ""
        codes: list[int] = []
        try:
            while True:
                if log.exists():
                    text = log.read_text(errors="replace")
                    codes = [int(m, 16) for m in TRACE.findall(text)]
                    if codes and codes[-1] in TERMINAL:
                        break
                if proc.poll() is not None:
                    text += "\n[runimage: the emulator exited on its own]"
                    break
                if time.monotonic() > deadline:
                    text += f"\n[runimage: no terminal POST code within {timeout}s]"
                    break
                time.sleep(0.1)
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()

    return codes, text


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", type=pathlib.Path)
    parser.add_argument("--emulator", help="path to PCSX-Redux")
    parser.add_argument("--timeout", type=int, default=60,
                        help="seconds to wait for a terminal POST code (default 60)")
    args = parser.parse_args()

    if not args.image.is_file():
        sys.exit(f"runimage: {args.image} does not exist")

    codes, output = run(findEmulator(args.emulator), args.image, args.timeout)

    if not codes:
        print("runimage: the image posted nothing at all", file=sys.stderr)
        print(output.strip()[-2000:], file=sys.stderr)
        return 1

    for code, meaning in FATAL.items():
        if code in codes:
            reached = codes[:codes.index(code)]
            print(f"runimage: posted {code:#04x} -- {meaning}", file=sys.stderr)
            print(f"  reached: {', '.join(f'{c:#04x}' for c in reached)}",
                  file=sys.stderr)
            return 1

    if codes != [code for code, _ in EXPECTED]:
        print("runimage: the POST trace is not the expected sequence", file=sys.stderr)
        print(f"  expected: {', '.join(f'{c:#04x}' for c, _ in EXPECTED)}",
              file=sys.stderr)
        print(f"  got:      {', '.join(f'{c:#04x}' for c in codes)}", file=sys.stderr)
        last = next((m for c, m in EXPECTED if c == codes[-1]), "unknown")
        print(f"  got as far as {codes[-1]:#04x} ({last})", file=sys.stderr)
        return 1

    for code, meaning in EXPECTED:
        print(f"  {code:#04x}  {meaning}")
    print("runimage: the image boots and its self-test passes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
