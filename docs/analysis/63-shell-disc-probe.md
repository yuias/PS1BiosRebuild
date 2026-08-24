# The Shell's Disc Probe, Measured

Every other document in this directory reads the reference out of a disassembly.
This one cannot: the subject is the 416 KiB program at ROM `0xBFC18000` that
[`61`](61-boot-tail.md) §4 found the boot copying to `0x80030000` and calling,
and [`docs/clean-room-policy.md`](../clean-room-policy.md) rule 3 forbids
reproducing it.

So it is measured instead, from outside — what the reference asks the drive and
what it does with the answers. Black-box observation of an interface is not
reproduction of a program, and the facts it establishes are the only ones this
project needs: the shell's **contract with the boot**, not its contents.

## 1. Why this had to be established at all

The boot this project ships hangs on a machine with an empty drive. Sixty
emulated seconds into a no-disc boot, the pc alternates between `waitForDrive`
and `psxRomCdFsTestEvent` and never leaves.

That is not a defect in either place. `waitForDrive`
(`src/boot/cdrom_fs.cpp:151`) is **unbounded on purpose**, reproducing the
reference, and it returns on the driver's done or error event and on nothing
else. The reference is safe with an unbounded wait there because of the
*sequence*: POST 7, shell, POST 8, `CdInit` (`61` §3). Its `CdInit` — and the
whole file system under it — only ever runs once the shell has established that
a disc is present.

Take the shell out and keep the sequence, which is what
[`docs/spec/46-boot-tail.md`](../spec/46-boot-tail.md) TAIL-2 did, and the
unbounded wait is entered with nothing that can ever end it.

So the question this document answers is: **what does the shell do while it
waits, and what makes it stop?**

## 2. The instrument

PS1e (a separate project) emulates the drive with mechanical timing and logs
every command byte the machine writes. It also runs headless in lockstep — the
machine advances only when told to — which makes each observation repeatable.

```sh
cd <ps1e>/target/release
RUST_LOG=psx_core::cdrom=debug WSLENV=RUST_LOG \
    ./ps1e.exe --headless --control-port 9002 --bios <reference image> > cdlog 2>&1 &
./psxctl.exe run 900          # 15 emulated seconds, no disc in the drive
grep -o "cmd 0x[0-9a-f]*" cdlog
```

`WSLENV` is load-bearing under WSL: the emulator is a Windows binary reached
through interop, and only variables named there cross into it.

## 3. With no disc, the shell polls — and the pattern is exact

The command trace over fifteen emulated seconds, with the drive empty and the
lid shut:

```
0x0a                    Init, once
0x01  0x1a  0x01        Getstat, GetID, Getstat
0x01  0x1a  0x01
0x01  0x1a  0x01
...
```

Eleven `Getstat` and six `GetID` in the sample, in that repeating cycle, for as
long as the machine is left running. Nothing else is issued. The display is up
at 640x480 throughout and the pc stays in RAM at the shell's own code.

Three facts, and this document claims exactly these three:

- **The shell arms the drive itself.** The `Init` at the head of the trace is
  the shell's, not the tail's — it precedes POST 8 by fifteen seconds of
  polling.
- **`GetID` is the disc-presence test.** It is the only command in the loop that
  can distinguish an empty drive from a full one; `Getstat` reports the lid and
  the motor and says nothing about a platter.
- **The loop has no bound.** Fifteen seconds, and the sample was cut off by the
  observer, not by the shell.

### 3a. `GetID` is unreachable from inside the reference image, and now we know why

[`docs/spec/38-cdrom-commands.md`](../spec/38-cdrom-commands.md) CDC-15 records
that eighteen token values — `GetID`'s `0x1A` among them — have complete handler
arms in the reference's driver that **nothing in the 512 KB reaches**, and
implements them anyway on the argument that the token word and the destination
pointers are RAM at fixed addresses, so a caller outside the image is what they
are for.

The trace names that caller. The shell is the software CDC-15 was reasoning
about, and `GetID`'s arms exist because the shell — a program outside the
kernel's own call graph — is the thing that issues the command.

This is `DEV-2a`'s lesson in a new place: "nothing reaches it" was a claim about
the code that had been read. The reader that makes the arm live was sitting in
ROM the whole time, unread by policy.

## 4. What the insertion does

From the same idle loop, opening the lid and closing it on a disc:

```sh
./psxctl.exe disc open
./psxctl.exe run 120
./psxctl.exe disc close <cue>
./psxctl.exe run 900
```

The trace across the transition:

```
0x01 0x01 0x01 ... 0x01        lid open: Getstat only, GetID stops
0x01  0x1a                     lid shut: Getstat, then GetID answers
0x02 0x15 0x0e 0x06 0x09       Setloc, SeekL, Setmode, ReadN, Pause
0x02 0x15 0x0e 0x06 0x09
0x1a
0x0a                           Init -- the tail's, after the shell returned
0x02 0x15 0x0e 0x06 0x09       the file system, reading SYSTEM.CNF
```

- **While the lid is open the shell drops `GetID` and polls `Getstat` alone**,
  which is what a drive with an open lid can answer.
- **A successful `GetID` ends the wait.** What follows immediately is disc
  reading, with no further polling.
- **The tail's `Init` appears after the shell's reads, not before them.** So the
  drive is initialised **twice** on a boot that waits — once by the shell at the
  head of the trace, once by the tail after the shell returns — and the reference
  is content with that.

The last point is the one that matters for the reimplementation: a second `Init`
after the shell is the reference's own behaviour, so keeping the tail's
`CdInit` untouched is faithful, not a compromise.

## 5. What this does not establish

- **What the shell displays, and what its menu does.** Not read, not measured,
  and not wanted: the memory card manager and the CD player are the shell's own
  features, not a contract with the boot.
- **How the shell decides between "boot this disc" and "stay in the menu".** The
  trace shows it reading the disc immediately after `GetID` answers, but whether
  a menu selection can suppress that is outside what a command trace can say.
- **Why `Getstat` is issued twice per cycle.** Both come back with the same
  status byte in this configuration. The doubling is certain; a reason for it is
  not established.
- **What the shell's `Init` leaves different from the tail's.** Both are the same
  command byte; whether the shell also configures a mode is not visible in a
  trace of command bytes alone.
- **Anything about hardware.** Every observation here is of one emulator. It
  agrees with the sequence `61` §3 read out of the ROM, which is corroboration
  and not proof.

## 6. The empty drive answers nothing, and that is the emulator's edge

One measurement belongs here because it shaped the requirement and will confuse
the next reader otherwise. With the lid **closed** and no disc, PS1e's `SeekL`
succeeds and its `ReadN` starts a read that falls off the end of a zero-sector
disc, logs `read past end of disc`, and **pushes no interrupt at all**.

So the hang described in §1 is our unbounded wait meeting an emulator that never
answers. On hardware the drive would fail the command rather than succeed it,
and the wait would end in an error event.

**The requirement does not depend on which of the two it is.** The reference
never reads an empty drive, because the shell holds the boot until a disc is
there, and reproducing that ordering fixes the hang under either behaviour. The
emulator's edge is written up separately as a change request to that project.
