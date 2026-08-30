# Specification: The Boot Self-Test

Unlike every other document here this one is not derived from an analysis: the reference
ROMs have nothing like it. It specifies a diagnostic of our own, so it states intent and
constraints rather than reproducing behaviour.

Its purpose is to close the gap `docs/project-state.md` §4 names. The boot path now runs
in an emulator (`docs/emulator-harness.md`), but that only proves initialisation. Threads,
the syscall round trip, interrupts and event delivery are still verified by host tests
alone, and the host tests cannot see a `syscall`, an `rfe`, a hardware register or an
interrupt.

## SELF-1: What it proves, in order

Each step depends on every step before it, so the last progress code reached identifies
the first thing that broke.

| Step | Proves | POST |
| --- | --- | --- |
| — | the self-test was reached at all | `0xE0` |
| 1 | `OpenTh` allocates and `CloseTh` releases — `THR-6`'s `0x1000` free value is right | `0xE1` |
| 2 | a `syscall` is taken, dispatched, and returns through `rfe` — `SYSC-5`, `EXC-8` | `0xE2` |
| 3 | an event descriptor can be opened and armed | `0xE3` |
| 4 | a root counter can be configured and unmasked — `RCNT-4`, `RCNT-6` | `0xE4` |
| 5 | a timer interrupt fires, is claimed, delivers its event and is acknowledged | `0xE5` |
| 6 | the same tick also arrived through the default interrupt node — `DEFI-9` | `0xE6` |
| 7 | a device was added and removed, and both hooks ran — `DEV-4`, `DEV-7` | `0xE7` |
| 8 | `B0(54h)` and `B0(55h)` answered through the syscall vector — `FD-1`, `FD-8` | `0xE8` |
| 9 | the file and device tables are published in low memory — `FD-2b`, `DEV-2a` | `0xE9` |
| 10 | a file was opened, written and closed through a device — `FILE-5`, `FILE-8`, `FILE-13` | `0xEA` |
| 11 | the boot's own console answers on `stdin` and `stdout` — `CON-5`, `CON-2a` | `0xEB` |
| 12 | `putchar` expanded a tab, sent CRLF and tracked its column — `CHR-3` | `0xEC` |
| 13 | `printf` formatted through the A0 vector — `PRN-6a`, `PRN-6b`, `PRN-2a` | `0xED` |
| 14 | the serial console installed and opened both descriptors — `SIO-5`, `SIO-12` | `0xEF` |
| 15 | a card request was scheduled, started and timed out — `PROTO-11` | `0xF0` |
| — | everything above passed | `0xF1` |
| — | a step failed | `0xEE` |

Step 14 also emits the driver's own codes, three per `open` (`SIO-6c`): `0x0C`, `0x0A`,
`0x0B` for `stdin` and again for `stdout`. They are the reference's numbers, not this
project's, and `runimage.py` expects them in place.

Step 6 is a test rather than a wait: the delivery already happened, on the same tick, and
it fails only if the default node was not consulted (a timer node claimed the exception
first, `DEFI-7a`) or reported the wrong class.

Step 7 covers the two halves of `DEV-7` that `tests/` substitutes: reaching `flushCache`
through the A0 vector, where a wrong vector number faults rather than failing, and calling
a descriptor's hook from a bare address.

Step 8 is not about the file table's logic, which is portable and host-tested (`FD-9`).
It is about the two slots answering **through the vector**: the dispatcher finding them,
the calling convention holding, and the return value surviving the round trip. It is the
first step to call a B-function the way software does rather than by name, and the
pattern generalises — the state document's standing suggestion to exercise the untested
A-functions from here is the same idea.

`checkimage` pins both slots, so a mis-wire is caught earlier and this step is not the
only thing standing between them and a wrong table entry. What it adds is that the
function on the other side actually runs and returns.

Step 9 is the **only** layer that can check what it checks. `checkimage` can see the
stores in the image but not their effect, and `tests/` cannot make a store to an absolute
address at all. It compares both halves of both pairs, because the two ways to get a
publication wrong are to omit the base and to give the size in entries rather than bytes
— and `EVT-2` is already on record as the trap for the second. Publishing an entry count
was tried: `checkimage` and every host test still pass, and only this step fails.

Step 10 is the first time a dispatch out of a caller-supplied struct has ever executed.
`tests/` records those calls rather than making them (`FILE-13`), so every cast in
`src/kernel/file_shim.cpp` was unexercised until this step. Its device is a block device
on the buffered path, which is the arithmetic-heavy combination: `FILE-8b`'s division and
the position advance both run, and each entry point records what it was handed so a
dispatch to the wrong offset fails rather than merely being unnoticed.

Step 11 is the only step that uses the console the *boot* installed rather than a device
it invented. It also re-runs `C0(12h)` twice, which is what makes `CON-6a`'s clear
observable: without it the second run's `stdin` and `stdout` take fresh slots and the
numbering drifts. `CON-7a` is why steps 8 and 10 had to move off descriptors `0` and `1`
when this landed -- descriptor `0` is `stdin` now, and clearing its flags would have
closed the console.

Step 12 checks the column rather than the output, because on the target the bytes go into
the dummy console and vanish (`CON-2b`). The column is the group's only state and it
survives, so a tab that stops at the wrong multiple, a newline that fails to reset, or a
`putc` that wrongly went through `putchar` all show up in it. Turning `CHR-3a`'s do-while
into a while was tried: the host test and this step both fail, which is the intended
overlap rather than redundancy — one sees the bytes, the other sees them on a CPU.

Step 13 is the first time this project has **called** an A-function. Everything in
`src/boot` had only ever been reachable through the A0 table, and `printf` is
ROM-resident while the self-test is kernel code, so it goes through the vector
(`SELF-8`). It checks `printf`'s return value and the column, since the output itself
goes into the dummy console and vanishes.

Step 14 is the first device driver to run on a CPU. It stops short of a `write` on
purpose: `SIO-13a` records why — the emulator maps the DUART's window as memory, so the
status register reads back the clock select and every poll takes the overrun path. What
it does check is that `A0(98h)` was reached through the vector, that the descriptor
installed is the serial one and not `CON-2`'s, that `isatty` now answers yes, and that
the open bit on `stdout` came from the device (`SIO-5b`) rather than from `psxOpen`.

Step 15 drives a real memory card. Starting the driver starts the port (`CARD-7d`) and
arms its VBLANK node; the next frame schedules the queued request, and from there the card
answers every step's byte with an interrupt of its own. The first read stops at step 3 with
the "new card" bit, which `PROTO-6` says is a report and not a failure; `psxNewCard`
acknowledges it and the same read then runs all 140 steps to the checksum.

So what this proves is the entire transport on a CPU against a part nothing of ours
supplies: the queue, the scheduler, both chain nodes, one protocol step per interrupt, the
payload, `PROTO-3a`'s checksum and `XFER-4`'s report. It replaces what the step used to
prove, which was that the watchdog ended the wait -- `DIR-14`, and the reason it timed out
was `CARD-7d`.

It does not assert what came back, only that the transfer completed: the card's contents
are the emulator's, not ours. Observed, for the record, is `4D 43` in the first two bytes,
which is a formatted card's `"MC"`.

**It has to stop the timer first, and that is `SELF-6` being load-bearing.** Step 4 leaves
timer 0 running with a target of `0x100`, so an interrupt is pending almost all the time.
A `syscall` taken in that state is preempted before it executes, and `IRQ-6b`'s timer
handler resumes the thread without advancing `EPC` past it — so the `syscall` runs again,
is preempted again, and never completes. `StartCard`'s critical section is the first
`syscall` after step 2, which is why fourteen steps went by without noticing.

Step 16 is the first step that drives a device the emulator really has, with nothing of
ours standing in for the part (`CDC-17`). `A0(A2h)` puts the CD's two nodes on chain `0`
and `A0(95h)` runs the whole init; the drive answers, `CDI-4`'s verifier reads its flag
register, and `CDC-11b`'s `0xCCC` arm writes the completion state.

**It does not check `A0(95h)`'s return value, and that is `CDC-4c`.** The init's poll is
30000 iterations and the drive's `INT2` for an `Init` arrives roughly 240000 iterations of
a four-instruction loop later, so `A0(95h)` answers `0` on a drive that then completes
perfectly well. What the step waits for instead is the first `A0(7Ch)` the driver accepts,
which is the first moment the token is idle again — a published slot rather than a reader
of our own. A second accepted `A0(7Ch)` proves `INT3` stored the status byte.

Step 20 is the GPU's, and the only step that does not live with the others: see
`SELF-10`. What it covers is `docs/spec/42-gpu.md`'s `GPU-10`.

The pass code moved to `0xEF` when step 13 landed, to `0xF0` for step 14, to `0xF1` for
step 15 and to `0xF3` for step 16: the step block has to skip `0xEE`, which is the failure
code, and `SELF-1` requires the two never to be confusable.

Step 5 is the one that matters most: it is the only thing that exercises the exception
entry, the chain walk, a verifier, `DeliverEvent` and `I_STAT = ~bit` together, and none
of those is reachable from `tests/`.

`0xEE` is distinct from `0xFE` (`BOOT-12`'s unhandled exception) so a self-test failure is
never confused with a fault, and from `0xFF` (the deliberate halt) so a pass is never
confused with a hang.

## SELF-2: Interrupts are enabled the way the platform does it

Step 2 is not only a check. `ExitCriticalSection` (`syscall` 2) sets `IEp | Im[2]` in the
**saved** `Status` and returns through `ReturnFromException`, whose `rfe` pops `IEp` into
`IEc` (`SYSC-6`). That is what turns interrupts on for step 5.

Writing `Status` directly instead would work and would prove nothing. Going through the
syscall is the point: it is the same path a game uses.

The ordering is safe because `C0(00h)` masks all four sources and never re-enables them
(`IRQ-4`), so nothing can fire between step 2 and step 4.

## SELF-3: The timer configuration

`SetRCnt(0, 0x100, 0x1001)`, then `ResetRCnt(0)`, then `StartRCnt(0)`.

`mode = 0x1001` maps to counter mode word `0x58` by `RCNT-4a`: `0x0010` is clear so the
base stays `0x48`, `0x0001` is set so `0x100` is not added, and `0x1000` adds `0x010`.
A target of `0x100` fires quickly at any plausible clock.

## SELF-4: The delivery is polled with a bound, not waited on

Step 5 spins on `TestEvent` for a bounded number of iterations and fails if the count runs
out.

**`WaitEvent` is deliberately not used here**, even though it is the natural expression of
this. It has no bounded form (`WAIT-4`), so a regression anywhere upstream of the delivery
would hang the gate instead of failing it, and a gate that hangs reports nothing. The
bound turns the same regression into `0xEE` plus a POST trace that says exactly how far it
got.

`WAIT-3a` already covers the part of `WaitEvent` that cannot be host-tested.

## SELF-5: Excluded from a release build

The self-test compiles only when `PSX_SELF_TEST` is defined. The CMake option of the same
name defaults to **ON**, because there is no release path yet and a diagnostic that only
runs when someone remembers to ask for it decays.

Configure with `-DPSX_SELF_TEST=OFF` to build the image without it. Nothing else changes:
no ABI-visible address moves, and `checkimage.py` passes either way.

## SELF-6: It runs last, and it does not return

The self-test is the final thing `kernelInit` does before its deliberate halt, so a
failure cannot affect anything that came before it, and the kernel's own initialisation
order is unchanged.

It leaves the timer running and interrupts enabled. Nothing follows it, so that costs
nothing today; if a boot path is ever added after it, it must stop the timer first.

## SELF-7: A B-function is called the way software calls it

Step 8 puts the function number in `$t1` and jumps to `0x000000B0`, rather than calling
`psxGetError` by name. Calling by name would link straight to the function and prove
nothing about the table or the dispatcher.

`$t0` and `$t1` are the dispatcher's scratch (`SYS-4`), so they are the only registers
that carry meaning going in; everything else caller-saved is clobbered, because the
dispatched function is free to use it.

## SELF-8: An A-function is called the way software calls it

Step 13 puts `0x3F` in `$t1` and jumps to `0x000000A0`, the mirror of `SELF-7`'s B0 call.
It carries one vararg, which is all step 13 needs; more would need a second helper,
because the vector call lays the arguments out itself.


## SELF-9: The A-function library, through the A0 vector

Step 21 calls twenty-one A0 slots across the six library groups — memory, string, conversion,
heap, sorting and random — and checks each answer.

**It is not about the logic.** Every one of them is host-tested already. It is about the
three things `tests/` cannot see:

- the slot holds the function the table says it does,
- the function is ROM-resident and reachable through the vector at all, and
- the calling convention survives the round trip.

`SELF-8` proved that shape for one A-function; this widens it to the library. Two of the
calls carry more than that: `InitHeap` gives the heap a region nothing else in the image
ever gives it, and `qsort` then allocates its scratch from that heap and calls back into
**kernel-resident** code through a register — which is `SYS-11`'s crossing in the direction
a `jal` could not take.

`setjmp`/`longjmp` are **not** here and cannot be. They save and restore the *caller's*
frame, so reaching them through a helper would save the helper's frame and restore a dead
one. Proving them needs an assembly shim of its own, and `JMP-6` covers their layout out of
the built image instead.

### SELF-9a: The vector helpers' argument registers are read-write

Every inline-assembly call through a vector declares the registers the dispatcher and the
callee destroy — `$t0`, `$t1` and `$a0`-`$a3` — as **`"+r"`**, not `"r"`.

Declaring them read-only tells the compiler a value it put in `$a0` for one call is still
there afterwards, so it may skip reloading it for the next. That is a wrong-argument bug,
and it only appears when the register allocator happens to reuse one.

**It appeared here.** Step 21's `memchr` was handed a stale `$a0` after `bzero` had
clobbered it, and answered about the wrong buffer; adding an unrelated statement between
the two calls made it go away, which is the signature of the fault rather than a fix for
it. Every vector call in `src/` had the same shape and all of them were corrected —
`docs/analysis` records no case where it went wrong in shipped behaviour, but nothing had
been looking.

## SELF-10: The GPU step is ROM-resident

Step 20 is not in `src/kernel/self_test.cpp` with the rest. It is
`src/boot/gpu_self_test.cpp`, a ROM-resident translation unit (`SYS-11a`) compiled under
the same `PSX_SELF_TEST` guard as everything else here.

**The reason is room.** `TAIL-9` puts the kernel heap at `0xE000` and `src/link/bios.ld`
refuses to grow past it; before the step moved, the gated build ended four bytes short of
that limit, and what fills the space is the self-test. ROM has hundreds of kilobytes free.

It belongs there on its own merits too: the nine A-functions the step drives are
ROM-resident already, so the step and its subject now share a region — and the step still
reaches them the way software does, through the `A0` vector, because that is the crossing
`SELF-8` is about and not this one.

**The step needs a RAM buffer and has none.** A DMA source is addressed by `MADR`, which
reaches main memory and not ROM, and a ROM unit has no `.bss` to offer. So the kernel
passes one in — step 17's sector buffer, finished with by then — which is also why the
move costs no RAM at all.

### SELF-10a: The crossing is a register call

`SYS-11b` gives the kernel two ways into ROM: a syscall vector, or its own copy. This step
has neither. A diagnostic does not belong in a table software reads, and a copy is exactly
the room there is none of.

So the kernel holds the step's address in a `volatile` function pointer and calls through
it. `jalr` is the instruction the vectors' own trampolines use (`SYS-9`) and the one
`SYS-11` does not forbid — only `j` and `jal` take their high bits from the PC, and only
those are what `SYS-11c` decodes. The `volatile` is load-bearing: without it the compiler
folds the call back into a `jal` and `checkimage.py` rejects the image, which is the gate
doing its job rather than a problem to work around.

**This route is the diagnostic's alone.** `-DPSX_SELF_TEST=OFF` compiles the file away, so
no shipping build contains the crossing.

## Requirements summary

| ID | Requirement |
| --- | --- |
| SELF-1 | Twenty-two ordered steps, one POST code each, `0xF9` pass and `0xEE` fail. |
| SELF-2 | Interrupts are enabled via `ExitCriticalSection`, not by writing `Status`. |
| SELF-3 | Timer 0, target `0x100`, mode `0x1001`; set, reset, then start. |
| SELF-4 | The delivery is polled with a bound; `WaitEvent` is deliberately not used. |
| SELF-5 | Compiled only under `PSX_SELF_TEST`; the CMake option defaults to ON. |
| SELF-6 | Runs last, immediately before the halt. |
| SELF-7 | Step 8 calls through the B0 vector with `$t1`, not by name. |
| SELF-8 | Step 13 does the same through the A0 vector. |
| SELF-9 | Step 21 reaches twenty-one A0 slots across the six library groups. |
| SELF-9a | Every vector helper's argument registers are `"+r"`. A stale `$a0` is what found it. |
| SELF-10 | Step 20 is a ROM-resident translation unit, because the relocated kernel has no room. |
| SELF-10a | The kernel reaches it by `jalr` through a `volatile` pointer, and only in a gated build. |
