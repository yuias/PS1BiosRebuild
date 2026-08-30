#!/usr/bin/env python3
"""Boot a built image with an EMPTY drive, put a disc in, and require it to boot.

The fourth verification gate, and the only one that can reach docs/spec/48-boot-shell.md
at all: PCSX-Redux mounts a disc on every run (docs/emulator-harness.md §5a-i), so
tools/runimage.py cannot present an empty drive and never could.

PS1e can. It runs headless in lockstep -- the machine advances only when told to -- and
its control port opens and closes the drive lid on command, which is how the state this
gate is about gets created. See docs/analysis/63-shell-disc-probe.md §2.

What it checks, in two phases:

    1. With no disc, the image must still be executing, still inside the BIOS -- ROM or
       the kernel it relocated into RAM -- and must NOT have tried to load a program. This catches a boot that went on without a disc; it does
       NOT prove the machine is waiting rather than hung, because a hang in a polling
       loop is executing too.
    2. With a disc, the boot must carry on and load the disc's program. **This is the
       phase that discriminates**: an image without the shell passes phase 1 -- it is
       spinning in the file system's unbounded wait, which looks identical from outside
       -- and fails here, because nothing wakes it up. Verified against the commit
       before the shell landed.

The emulator is not a build dependency. Point at it with --emulator or $PS1E; the
control client `psxctl` is looked for beside it.

Usage:
    tools/runshell.py build-nost/bios.bin
    PS1E=~/PS1e/target/release/ps1e tools/runshell.py build-nost/bios.bin

The image should be a -DPSX_SELF_TEST=OFF build: the self-test's CD step asserts the
harness disc's SYSTEM.CNF byte for byte, and there is no disc for it here.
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

DEFAULT_PORT = 9002

# Long enough that a drive which is going to answer has, short enough to fail fast.
IDLE_FRAMES = 240
BOOT_FRAMES = 900


def findEmulator(explicit: str | None) -> pathlib.Path:
    if explicit:
        return pathlib.Path(explicit)
    env = os.environ.get("PS1E")
    if env:
        return pathlib.Path(env)
    found = shutil.which("ps1e") or shutil.which("ps1e.exe")
    if found:
        return pathlib.Path(found)
    sys.exit("runshell: no emulator. Pass --emulator, set $PS1E, or put ps1e on $PATH.")


def findClient(emulator: pathlib.Path) -> pathlib.Path:
    """psxctl ships beside ps1e; both are built by the same cargo invocation."""
    for name in ("psxctl", "psxctl.exe"):
        candidate = emulator.parent / name
        if candidate.exists():
            return candidate
    found = shutil.which("psxctl") or shutil.which("psxctl.exe")
    if found:
        return pathlib.Path(found)
    sys.exit(f"runshell: no psxctl beside {emulator}")


def hostPath(binary: pathlib.Path, path: pathlib.Path) -> str:
    """A Windows binary reached through WSL interop needs Windows paths."""
    if binary.suffix != ".exe" or not shutil.which("wslpath"):
        return str(path)
    return subprocess.run(["wslpath", "-w", str(path)],
                          capture_output=True, text=True, check=True).stdout.strip()


class Control:
    def __init__(self, client: pathlib.Path, port: int) -> None:
        self.client = client
        self.port = port

    def __call__(self, *args: str) -> str:
        result = subprocess.run([str(self.client), "--port", str(self.port), *args],
                                capture_output=True, text=True, timeout=600)
        if result.returncode != 0:
            sys.exit(f"runshell: psxctl {' '.join(args)} failed: {result.stderr.strip()}")
        return result.stdout

    def state(self) -> tuple[int, int]:
        """(pc, cycles). The cycle count only says the machine is executing."""
        text = self("state")
        pc = re.search(r"pc=(0x[0-9a-fA-F]+)", text)
        cycles = re.search(r"cycles=(\d+)", text)
        if not pc or not cycles:
            sys.exit(f"runshell: cannot read state from {text!r}")
        return int(pc.group(1), 16), int(cycles.group(1))


def waitForEmulator(client: pathlib.Path, port: int, deadline: float) -> None:
    """Poll with the client rather than a socket of our own.

    Under WSL the emulator is a Windows process and its 127.0.0.1 is not ours, so only
    another Windows process can reach it -- and psxctl is one.
    """
    while time.monotonic() < deadline:
        probe = subprocess.run([str(client), "--port", str(port), "state"],
                               capture_output=True, text=True, timeout=60)
        if probe.returncode == 0:
            return
        time.sleep(0.3)
    sys.exit("runshell: the emulator's control port never opened")


def inBios(pc: int) -> bool:
    """Is the pc still the BIOS's own -- ROM, or the kernel it relocated into RAM?

    Not ROM alone. The shell's wait calls TestEvent through the B0 vector on every
    iteration, so a sample legitimately lands in the relocated kernel at a low RAM
    address; which of the two it catches depends on nothing more than how the cycle count
    falls. Requiring ROM made this gate fail on a change that only moved ROM code by
    twenty bytes.

    What phase 1 is actually asking is whether a *program* is running, and a program runs
    from 0x80010000 up. Masking to the physical address covers kseg0, kseg1 and kuseg at
    once.
    """
    phys = pc & 0x1FFFFFFF
    return phys < 0x10000 or 0x1FC00000 <= phys < 0x1FC80000


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", type=pathlib.Path)
    parser.add_argument("--emulator")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--disc", type=pathlib.Path,
                        help="disc to insert; default is a generated harness disc")
    args = parser.parse_args()

    emulator = findEmulator(args.emulator)
    client = findClient(emulator)

    with tempfile.TemporaryDirectory() as tmp:
        disc = args.disc
        if disc is None:
            # 2352-byte sectors: PS1e models the drive's own sector, not the file
            # system's, so the 2048-byte image runimage.py uses will not mount.
            disc = pathlib.Path(tmp) / "harness.bin"
            disc.write_bytes(makeiso.raw(makeiso.build()))

        log = pathlib.Path(tmp) / "ps1e.log"
        with log.open("w") as sink:
            emu = subprocess.Popen(
                [str(emulator), "--headless", "--control-port", str(args.port),
                 "--bios", hostPath(emulator, args.image.resolve())],
                stdout=sink, stderr=subprocess.STDOUT)
            try:
                waitForEmulator(client, args.port, time.monotonic() + 60)
                control = Control(client, args.port)

                # -- Phase 1: an empty drive --------------------------------------
                control("run", str(IDLE_FRAMES))
                pc, cycles = control.state()
                control("run", str(IDLE_FRAMES))
                pc_again, cycles_again = control.state()
                tty = control("tty")

                if cycles_again <= cycles:
                    return fail("the machine is not running at all")
                if not (inBios(pc) and inBios(pc_again)):
                    return fail(f"with no disc the pc left the BIOS ({pc:#010x}, "
                                f"{pc_again:#010x}) -- the boot went on without one")
                if "boot file" in tty:
                    return fail("the boot tried to load a program from an empty drive")
                print(f"  no disc: waiting in the BIOS at {pc_again:#010x}, still running")

                # -- Phase 2: put one in ------------------------------------------
                control("disc", "close", hostPath(emulator, disc.resolve()))
                control("run", str(BOOT_FRAMES))
                pc, _ = control.state()
                tty = control("tty")

                if "boot file" not in tty:
                    return fail("the shell never noticed the disc\n"
                                f"  tty so far: {tty.strip()[-200:]!r}")
                if pc >= 0xBFC00000:
                    return fail(f"the boot file never took the CPU (pc {pc:#010x})")
                print(f"  disc in:  booted, and its program is running at {pc:#010x}")
            finally:
                subprocess.run([str(client), "--port", str(args.port), "quit"],
                               capture_output=True, timeout=60)
                try:
                    emu.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    emu.kill()

    print("runshell: the image waits for a disc and boots the one it is given")
    return 0


def fail(message: str) -> int:
    print(f"runshell: {message}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
