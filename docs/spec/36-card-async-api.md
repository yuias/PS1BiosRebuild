# Specification: The Asynchronous Card API

Derived from `docs/analysis/42-card-async-api.md`. The last group of the memory card: the
eight operation codes the five outcome slots dispatch on, the two `A0` entry points that
raise the ones `read` and `write` do not, and the pair of slots that load both channels.

It corrects two things earlier groups guessed: `FIO-7d`'s write completion (`AOP-4`) and
`DIR-4f`'s fifth-outcome spec (`AOP-3`).

## AOP-1: Eight codes, one dispatch

Only the Done slot dispatches. It reads the channel's operation code and:

| Code | Raised by | What its Done handler does |
| --- | --- | --- |
| `1` | `A0(ABh)` | finish with `0x0004` |
| `2` | `read` (`FIO-7`) | the next frame, or finish |
| `3` | `write` (`FIO-7`) | the next frame, or the closing handshake |
| `4` | `A0(ACh)` | the next step of an asynchronous directory load |
| `5` | the fifth outcome | write the broken-frame list back |
| `6` | code `5` | resume the write |
| `7` | code `3` | the write's closing handshake arrived |
| `8` | `A0(AFh)` | finish with `0x0004` |

Code `0` means nothing is running and the outcome is dropped. Anything outside `1`-`8`
takes the shared failure path (`AOP-1b`).

### AOP-1a: Finishing clears three words

```
finishOperation(chan, spec):
    operation[chan] = 0
    step[chan] = 0
    index[chan] = 0
    DeliverEvent(kPsxCardBuEventClass, spec)
```

`DIR-4e` cleared the first. The other two are `A0(ACh)`'s, and clearing them is what lets a
failed load be started again from the beginning.

### AOP-1b: The shared failure path

`flag[Done] = 0`, `flag[Failed] = 1`, `finishOperation(chan, 0x8000)`. `FIO-7b` named this
"the driver forging an outcome" for one case; it is the group's general failure exit and is
reached from every queue that a request refuses, from an unknown operation code, and from
an unknown `A0(ACh)` step.

## AOP-2: The other four slots do not dispatch

Failed, Timeout and New Card are one function each: take the channel, and if an operation
is running, finish it with `0x8000`, `0x0100` or `0x2000`. The operation code is not read —
any of the three ends whatever was in flight.

## AOP-3: The fifth outcome is a reallocation

`DIR-4f` implemented `A0(AEh)` as a report with spec `0x0200`. It is not a report at all:

```
fifth():
    chan = cardPort() / 16
    op = operation[chan]
    if (op == 0) return
    if (op != 3 && op != 5 && op != 6) { fail }          # AOP-1b
    operation[chan] = 5
    sector = sectorOf(chan, ctlblock[chan]->entry, frameIndex[chan] - 1)
    sector = brokenSlot(chan, sector) or sector
    slot = the first broken-list slot holding kPsxCardSpareUnused
    if (slot >= 20) { fail }
    if (cardWrite(port, kPsxCardFrameSpareBase + slot, buffer[chan] - 0x80) != 1) { fail }
    broken[chan][slot] = kPsxCardSpareDead
    claimedSlot[chan] = slot
    claimedSector[chan] = sector
    flag[Fifth] = 0
    return                                               # nothing reported yet
```

- **`frameIndex - 1` and `buffer - 0x80` name the frame before the one that failed.** A
  completion advances both and then queues the frame they point at, so while frame `N` is
  in flight the index is `N`. Subtracting one retires frame `N-1`'s sector and moves frame
  `N-1`'s bytes to the spare; the frame the card actually refused stays unremapped and its
  data is never written. `FIO-4`'s synchronous version is handed the failing frame and
  gets this right, so the two disagree. Reproduced — the result is observable and wrong,
  which `HEAP-0` says is exactly the kind to keep.
- **Only a write reaches it.** Codes `3`, `5` and `6` are a write and its two reallocation
  steps; the fifth outcome during a read is a plain failure.
- **It clears its own flag.** Nothing else in the subsystem un-sets a flag it did not set,
  and it has to: the flag would otherwise be waiting for the next `DIR-4b` wait to find.
- **The scan restarts at slot `0`** on every entry, so a card with several dead spares
  rescans from the start once per interrupt. `FIO-4`'s quadratic loop, spread out.

### AOP-3b: The first frame's case is undefined behaviour and is refused

`AOP-3`'s subtraction has no previous frame to name when the failure lands on the
transfer's first: the index goes to `-1`, and the buffer pointer to `0x80` bytes before
the caller's buffer. Reading there is undefined behaviour rather than an observable result,
so `HEAP-0` splits this off — the reallocation is refused and `AOP-1b`'s failure path runs,
where the reference writes whatever was in front of the buffer to a spare and carries on.

The off-by-one itself stays for every other frame, because there the pointer is real and
what it does is observable.

### AOP-3a: Code `5` writes the list, code `6` resumes

Code `5`'s Done handler names the claimed slot, rebuilds the list frame from zero exactly
as `FIO-4` does, and writes it to `0x10 + slot` under code `6`. Code `6`'s handler is two
instructions: set the code back to `3` and run the write completion, so the transfer
resumes at the frame after the bad one. The retired frame's data is never re-sent to its
original sector — the spare holds it, and `FIO-3`'s remap is what finds it again.

## AOP-4: The write's completion — correcting `FIO-7d`

```
writeCompletion(chan):
    if (--remaining[chan] != 0) { the next frame, as FIO-7a }
    flag[Done] = 0
    if (psxCardInfoOperation(port) != 1) { flag[Failed] = 1; finishOperation(chan, 0x8000) }
    operation[chan] = 7
```

**The last frame of a write is followed by an info handshake**, the same one `DIR-8`'s
directory write ends each pass with, and the operation waits for it under code `7`.
`FIO-7d` implemented this as the read's completion plus `FIO-4`, on a symmetry argument.
Three things were wrong: there is no handshake in the read's, the reallocation belongs to
the fifth outcome rather than to the Done path, and the position accounting differs.

The continuation half is the read's with two additions: the sector is remembered in a
per-channel halfword, and the request is a write.

### AOP-4a: A refused handshake leaves the channel stuck

The `operation[chan] = 7` store is past the branch, so it runs on the failure path too —
after `finishOperation` has just set the code to `0`. The channel is then permanently
busy with a code that has no request behind it, and every entry point in the group tests
that word. Reproduced: the caller is told the transfer failed, which is right; it is the
channel that does not recover, and that is an observable result rather than undefined
behaviour.

### AOP-4b: Code `7` advances the position; the read's last frame does not

Code `7` delivers, adds `0x80` to the control block's position and finishes. The read's
last completion delivers and finishes without touching the position. So an asynchronous
read leaves the position one frame short of where the same synchronous transfer would
leave it (`FIO-6`), and an asynchronous write leaves it exactly right. Reproduced.

### AOP-4c: A second event, on a class that is a file descriptor

Both the read's last completion and code `7` call
`DeliverEvent(ctlblock->descriptor, 0x0004)` before the `0xF4000001` one
`finishOperation` sends. `+0x28` is the descriptor number `open` computed, so the class of
this event is an integer between `0` and `15`.

Reproduced. It is a store to the event table, not undefined behaviour, and a caller
waiting on the documented class is unaffected — but a game that happens to own an event of
class `0`-`15` sees a delivery it did not ask for.

## AOP-5: `A0(ACh)`, an asynchronous directory load

```
psxCardStartLoad(unit):
    chan = unit / 16
    operation[chan] = 4
    if (cardRead(unit, 0, frame[chan]) != 1) { operation[chan] = 0; return 0 }
    operation[chan] = 4
    step[chan] = 1
    return 1
```

and the three steps its Done handler runs, one frame per interrupt:

| Step | On arrival |
| --- | --- |
| `1` | check `'M'`,`'C'`; free all fifteen cache entries; read frame `1`; step `2` |
| `2` | if the checksum is good, copy into `dir[index]`; read frame `index + 1`; after fifteen, run `DIR-7`'s repair and `DIR-6b`'s reachability pass, clear the broken list, read frame `0x10`, index `0`, step `3` |
| `3` | if the checksum is good, copy four bytes into `broken[index]`; read frame `0x10 + index`; after twenty, finish with `0x0004` |

This is `DIR-6`'s `loadDirectory` inside out — thirty-six frames without a single blocking
wait.

### AOP-5a: It is not the same load

Three differences from `DIR-6`, all observable and none of them plausibly deliberate:

- **A bad checksum is ignored** rather than invalidating the cache and failing. The entry
  keeps whatever the previous card left in it.
- **The reachability pass seeds on `0x51` alone**, where `DIR-6`'s seeds on `0x51` and
  `0xA1`. So an asynchronous load marks every deleted file unreachable and frees it: **one
  `A0(ACh)` destroys everything `DAPI-8` could have recovered.** The repair pass this load
  also runs is the one that validates deleted chains for a recovery this has just made
  impossible.
- **The collection writes only the state**, not `size` and `next`. A collected entry keeps
  a chain that `DIR-10` cannot see but `FIO-2` can still walk.

### AOP-5b: A bad header is "new card", not a failure

Step `1` on a header that is not `'M'`,`'C'` sets flag `NewCard` and finishes with `0x2000`.
There is no auto-format hook here — `DIR-5c` belongs to the synchronous read alone — so an
unformatted card is indistinguishable from one the transport has not seen.

## AOP-6: `A0(AFh)`, the write test

```
psxCardStartWriteTest(unit):
    chan = unit / 16
    operation[chan] = 8
    psxRomNewCard()
    if (cardWrite(unit, kPsxCardFrameWriteTest, frame[chan]) != 1) { operation[chan] = 0; return 0 }
    return 1
```

`DIR-6a`'s write test raised as an operation. The frame is not stamped and its contents are
whatever the last transfer left in the buffer, so this writes the previous frame's bytes to
frame `0x3F`. Same behaviour as the load's own write test, and the same reason to reproduce
it: what lands on the card is observable.

Note it does **not** set `step`, and its Done handler is code `1`'s — one request, finish.

## AOP-7: `A0(55h)` and `A0(70h)` load both channels

Two slots, one function, and it is **synchronous**:

```
psxCardLoadBothChannels():
    operation[0] = 0; operation[1] = 0
    psxCardInitDirectoryState()
    psxCardLoadDirectory(0)
    psxCardLoadDirectory(0x10)
    return 0
```

Seventy-two frames with `DIR-4c`'s untimed wait behind each one, so on a machine with no
card in either port it does not return. Reproduced; the wait is the reason, and it is
already recorded.

Clearing the two operation codes before the state init is redundant — the init clears them
too — and is reproduced because it costs nothing.

## AOP-8: No new target-only surface

Everything here is portable and reaches the transport through `DIR-13`'s existing thunks.
The two new `A0` entry points are ROM-resident like the rest of the file (`SYS-11a`).

## AOP-9: What the self-test can add

Nothing, for `FIO-10`'s reason: the emulator has no controller port, so an asynchronous
request is queued and then abandoned by `SCHED-4b`'s watchdog, which is what `DIR-14`
already proves. The eight codes are host-tested against the fake card, which answers
synchronously and therefore drives the whole state machine (`AOP-8`).

## AOP-10: What is deliberately absent

- `0xBFC088A0`, the state init's own contents. `psxCardInitDirectoryState` already covers
  what this group needs of it.
- Why the second delivery uses a descriptor as a class (`AOP-4c`), and why this layer's
  class is `0xF4000001` at all (`DIR-4d`).

## Requirements summary

| ID | Requirement |
| --- | --- |
| AOP-1 | Eight operation codes; only the Done slot dispatches on them. |
| AOP-1a | Finishing clears the operation code, the step and the index. |
| AOP-1b | The shared failure path forges Failed and finishes with `0x8000`. |
| AOP-2 | The other four slots end whatever is running, whatever it is. |
| AOP-3 | The fifth outcome starts a reallocation; it is not a report. |
| AOP-3b | Its index arithmetic names the frame before the failing one; the first frame's case is refused. |
| AOP-3a | Code `5` writes the broken list, code `6` resumes the write. |
| AOP-4 | A write's last frame is followed by an info handshake under code `7`. |
| AOP-4a | A refused handshake leaves the channel busy for good. |
| AOP-4b | The write advances the position for its last frame; the read does not. |
| AOP-4c | A second event is delivered on a class that is the file descriptor. |
| AOP-5 | `A0(ACh)` loads the directory asynchronously in three steps. |
| AOP-5a | It differs from `DIR-6` in three ways, one of which destroys deleted files. |
| AOP-5b | A bad header reports "new card", and there is no auto-format here. |
| AOP-6 | `A0(AFh)` writes the write-test frame as an operation. |
| AOP-7 | `A0(55h)`/`A0(70h)` load both channels synchronously. |
| AOP-8 | No new target-only surface. |
| AOP-9 | The self-test gains nothing; `tests/` drives the whole machine. |
| AOP-10 | The state init's contents and the two event-class questions stay open. |
