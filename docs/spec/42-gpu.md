# Specification: The GPU

Derived from [`docs/analysis/55-gpu-survey.md`](../analysis/55-gpu-survey.md) and
[`56-gpu-driver.md`](../analysis/56-gpu-driver.md).

Nine A0 slots, one sync everything funnels through, and **no state at all** — the first
driver group here that keeps not one variable. It is also the group where the reference's
two error paths cannot fire, which is the decision `GPU-3` exists to make.

`55` §1 settles the rest of `project-state` §5 item 4 at the same time: **the SPU has no
surface in this image and the DMA has no API of its own**, so neither becomes a group.

## GPU-1: Nine slots

| Slot | Name here | What |
| --- | --- | --- |
| `A0(46h)` | `psxGpuWriteRect` | a rectangle into VRAM, word by word through `GP0` |
| `A0(47h)` | `psxGpuSendDma` | the same, by DMA on channel 2 |
| `A0(48h)` | `psxGpuControl` | one command to `GP1` |
| `A0(49h)` | `psxGpuCommand` | one command to `GP0`, after a sync |
| `A0(4Ah)` | `psxGpuCommandWords` | `n` words to `GP0`, after a sync |
| `A0(4Bh)` | `psxGpuSendList` | a linked list, by DMA on channel 2 |
| `A0(4Ch)` | `psxGpuAbort` | stop the channel and quieten the GPU |
| `A0(4Dh)` | `psxGpuStatus` | read `GPUSTAT` |
| `A0(4Eh)` | `psxGpuSync` | wait until the GPU can take the next thing |

A-functions, so **ROM-resident** — `PSX_ROM_UNIT`, and `checkimage` enforces it. No B0 or
C0 alias publishes any of them.

`A0(4Fh)`, `A0(50h)`, `A0(52h)` and `A0(53h)` sit in the same run and stay on the
unimplemented stub: they are `docs/analysis/51`'s self-calling slots. `A0(41h)`-`A0(43h)`
and `A0(51h)` are real functions, are not the GPU's, and stay on the stub too.

### GPU-1a: Seven registers, as constants

The reference reaches `GP0`, `GP1`, channel 2's `MADR`/`BCR`/`CHCR`, `DPCR` and `DICR`
through a seven-word pointer table in ROM data. Ours are constants in the shim, which is
`CDI-2`'s decision for the same reason: the same single point of substitution, one
instruction shorter, and `tests/` substitutes the accessors rather than the table.

**There is no RAM state.** Everything the group knows it reads back out of `GPUSTAT`.

## GPU-2: `psxGpuSync` — the spine

```
psxGpuSync():
    if ((GPUSTAT & 0x60000000) == 0):            # no DMA direction selected
        if (GPUSTAT & 0x10000000) return 0
        for (n = 0x10000000; n != 0; n--):
            if (GPUSTAT & 0x10000000) return 0
        report(<"foreground" name>); return -1
    if (CHCR & 0x01000000):                      # channel 2 still running
        for (n = 0x10000000; n != 0; n--):
            if ((CHCR & 0x01000000) == 0) break
        else: report(<"background" name>); return -1
    while ((GPUSTAT & 0x04000000) == 0) {}       # GPU-3
    GP1 = 0x04000000                             # DMA direction off
    return 0
```

- **Two shapes, selected by `GPUSTAT` bits `0x60000000`.** With no direction selected it
  waits on the command bit and returns; with one selected it waits on the channel, then on
  the ready-for-DMA bit, then clears the direction.
- **The direction is cleared only on the second path.** A sync that took the first leaves
  `GP1` alone, so the two are not interchangeable and the branch is not an optimisation.
- **`0` means "the GPU can take the next thing" and `-1` means a wait timed out.** It is one
  of only two entry points here with a result (`GPU-8`).
- The reference loads one counter, in a branch delay slot, and both bounded loops read it.
  Only one of the two can ever run in a single call, so ours uses two locals; the values
  and the behaviour are identical.

### GPU-2a: `0x10000000` iterations is the reference's bound, and it is kept

268 million iterations of a four-instruction loop — several seconds on a 33 MHz R3000A.
It is a timeout in name more than in practice, and it is reproduced as written: shortening
it would make a GPU that is merely slow fail where the reference succeeds, and lengthening
it changes nothing.

## GPU-3: The wait that cannot fail, and the report that cannot print

The third wait in `psxGpuSync` is written as if it were bounded and is not
(`docs/analysis/56` §1a): the counter is assigned in a branch delay slot on both paths into
the test, so the test always passes, the loop has no counter of its own, and the
`"…(BG2)"` report after it is unreachable.

`A0(46h)` waits for the *same* `GPUSTAT` bit with a *different* bound and a *different*
failure: on exhaustion it reports and **falls back into the loop** (`56` §3a). Its counter
then wraps, so a second report is 2³² iterations away.

**So neither of the two places that wait for `0x04000000` can fail, in two different ways.**

`HEAP-0` splits it:

- **Both waits are reproduced as unbounded**, because a machine that stops is an observable
  result and every previous group has reproduced one — `CARD-5b`'s bare spin, `PAD-6b`'s
  two, `STD-2`'s `gets` that cannot end. Inventing a bound would make ours give up where
  the reference does not, which is a visible difference on any GPU that is merely slow.
- **`A0(46h)`'s report is reproduced**, counter and all, including that it does not end the
  wait. It is a `printf` to `stdout` and a call to the abort, both observable.
- **The unreachable report is not written.** No input reaches it, so writing it would be
  inventing a behaviour rather than reproducing one — `PAD-7b`'s reasoning for the dead
  prefill, and `CDF-18a`'s before that.

The consequence is recorded rather than defended against: **a GPU that never reports ready
hangs the machine**, and on the `psxGpuSync` path it does so silently.

## GPU-4: The reporter

```
report(name):
    status = GPUSTAT                             # read before the format string
    psxPrintf(<our format>, name, status)
    psxGpuAbort()
    return
```

- **It aborts.** Every timeout in the group leaves the channel stopped, the GPU's interrupt
  acknowledged and its command buffer cleared — whether or not the caller looks at the `-1`,
  and, on `A0(46h)`'s path, while the caller is still waiting.
- **It returns**, which is what makes `GPU-3`'s report-and-continue possible.
- `GPUSTAT` is sampled before the call rather than inside it, so what prints is the value at
  the moment of the report.

### GPU-4a: The message texts are ours

Four strings: the timeout format and three names for the three waits, plus `A0(46h)`'s own
name. **The calls are reproduced with their argument lists** — that is what a caller who has
replaced `printf` observes, and it is what reaches `stdout` — **and the text is ours**
(`docs/clean-room-policy.md` rule 3, `PAD-4a`'s precedent).

Unlike `puts`'s `"<NULL>"` or `printf`'s `"(null)"`, these strings are not part of any
function's contract: nothing branches on them and no caller is specified to read them.

## GPU-5: `psxGpuWriteRect` — the rectangle, by CPU

```
psxGpuWriteRect(xdst, ydst, xsiz, ysiz, src):
    if ((GPUSTAT & 0x04000000) == 0):
        n = 0x100000
        forever:
            if (n-- == 0) report(<"write rect" name>)      # GPU-3: does not stop the wait
            if (GPUSTAT & 0x04000000) break
    GP0 = 0xA0000000                                       # copy rectangle, CPU to VRAM
    GP0 = (ydst << 16) | (xdst & 0xFFFF)
    GP0 = (ysiz << 16) | (xsiz & 0xFFFF)
    for (i = 0; i < (xsiz * ysiz) / 2; i++): GP0 = *src++
```

- **One word per two pixels, and the division truncates**, so an odd pixel count drops the
  last one. The shift is logical, so a product with the top bit set is treated as unsigned.
- The destination is masked to sixteen bits and the size is masked the same way; neither is
  range-checked against anything.
- **It does not call `psxGpuSync`.** It has its own copy of the wait, with its own bound and
  its own failure — which is the whole of `GPU-3`.

## GPU-6: `psxGpuSendDma` — the rectangle, by DMA

```
psxGpuSendDma(xdst, ydst, xsiz, ysiz, src):
    psxGpuSync()                                 # result discarded
    GP0 = 0xA0000000
    GP0 = (ydst << 16) | (xdst & 0xFFFF)
    GP0 = (ysiz << 16) | (xsiz & 0xFFFF)
    GP1  = 0x04000002                            # DMA direction: CPU to GPU
    DPCR |= 0x800                                # enable channel 2
    MADR = src
    BCR  = ((xsiz * ysiz / 2) / 16) << 16 | 0x10
    CHCR = 0x01000201                            # start, sync mode 1, from RAM
```

- **The sync's `-1` is discarded**, so a timed-out GPU still gets a transfer queued at it.
- **It does not wait for completion.** What waits is the *next* call's `psxGpuSync`, which
  is why that function's second path exists.

### GPU-6a: The block count truncates, so a DMA rectangle can move less than asked

`BCR`'s block count is `words / 16`, truncating. A transfer whose word count is not a
multiple of sixteen **moves less than it was asked to and reports nothing** — 24 words
become one block of 16.

`psxGpuWriteRect`, doing the same job by CPU, moves all of them. **The two entry points are
not interchangeable** for any rectangle that is not a multiple of 32 pixels, and neither
says so. Reproduced: the short transfer is an observable result.

## GPU-7: `psxGpuSendList` — the linked list, and three lines on `stdout`

```
psxGpuSendList(list):
    psxPrintf(<our format>, list)                # GPU-7a
    psxGpuSync()                                 # result discarded
    GP1  = 0x04000002
    DICR = 0                                     # GPU-7b
    DPCR |= 0x800
    MADR = list
    BCR  = 0
    psxPrintf(<our second message>)
    CHCR = 0x01000401                            # start, sync mode 2, linked list
    psxPrintf(<our third message>)
```

### GPU-7a: Three unconditional diagnostics, and two writes inside them

Every linked-list DMA this BIOS performs writes three lines to `stdout`. They are not
conditional on anything, and in the reference **`BCR` and `CHCR` are written in the second
and third `printf`s' branch delay slots** — so the messages bracket the setup rather than
following it.

Reproduced, with `GPU-4a`'s rule for the text: the calls happen and the first carries the
list pointer, because that is the observable behaviour; the words are ours. The delay-slot
placement is reproduced as ordinary statement order — `BCR` before the second message and
`CHCR` before the third — which is what the machine does.

This is tracing that shipped in a retail ROM. `docs/analysis/51` found stubs that shipped;
this is the same thing one level down, and it is reproduced for the same reason: a program
that redirects `stdout` sees it.

### GPU-7b: It zeroes the whole `DICR`

`DICR` is one register for all seven DMA channels — per-channel enables, the master enable
and the write-1-to-clear flags. `psxGpuSendList` stores **zero** into it, so a linked-list
transfer **disables every other channel's DMA interrupt**, the CD-ROM's included
(`docs/spec/37-cdrom-interrupts.md`).

`psxGpuSendDma`, doing a very similar job, does not touch it. Nothing else in this group
does either. Reproduced, and named here so the interaction is on the record rather than
discovered later.

## GPU-8: `psxGpuAbort`, `psxGpuStatus`, and the three command writers

```
psxGpuControl(cmd):        GP1 = cmd                       # no sync
psxGpuCommand(cmd):        psxGpuSync(); GP0 = cmd
psxGpuCommandWords(src,n): psxGpuSync(); for (i=0;i<n;i++) GP0 = *src++
psxGpuStatus():            return GPUSTAT
psxGpuAbort():             CHCR = 0x00000401
                           GP1 = 0x04000000                # direction off
                           GP1 = 0x02000000                # acknowledge the GPU's interrupt
                           GP1 = 0x01000000                # reset the command buffer
```

- **`psxGpuControl` does not sync**, and that is correct rather than an omission: `GP1` is
  the control port and takes commands regardless of what the drawing side is doing. It is
  the only one of the nine with no dependence on `psxGpuSync`.
- **`psxGpuAbort` does not reset the GPU.** There is no `GP1(00)`, so the display mode, the
  drawing area and the display range all survive it. `docs/analysis/55` §4 read the second
  write as "DMA-mode off"; it is the interrupt acknowledge, and `56` §7 corrects it.
- `psxGpuCommandWords`'s loop is unbounded and does not re-sync between words. The GPU's
  FIFO absorbs that and nothing here checks it.

### GPU-8a: Two results, four leaks, and three that promise nothing

Only `psxGpuStatus` and `psxGpuSync` set `$v0` deliberately. Four others leave a value in it
that is **determined** by the code without being the function's result, and reproducing a
determined value is `HEAP-0`'s "observable" side:

| Slot | What `$v0` holds | Ours |
| --- | --- | --- |
| `A0(46h)` | the advanced source pointer, or `0` when the count was zero | reproduced |
| `A0(47h)` | `GP0`'s own address, `0x1F801810` | reproduced |
| `A0(49h)` | **`psxGpuSync`'s result** | reproduced |
| `A0(4Ah)` | `0`, always — the loop counter | reproduced |
| `A0(48h)`, `A0(4Ch)` | nothing writes it | `void` |
| `A0(4Bh)` | the last `printf`'s character count | `void` — see below |

`A0(49h)`'s is worth calling out: it is the **only** way a caller of that entry point can
learn that the sync timed out, so software may well read it even though the reference did
not mean to provide it.

`A0(4Bh)`'s leak is not reproducible. Its value is `printf`'s return, which counts
characters — and `GPU-4a` makes the text ours, so the count would be ours too. A value we
cannot reproduce faithfully is better not invented (`CHR-5a`), so ours is `void`.

## GPU-9: The reference's own display init is unreachable, and is not implemented

`0xBFC00460` is a complete display setup written out of `A0(48h)` and `A0(49h)` with a
settle between every pair — `GP1(00)`, `GP1(03)`, `GP1(06)`, `GP1(07)`, `GP0(E1)`,
`GP0(E3)`, `GP0(E4)`, `GP0(E5)`, and `GP1(08)` three times.

**Nothing in the 512 KB reaches it** (`docs/analysis/56` §8): no `j`/`jal`, no data word, no
computed address. It is not published, and our boot does not need it — the shell and
ordinary software configure the GPU themselves, through the nine.

So it is **not implemented**, and this requirement exists to say why rather than to leave
the omission unexplained. `docs/analysis/56` §8 keeps the sequence, because it is the only
statement in the image of what the reference considers a sane setup, and `GPU-10`'s
self-test step borrows two commands from it.

## GPU-10: What verifies it

- **`tests/`** covers everything but the registers, against a fake part: `psxGpuSync`'s two
  shapes and its three waits, both bounded timeouts firing, `GPU-3`'s two unfailable waits
  reaching their reports and continuing, the reporter's abort, both rectangle paths'
  arithmetic including `GPU-6a`'s truncation, `GPU-7b`'s `DICR` store, the three
  diagnostics, and every one of `GPU-8a`'s return values.
- **`checkimage.py`** pins the nine (`GPU-1`), keeps the four self-calling slots on the
  stub, and enforces ROM residency for all nine.
- **The self-test** drives six of the nine on a CPU, in step 20 (`SELF-10`): `A0(48h)`
  sends `GP1(00)`, `A0(4Dh)` reads `GPUSTAT` back, `A0(49h)` sends an inert `GP0(E3)`, and
  `A0(4Eh)` takes **both** of its shapes — the command-ready path after the reset, and the
  channel path after each transfer. `A0(47h)` then moves one block of sixteen words and
  `A0(4Bh)` walks a one-node list, both called through the installed table because five
  arguments do not fit a register-only vector helper.
- **`A0(46h)` and `A0(4Ah)` need no step**: the boot screen drives both on every boot
  (`SCR-4`, `SCR-3`). That leaves `A0(4Ch)`'s abort, which nothing but `tests/` reaches —
  it is what `GPU-4`'s reporter calls, and no reachable path reports.

`GPU-3` is why the two transfer paths were the last thing here: both end in a wait with no
bound, so a wrong guess about the emulator's `GPUSTAT` would be a hang rather than a failing
step. Measured rather than argued — on PCSX-Redux both complete and both following syncs
answer `0`.

### GPU-10a: A transfer is proved by `MADR`, not by the call returning

Neither transfer path reports anything about its transfer (`GPU-8a`), neither waits for it
(`GPU-6`, `GPU-7`), and the nine publish no way to read VRAM back. So "the call returned"
and "the block moved" are different claims — and the step was caught making only the first
one: with channel 2's start bit cleared in `psxGpuSendDma`, every assertion still passed.

What separates them is the channel's own address register. A block transfer leaves `MADR`
past what it moved — one block of sixteen words, so the source address plus 64 — and a list
transfer leaves it holding the terminator, `0x00FFFFFF`, because the channel follows that
pointer like any other node's. A channel that was never started leaves `MADR` at the address
it was handed.

The step reads `MADR` directly rather than through the driver: the group publishes a writer
for it and no reader (`GPU-1a`), and a diagnostic is not a reason to widen an interface.

Both readings are measured, and clearing either path's start bit now fails the step at
`0xF6`.

## Requirements summary

| ID | Requirement |
| --- | --- |
| GPU-1 | Nine A0 slots, ROM-resident, no aliases. |
| GPU-1a | Seven registers as constants; no RAM state anywhere. |
| GPU-2 | `psxGpuSync`, two shapes, and the only meaningful `0`/`-1` in the group. |
| GPU-2a | `0x10000000` is the reference's bound and is kept. |
| GPU-3 | Neither wait for `GPUSTAT` bit `0x04000000` can fail. Reproduced; the dead report is not written. |
| GPU-4 | The reporter prints, aborts and returns. |
| GPU-4a | The four message texts are ours. |
| GPU-5 | `psxGpuWriteRect`: its own wait, its own failure, one word per two pixels. |
| GPU-6 | `psxGpuSendDma`: sync, set up channel 2, start, do not wait. |
| GPU-6a | The block count truncates, so it can move less than asked. |
| GPU-7 | `psxGpuSendList`: the linked list. |
| GPU-7a | Three unconditional diagnostics, with two register writes between them. |
| GPU-7b | It zeroes the whole `DICR`, disabling every other channel's interrupt. |
| GPU-8 | The abort, the status read and the three command writers. |
| GPU-8a | Two results, four reproduced leaks, three `void`. |
| GPU-9 | The reference's own display init is unreachable and is not implemented. |
| GPU-10 | What `tests/`, `checkimage`, the self-test and the boot screen each cover. |
| GPU-10a | A transfer path is verified by the address `MADR` is left at, not by the call returning. |
