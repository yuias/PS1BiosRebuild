# Analysis: The Asynchronous Card API — the Eight Operation Codes

The last of the memory card. `DIR-4f` recorded that the five outcome slots dispatch on an
operation code and implemented one of eight; `FIO-7` added two more by reading `read` and
`write`, and took the third of them on symmetry (`FIO-7d`). This reads the dispatch itself.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0b394 0xbfc0b648   # the four outcome handlers
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0b648 0xbfc0bff0   # the Done dispatch, codes 1-8
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0bff0 0xbfc0c048   # finishOperation
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0c048 0xbfc0c1dc   # A0(AFh), A0(ABh), A0(ACh)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc09914 0xbfc0994c   # A0(55h) / A0(70h)
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 --range 0x2a30 0x2a60
```

---

## 0. The dispatch

`A0(A7h)`'s handler (`0xBFC0B648`) is the only one of the five that is more than a report.
It reads the channel's operation code and jumps through a table:

```
op = operation[chan]
if (op == 0) return                       # nothing running: the outcome is dropped
if ((unsigned)(op - 1) >= 8) goto fail    # 0xBFC0BFB8
jump to table[op - 1]                     # the table is at 0xBFC0DC90
```

| Code | Handler | Raised by | What it is |
| --- | --- | --- | --- |
| `1` | `0xBFC0BA8C` | `A0(ABh)` | the info handshake |
| `2` | `0xBFC0B6BC` | `read` (`FIO-7`) | one frame in |
| `3` | `0xBFC0B7F4` | `write` (`FIO-7`) | one frame out |
| `4` | `0xBFC0BAA0` | `A0(ACh)` | the asynchronous directory load |
| `5` | `0xBFC0B954` | the fifth outcome | a retired frame's data going to a spare |
| `6` | `0xBFC0BA38` | code `5` | the broken-frame list going back to the card |
| `7` | `0xBFC0BA44` | code `3` | the write's closing info handshake |
| `8` | `0xBFC0BA8C` | `A0(AFh)` | the write test |

Codes `1` and `8` share a handler: both are one request that has nothing to follow it.

### 0a. The state block, completed

`32`'s survey and `40` between them named half of this. All of it, per channel:

| Address | Contents |
| --- | --- |
| `0xA0009F20` | the operation code, `0` when idle |
| `0xA0009F28` | `A0(ACh)`'s step: `1` header, `2` directory, `3` broken list |
| `0xA0009F30` | `A0(ACh)`'s index within a step |
| `0xA0009F50` | the transfer's frame index |
| `0xA0009F58` | frames still to do |
| `0xA0009F60` | the broken-list slot a reallocation has claimed |
| `0xA0009F68` | the sector that slot is replacing |
| `0xA0009F70` | the file control block |
| `0xA0009F78` | where the next frame goes |
| `0xA0009F88` | halfword: the sector the last write was sent to |

And `0xA000B9D0` + `i * 4` is outcome flag `i` (`DIR-4`), which several handlers write by
hand.

### 0b. `finishOperation` clears three words, not one

```
finishOperation(chan, spec):      # 0xBFC0BFF0
    operation[chan] = 0
    step[chan]      = 0
    index[chan]     = 0
    DeliverEvent(0xF4000001, spec)
```

`DIR-4e` implemented the first and the last. The two `A0(ACh)` words are cleared here too,
which is what lets a failed load be retried without leaving a step behind.

## 1. The four reporting handlers

`A0(A8h)`, `A0(A9h)` and `A0(AAh)` are one function each, and they are what `DIR-4e`
already does:

```
handler():                        # 0xBFC0B5A0, 0xBFC0B54C, 0xBFC0B5F4
    chan = cardPort() / 16
    if (operation[chan] != 0) finishOperation(chan, spec)
```

with `spec` `0x8000`, `0x0100` and `0x2000` respectively. No operation code is consulted:
a failure, a timeout or a new card ends whatever was running, whatever it was.

### 1a. The fifth outcome is a reallocation, not a report

`A0(AEh)`'s handler (`0xBFC0B394`) is the asynchronous half of `FIO-4`:

```
chan = cardPort() / 16
op = operation[chan]
if (op == 0) return
if (op != 3 && op != 5 && op != 6) goto fail            # 0x8000
operation[chan] = 5
sector = sectorOf(chan, ctlblock[chan]->entry, frameIndex[chan] - 1)
sector = brokenSlot(chan, sector) or sector
slot = the first broken-list slot holding -1
if (slot >= 20) goto fail
if (_card_write(port, 0x24 + slot, buffer[chan] - 0x80) != 1) goto fail
broken[chan][slot] = -2
claimedSlot[chan]  = slot
claimedSector[chan] = sector
flag[4] = 0
return                                                  # no outcome reported yet
```

- **`frameIndex - 1` and `buffer - 0x80` name the wrong frame.** A completion advances the
  index and the buffer and *then* queues the frame they now point at, so while frame `N`
  is in flight the index is `N` — the frame the card has just refused. Subtracting one
  retires frame `N-1`'s sector and copies frame `N-1`'s bytes to the spare, leaving the
  frame that actually failed unremapped and its data unwritten. The synchronous `FIO-4` is
  handed the failing frame directly and gets this right, so the two paths disagree.

  On the transfer's *first* frame there is no previous one: the index goes to `-1`, whose
  sector `FIO-2` computes as `entry * 64 + 63`, and the buffer pointer lands `0x80` bytes
  before the caller's.
- **The slot is claimed with `-2` and named later**, which is `FIO-3a`'s ordering, here
  split across two interrupts.
- **The scan restarts at `0`** every time this runs, so a card with several dead spares
  rescans from the beginning — `FIO-4`'s quadratic loop, one interrupt per pass.
- **It clears its own flag.** `A0(AEh)` set flag `4` before calling this; nothing else in
  the subsystem un-sets a flag it did not set.
- Only a **write** can reach it: codes `3`, `5` and `6` are the write and its two
  reallocation steps. A read that provokes the fifth outcome is reported as a plain
  failure.

Code `5`'s Done handler (`0xBFC0B954`) is the other half:

```
operation[chan] = 6
broken[chan][slot] = claimedSector[chan]
frame = the channel's frame buffer
bzero(frame, 0x80); memcpy(frame, &broken[chan][slot], 4); stamp(frame)
if (_card_write(port, 0x10 + slot, frame) != 1) { flag[0] = 0; flag[1] = 1; fail }
```

and code `6`'s is two instructions — `operation[chan] = 3; goto the write completion` — so
a successful reallocation drops straight back into the transfer at the frame after the bad
one. The retired frame's data is never re-sent to its original sector; the spare has it.

## 2. `0xBFC0B7F4` — the write completion, which `FIO-7d` guessed wrong

```
if (--remaining[chan] != 0) goto continue
flag[0] = 0
if (A0(ABh)(port) != 1) { flag[1] = 1; finishOperation(chan, 0x8000) }
operation[chan] = 7
return

continue:                       # identical to the read's, with two differences
    buffer[chan] += 0x80
    ctlblock[chan]->position += 0x80
    frameIndex[chan] += 1
    sector = sectorOf(chan, ctlblock[chan]->entry, frameIndex[chan])
    sector = brokenSlot(chan, sector) or sector
    lastWriteSector[chan] = sector                       # halfword, 0xA0009F88
    if (_card_write(port, sector, buffer[chan]) != 1) { flag[0] = 0; flag[1] = 1; fail }
```

**The last frame of a write is followed by an info handshake**, exactly as `DIR-8`'s
directory write ends each of its two passes with one — and the operation moves to code `7`
to wait for it. `FIO-7d` implemented this as the read's completion with `FIO-4` bolted on;
that is wrong in three ways: there is no handshake, the reallocation lives in the fifth
outcome rather than in the Done path, and the position accounting differs (below).

`A0(ABh)` sets `operation[chan] = 1` as it queues the request, and the code `7` store
immediately overwrites it. The window is one instruction and no interrupt can land in it,
because the request has only just been queued.

### 2c. A refused handshake leaves the channel stuck

The `operation[chan] = 7` store is at `0xBFC0B860`, past the branch, so **both** paths
reach it. On the failure path `finishOperation` has just set the code to `0` and delivered
`0x8000`, and this puts it back to `7` — a code with no outstanding request behind it.
Nothing will ever complete it, and every entry point in the group tests the same word, so
that channel is refused from then on. Only `A0(55h)` or a `read`/`write` failure path
clears it.

The caller is told the transfer failed, so the report is right; it is the channel that
does not recover.

### 2a. Code `7`, and where the last frame's position goes

```
                                # 0xBFC0BA44
DeliverEvent(ctlblock[chan]->descriptor, 0x0004)
ctlblock[chan]->position += 0x80
finishOperation(chan, 0x0004)
```

So a **write** advances the control block's position for its final frame and a **read**
does not — the read's completion calls `finishOperation` and the second `DeliverEvent`
without touching the position. An asynchronous read therefore leaves the position one
frame short of where the same synchronous read would leave it, and a write leaves it
exactly right.

### 2b. The second event's class is the file descriptor

Both the read's last completion and code `7` call `DeliverEvent(ctlblock->+0x28, 0x0004)`,
and `+0x28` is the control block's own descriptor number — `open` writes it as
`(block - table) / 0x2C` (`0x2A4C`). So the class of this event is a small integer between
`0` and `15`.

Nothing suggests that is deliberate. It is delivered in addition to the `0xF4000001` one
`finishOperation` sends, so a caller that waits on the documented class still works; the
extra delivery matches a descriptor only if something opened an event whose class is a
descriptor number. Recorded and reproduced — it is an observable store to the event table,
not undefined behaviour.

## 3. `A0(ACh)` — an asynchronous directory load

```
_card_load(port):                 # 0xBFC0C140
    chan = port / 16
    operation[chan] = 4
    if (_card_read(port, 0, frameBuffer[chan]) != 1) { operation[chan] = 0; return 0 }
    operation[chan] = 4
    step[chan] = 1
    return 1
```

Its Done handler is a three-step machine on `step[chan]`, and between them the three steps
are `DIR-6`'s `loadDirectory` turned inside out — one frame per interrupt instead of
thirty-six blocking waits.

| Step | On arrival |
| --- | --- |
| `1` | check `'M'`,`'C'`; free all fifteen cache entries; read frame `1`; step `2` |
| `2` | copy the frame into `dir[index]` if its checksum is good; read frame `index+1`; at fifteen, run the repair and reachability passes, clear the broken list, read frame `0x10`, step `3` |
| `3` | copy four bytes into `broken[index]` if its checksum is good; read frame `0x10+index`; at twenty, finish with `0x0004` |

A step value outside `1`-`3` takes the shared failure path, as does an operation code
outside `1`-`8`: `flag[0] = 0`, `flag[1] = 1`, `finishOperation(chan, 0x8000)`.

### 3a. It is not the same load as `DIR-6`

Three differences, all of them observable, and none of them looks intentional:

- **A bad checksum is ignored.** `DIR-6` invalidates the whole cache and fails; this skips
  the copy and carries on, leaving that one entry as whatever the previous card left
  there. Twenty-one of the thirty-six frames are read this way.
- **The reachability pass seeds on `0x51` alone.** `DIR-6`'s seeds on `0x51` *and* `0xA1`
  (`0x8E24`-`0x8E2C`). So an asynchronous load collects every deleted file as unreachable
  and marks it free — **one `A0(ACh)` destroys everything undelete could have recovered**,
  in the cache. `DIR-7`'s repair, which this load also runs, is what validates deleted
  chains for a recovery this pass has just made impossible.
- **The collection writes only the state.** `DIR-6` writes `size = 0` and
  `next = 0xFFFF` too. A collected entry here keeps a size and a chain, which `DIR-10`
  cannot see (it matches on the state) but `FIO-2`'s walk can, if something reaches it
  through `+0x24`.

### 3b. A bad header is reported as a new card

Step `1` on a header that is not `'M'`,`'C'` sets flag `3` and finishes with `0x2000` — the
"card you have not seen before" outcome, not a failure. `DIR-5a` gives that spec a
meaning: it is what makes the synchronous path reload. Here it is what an unformatted card
looks like, and there is no auto-format hook on this path (`DIR-5c` is the synchronous
read's alone).

## 4. `A0(AFh)` — the write test as an operation

```
_card_write_test(port):           # 0xBFC0C048
    chan = port / 16
    operation[chan] = 8
    _new_card()
    if (_card_write(port, 0x3F, frameBuffer[chan]) != 1) { operation[chan] = 0; return 0 }
    return 1
```

Frame `0x3F` and the frame buffer's current contents, unstamped — `DIR-6a`'s write test,
raised as an operation instead of buried in a load. It is the only thing here that writes
without having read something first, and what it puts on the card is whatever the last
transfer left in the buffer.

## 5. `A0(55h)` and `A0(70h)` — `0xBFC09914`, twice

```
operation[0] = 0; operation[1] = 0
initCardState()                   # 0xBFC088A0
loadDirectory(0)                  # unit 0
loadDirectory(0x10)               # unit 0x10, which is channel 1
return 0
```

Two A0 slots, one function. It is the only thing that loads both channels, and it is
**synchronous** — two thirty-six-frame loads, each with `DIR-4c`'s untimed wait per frame,
so on a machine with no card in either port it does not return. `39` recorded it as
"reached from none of the device's entry points"; it is reached from the A0 table.

## 6. What this leaves

Settled: all eight operation codes, the state block, `finishOperation`, the five outcome
handlers, `A0(ACh)`, `A0(AFh)`, `A0(55h)`/`A0(70h)`, and `FIO-7d`.

Not settled:

- Why the second `DeliverEvent` uses a descriptor number as a class (§2b). The behaviour
  is certain; that it is a mistake is an inference.
- Why `resetState`'s undeliveries and `finishOperation`'s delivery name `0xF4000001` when
  the transport delivers on `0xF0000011` (`DIR-4d`, still open).
- The `0xBFC088A0` state init's own contents, which nothing here needed.
