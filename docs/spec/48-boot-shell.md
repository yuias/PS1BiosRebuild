# Specification: The Boot Shell Slot

Derived from [`docs/analysis/63-shell-disc-probe.md`](../analysis/63-shell-disc-probe.md),
with [`61`](../analysis/61-boot-tail.md) §3-§4 for the sequence it sits in and
[`46`](46-boot-tail.md) for the group it amends.

This group fills the slot [`46`](46-boot-tail.md) TAIL-2 left empty. The reference puts a
416 KiB program there; this project may not reproduce it, but the **contract** that program
has with the boot is not the program, and it is load-bearing: without it the boot cannot
survive an empty drive.

**Scope.** This specification covers the slot and the wait for a disc. What is *displayed*
while waiting — a version banner, a build identifier, anything drawn at all — is a separate
group with separate verification, because it needs the GPU, the font and a build-time
input, and none of that is required to make the boot correct. The wait comes first for a
practical reason as well as a logical one: until it exists, nothing drawn in this slot can
be looked at for longer than it takes the next call to hang.

## SHELL-1: Placement and flow

`psxBootShell()` is **ROM-resident** (`src/boot/boot_shell.cpp`), called by `psxBootTail`
between POST 7 and POST 8, and it returns.

```
psxBootTail(warm):
    arm -> stop
    post(7)
    psxBootShell()                     # SHELL-1 -- was TAIL-2's empty slot
    post(8)
    cdInit()                           # TAIL-5, amended by SHELL-3
    ...
```

```
psxBootShell():
    armDrive()                         # SHELL-3
    loop:
        if discPresent():              # SHELL-4
            return
```

It is called on **every** boot, warm or cold: the reference's call site is unconditional
(`61` §3), and a warm boot that skipped the check would be the one path that could still
enter the file system against an empty drive.

## SHELL-2: What this deviates from, and what it does not

The reference's shell is a program **and** artwork: a menu, a memory card manager and a CD
player, in a blob `docs/clean-room-policy.md` rule 3 forbids reproducing. **None of that is
implemented, and none of it ever will be.**

What is reproduced is the one behaviour the rest of the boot depends on, established by
measurement rather than by disassembly (`63` §3): **the boot does not proceed until the
drive reports a disc.**

Stated as a deviation rather than left implicit, because a reader comparing traces will see
our slot answer in milliseconds where the reference's spends as long as a person takes to
choose something. The difference is the menu, and the menu is deliberate.

## SHELL-3: The arming moves out of the tail

`63` §4 measured the reference initialising the drive **twice** on a boot that waits — once
by the shell before it polls, once by the tail after the shell returns. Ours does the same,
with one difference forced by our own code.

- **The shell arms the drive**: `psxCdFsOpenEvents`, then `psxCdInitDriver` polled to
  success, which is TAIL-5's assembled shape minus the parts that need a disc.
- **`cdInit()` in the tail drops its `psxCdFsOpenEvents` call** and keeps the rest.

The reason for the second half is not faithfulness, it is CDF-18c: `psxCdFsOpenEvents`
opens five event descriptors and holds no record that it has run, so calling it twice
**leaks five descriptors**. The reference's boot does exactly that and CDF-18c reproduces
the leak's cause while declining the leak; a boot that opened them in both the shell and
the tail would leak five out of the sixteen a default `SYSTEM.CNF` configures, which is a
quarter of the table for nothing.

TAIL-5's other three properties are unchanged and still belong to the tail:
`psxCdInitDriver`, CDC-4c's completion rule and `psxCdLoadVolume`. The unpaired
`ExitCriticalSection` inside `psxCdFsOpenEvents` — the accident that guarantees interrupts
are on before the first CD transfer (TAIL-5, `docs/project-state.md` §3) — now happens in
the shell instead of the tail. **It still happens before anything needs it**, and this
requirement exists partly to say so: moving that call moves the boot's interrupt enable,
and the next reader must not have to discover that from a trace.

## SHELL-4: The probe

```
discPresent():
    issue GetID
    wait, bounded (SHELL-6), for the driver's done or error event
    return true iff the done event arrived
```

`GetID` is the reference's own disc-presence test (`63` §3), and it is the only command in
its idle loop that can tell an empty drive from a full one. Our driver already routes both
of its outcomes: token `0x1A` on INT2 stores four bytes and delivers `kPsxCdSpecDone`, on
INT5 it stores the error bytes and delivers `kPsxCdSpecError` (CDC-11, CDC-15). Those are
the same two events `waitForDrive` tests, so the probe needs no new event surface.

**The error bytes are not examined.** An empty drive, an open lid and an unreadable disc all
answer INT5, all mean "not yet", and the loop's response to each is the same. The reference
distinguishes the open lid to the extent of polling `Getstat` alone while it lasts (`63`
§4); ours does not, and issues `GetID` unconditionally. Recorded as a simplification: the
answer that matters is a one-bit one, and the emulator's lid gate answers INT5 for `GetID`
just as the empty drive does.

`Getstat`, which the reference issues twice per cycle, is **not issued at all**. `63` §5
records that no reason for the doubling was established; a poll whose result nothing reads
would be reproduced ceremony, not behaviour.

## SHELL-5: The `GetID` issuer is ours, and it is an addition

CDC-15 implemented `GetID`'s **receive** arms and recorded that nothing in the reference
image issues the command; `63` §3a names the issuer as the shell. So filling the shell slot
means writing an issuer, and there is no reference function to derive it from.

`psxCdAsyncGetId(uint8_t* dest, uint8_t* errDest)` lives beside the five published
asynchronous commands in `src/boot/cdrom_cmd.cpp` and is an exact analogue of
`psxCdAsyncGetStatus` (CDC-5's shape):

- refuse with `0` unless the token is idle;
- `undeliverAll()`;
- record both destinations;
- index `0`, then **destinations, then token, then command** — CDC-2b's order;
- no parameter-FIFO check: `GetID` writes no parameters, exactly as `GetStat` does not.

**It is not a published slot** and must not be pinned as one: the reference has no A0 number
for it, and inventing one would put a function at an address that shipped software may
have its own plans for. It is ours, it is internal, and `checkimage` checks only that it
is ROM-resident.

## SHELL-6: Bounds — and why they are asymmetric

**Each attempt is bounded. The loop is not.**

- The wait for one `GetID` to answer uses the same limit as the self-test's step 17 and the
  tail's own waits (`kPsxCdInitPollLimit`'s shape). An attempt that expires is not an
  error: it counts as "no disc" and the loop tries again.
- The loop itself has no limit, because the thing it waits for is a person putting a disc
  in. `63` §3 measured the reference doing the same.

This is the one place where the reimplementation is *safer* than the reference-shaped code
around it: `waitForDrive` is unbounded per attempt (`src/boot/cdrom_fs.cpp:151`, reproduced
deliberately) and is what hangs the boot when the drive answers nothing at all (`63` §6).
The shell's wait must not inherit that, because the shell is precisely the code that runs
when there may be no answer coming.

**A disc that is already in the drive must be found on the first attempt.** This is not an
optimisation, it is a regression constraint: `tools/runimage.py` mounts a disc on every run
(`docs/emulator-harness.md` §5a-i), so both existing gates — the `PSX_SELF_TEST=ON` build's
twenty-one steps and boot to POST `0xAA`, and the `OFF` build against the harness ISO — must
pass with no added latency and no changed trace.

## SHELL-7: The POST ladder is unchanged

POST 7 and POST 8 keep their positions and their meanings; the shell runs between them, as
the reference's does. No new POST code is introduced. A boot that waits therefore sits at
POST 7 for as long as the drive is empty, which is a **new** observable state for this
image — previously POST 7 was never visible for more than a few instructions — and
`tools/runimage.py`'s trace reader must not read a long POST 7 as a failure.

## SHELL-8: What verifies it

- **`tests/`** covers the loop's decision logic against a fake driver: the first-attempt
  exit when the probe answers "present", the retry when it answers "absent", the retry when
  the attempt expires, and that an expired attempt is not reported as an error.
  `psxCdAsyncGetId`'s refusal on a non-idle token and its write order are the same shape as
  `psxCdAsyncGetStatus`'s existing tests.
- **`checkimage.py`** requires `psxBootShell` and `psxCdAsyncGetId` to be ROM-resident, and
  requires that no A0/B0/C0 slot points at either — SHELL-5's "not published" is a property
  of the built image, not a convention.
- **`tools/runimage.py`** gates the unchanged path: a disc is mounted on every run, so both
  builds must reach what they reached before, on the same trace.
- **PS1e** gates the new path, and only PS1e can: an empty drive is unreachable under
  Redux. The sequence is `63` §2's — boot with no disc, confirm the machine is alive and
  polling rather than hung, `disc close <cue>`, and require the boot to carry on to the
  disc's own program. This is the second gate `docs/project-state.md` §4 has wanted since
  the `PSX_SELF_TEST=OFF` build stopped being covered.

## Requirements summary

| ID | Requirement |
| --- | --- |
| `SHELL-1` | `psxBootShell()`, ROM-resident, called between POST 7 and POST 8 on every boot, returns when a disc is present |
| `SHELL-2` | No menu, no artwork, no card manager, no CD player — only the wait |
| `SHELL-3` | The shell arms the drive; `cdInit()` drops its `psxCdFsOpenEvents` call so the five descriptors are opened once |
| `SHELL-4` | The probe is `GetID`; done means present, error means keep waiting, and the error bytes are not examined |
| `SHELL-5` | `psxCdAsyncGetId` is ours, shaped like `psxCdAsyncGetStatus`, and is not a published slot |
| `SHELL-6` | Each attempt bounded, the loop unbounded, and a disc already present found on the first attempt |
| `SHELL-7` | The POST ladder is unchanged; a long POST 7 is now a legitimate state |
| `SHELL-8` | Host tests for the decisions, `checkimage` for residency and non-publication, Redux for the unchanged path, PS1e for the new one |
