# Analysis: The GPU — the Sync, the Two Transfers, and the Six Small Ones

`docs/analysis/55-gpu-survey.md` §5's four steps, all of them. Nine A0 slots, one seven-word
pointer table, no RAM state.

```sh
R="--slice 0 0x80000 --vma 0xBFC00000"
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc04138 0xbfc04260   # A0(4Eh)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc04260 0xbfc04298   # the reporter
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03d80 0xbfc03ea0   # A0(46h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03ea0 0xbfc03f8c   # A0(47h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03f8c 0xbfc0403c   # A0(48h)-A0(4Ah)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc0403c 0xbfc04138   # A0(4Bh)-A0(4Dh)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc00460 0xbfc00530   # the display init
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03990 0xbfc039b0   # the settle
```

`55` §4c's "unpublished twin" and §4b's three `printf`s are both confirmed below. `55` §4
described `A0(4Ch)` as resetting the GPU; §7 here corrects that.

---

## 1. `A0(4Eh)` at `0xBFC04138` — the sync

Six of the other eight begin with it and every timeout in the group ends in it.

```
sync():
    stat = GPUSTAT
    if ((stat & 0x60000000) == 0):              # no DMA direction selected
        if (stat & 0x10000000) return 0         # ready to receive a command
        n = 0x10000000
        while (n-- != 0):
            if (GPUSTAT & 0x10000000) return 0
        report("GPU_sync(FG)"); return -1
    if (CHCR & 0x01000000):                     # channel 2 is still running
        n = <whatever is left of the same counter>
        while (n-- != 0):
            if ((CHCR & 0x01000000) == 0) break
        else: report("GPU_sync(BG)"); return -1
    if ((GPUSTAT & 0x04000000) == 0):
        while ((GPUSTAT & 0x04000000) == 0) {}   # SS1a -- no bound
    GP1 = 0x04000000                            # DMA direction off
    return 0
```

- **Two shapes, chosen by `GPUSTAT` bits `0x60000000`.** With no DMA direction selected it
  waits on the *command* bit and returns; with one selected it waits on the *channel*, then
  on the *ready-for-DMA* bit, and turns the direction off.
- **The direction is cleared only on the DMA path.** A sync that took the first branch
  leaves `GP1` alone, so the two paths are not interchangeable.
- The counter `n` is loaded once, in the branch delay slot of the very first test, and the
  two bounded loops **share** it. Reaching the second loop after spending part of the
  counter in the first is impossible in practice — the first loop returns rather than
  falling through — but the register is written once for both.

### 1a. The third wait is unbounded, and its diagnostic is unreachable

```
$2 = 0x100000                     # branch delay slot -- executes either way
if (GPUSTAT & 0x04000000) goto check
loop: if ((GPUSTAT & 0x04000000) == 0) goto loop     # no counter in the loop at all
$2 = 0x100000                     # and again on the way out
check: if ($2 != 0) goto done     # always taken
report("GPU_sync(BG2)"); return -1
```

`$2` is `0x100000` on both paths into `check`, so the branch is **always** taken. The
`"GPU_sync(BG2)"` report is dead code, and the loop it was written to bound has no counter.

**A GPU that never asserts `0x04000000` hangs the machine here**, and the message written
for exactly that case can never print. This is the group's central defect and the spec has
to decide about it explicitly rather than by transcription.

### 1b. The two live bounds are `0x10000000`

268 million iterations of a four-instruction loop — several seconds on a 33 MHz R3000A.
A timeout in name; in practice a caller sees a very long stall and then a message.

## 2. The reporter at `0xBFC04260`

```
report(name):
    printf("%s timeout: gp1=%08x\n", name, GPUSTAT)
    A0(4Ch)()                                   # abort -- §7
    return
```

Three things about it:

- **`GPUSTAT` is read before the format string is loaded**, so the value printed is the one
  at the moment of the report and not a re-read.
- **It aborts.** Every timeout in the group leaves the channel stopped, the GPU's interrupt
  acknowledged and its command buffer cleared, whether or not the caller does anything
  about the `-1`.
- **It returns**, which is what makes §3a's behaviour possible.

## 3. `A0(46h)` at `0xBFC03D80` — the rectangle, by CPU

```
A0(46h)(Xdst, Ydst, Xsiz, Ysiz, src):
    if ((GPUSTAT & 0x04000000) == 0):
        n = 0x100000
        forever:                                 # SS3a
            if (n-- == 0) report("GPU_dw")
            if (GPUSTAT & 0x04000000) break
    GP0 = 0xA0000000                             # copy rectangle, CPU to VRAM
    GP0 = (Ydst << 16) | (Xdst & 0xFFFF)
    GP0 = (Ysiz << 16) | (Xsiz & 0xFFFF)
    for (i = 0; i < (Xsiz * Ysiz) / 2; i++):
        GP0 = *src++
```

- **The word count is `Xsiz * Ysiz / 2`** — one word per two pixels, and the division
  truncates, so an odd pixel count drops the last one. The shift is logical, so a product
  with the top bit set is treated as unsigned.
- The coordinate words mask the destination to sixteen bits and **do not mask the size**,
  which is the opposite of `A0(47h)`'s packing — see §4.
- **It has no return value.** `$v0` ends up holding the advanced source pointer, or `0`
  when the count was zero, and the advanced pointer is also written back over the caller's
  fifth-argument stack slot.

### 3a. It never gives up

`A0(46h)`'s wait is not `A0(4Eh)`'s. On exhaustion it calls the reporter and **falls back
into the loop** rather than returning:

```
loop: if (n != 0) goto test
      report("GPU_dw")            # and then falls through to test
test: n = n - 1                   # in the delay slot, so it runs either way
      if ((GPUSTAT & 0x04000000) == 0) goto loop
```

So a GPU that never becomes ready produces **one** message after `0x100000` polls — the
counter wraps to `0xFFFFFFFF` and the next report is 2³² iterations away — and then spins
silently forever, with the reporter's abort having already reset the command buffer
underneath it.

The same condition is waited for in `A0(4Eh)` §1a with no bound at all, and here with a
bound that does not end the wait. **Neither of the two places that wait for
`0x04000000` can fail.**

## 4. `A0(47h)` at `0xBFC03EA0` — the rectangle, by DMA

```
A0(47h)(Xdst, Ydst, Xsiz, Ysiz, src):
    A0(4Eh)()                                    # and its result is discarded
    GP0 = 0xA0000000
    GP0 = (Ydst << 16) | (Xdst & 0xFFFF)
    GP0 = (Ysiz << 16) | (Xsiz & 0xFFFF)
    GP1 = 0x04000002                             # DMA direction: CPU to GPU
    DPCR |= 0x800                                # enable channel 2
    MADR = src
    BCR  = ((Xsiz * Ysiz / 2) / 16) << 16 | 0x10
    CHCR = 0x01000201                            # start, sync mode 1, from RAM
```

- **The sync's `-1` is discarded.** A timed-out GPU still gets a transfer queued at it.
- **The block count truncates** (`SS4a`).
- **It does not wait for completion.** What waits is the *next* call's `A0(4Eh)`, which is
  why the sync's DMA branch exists at all.
- No return value: `$v0` ends up holding `GP0`'s own address, `0x1F801810`.

### 4a. The block count drops the tail

`BCR` is `words / 16` blocks of sixteen, computed with an arithmetic shift and the usual
`+15` correction *for negative values only*. For a positive word count it truncates, so a
transfer whose word count is not a multiple of sixteen **moves less than it was asked to
and says nothing**: 24 words become one block of 16.

`A0(46h)`, doing the same job by CPU, moves all of them. The two are not interchangeable
for any size that is not a multiple of 32 pixels.

### 4b. The packing differs from `A0(46h)`'s in one place

`A0(46h)` builds the size word as `(Ysiz << 16) | (Xsiz & 0xFFFF)` and `A0(47h)` builds it
the same way, but `A0(47h)` computes `Xsiz * Ysiz` **before** masking and `A0(46h)`
computes it after re-loading both from the stack. The results agree for every value that
fits in sixteen bits and differ for values that do not, which is a difference without a
practical case; recorded because a reader comparing the two will notice the two orders.

## 5. `A0(48h)`, `A0(49h)`, `A0(4Ah)` — the command writers

```
A0(48h)(cmd):        GP1 = cmd                             # four instructions, no sync
A0(49h)(cmd):        A0(4Eh)(); GP0 = cmd
A0(4Ah)(src, n):     A0(4Eh)(); for (i=0;i<n;i++) GP0 = *src++
```

- **`A0(48h)` does not sync.** `GP1` is the control port and takes commands regardless of
  what the drawing side is doing, so this is correct rather than an omission — but it makes
  `A0(48h)` the only one of the nine with no dependence on `A0(4Eh)`.
- **`A0(49h)` returns `A0(4Eh)`'s result** by accident: nothing writes `$v0` after the call,
  so a caller that checks it gets `0` or `-1` and the value means "the sync succeeded", not
  "the command was accepted".
- **`A0(4Ah)` returns `0` always**, because its loop counter ends in `$v0`.
- `A0(4Ah)`'s loop is not bounded and does not re-sync between words. The GPU's FIFO is
  what absorbs that, and nothing here checks it.

### 5a. `A0(48h)` has an unpublished twin

`0xBFC03F9C` is the same four instructions as `A0(48h)`. It is not in the A0 master table,
no `j`/`jal` in the ROM or the relocated kernel targets it, and no `lui`/`addiu` pair
computes its address. Sixteen dead bytes between two published functions.

The claim covers `tools/romdis.py` over the whole ROM at `0xBFC00000` and over the kernel
slice at its own VMA — `CDF-17`'s rule about naming the disassembly a negative claim rests
on.

## 6. `A0(4Bh)` at `0xBFC0403C` — the linked list, and three shipped `printf`s

```
A0(4Bh)(list):
    printf("0x01(%08x)\n", list)
    A0(4Eh)()
    GP1  = 0x04000002
    DICR = 0                                     # SS6a
    DPCR |= 0x800
    MADR = list
    BCR  = 0                                     # in printf's branch delay slot
    printf("0x02\n")
    CHCR = 0x01000401                            # in printf's branch delay slot
    printf("0x03\n")
```

- **The three `printf`s are unconditional.** Every linked-list DMA this BIOS performs writes
  three lines to `stdout`. They are tracing that shipped, the same family as
  `docs/analysis/51`'s stubs one level down.
- **Two of the register writes are in the `printf` calls' branch delay slots**, so `BCR` is
  written before the second message and `CHCR` before the third. The messages therefore
  bracket the setup rather than following it, which is what makes them look like a
  deliberate trace rather than a leftover from one debugging session.
- The sync's result is discarded here too.

### 6a. It clears the whole `DICR`, not channel 2's part of it

`DICR` is one register for all seven channels: per-channel enables, the master enable and
the write-1-to-clear flags. `A0(4Bh)` stores **zero** into it, so a linked-list transfer
**disables every other channel's DMA interrupt** — the CD-ROM's included.

Nothing else in the group touches `DICR`. `A0(47h)`, doing a very similar job, does not.

## 7. `A0(4Ch)` and `A0(4Dh)`

```
A0(4Ch)():           CHCR = 0x00000401
                     GP1 = 0x04000000            # DMA direction off
                     GP1 = 0x02000000            # acknowledge the GPU's interrupt
                     GP1 = 0x01000000            # reset the command buffer
A0(4Dh)():           return GPUSTAT
```

**This corrects `55` §4**, which read the second write as "DMA-mode off". `GP1(02)` is the
interrupt acknowledge; the direction is turned off by the first write and the third clears
the command FIFO. **There is no `GP1(00)`**, so the abort does *not* reset the GPU: the
display mode, the drawing area and the display range all survive it.

`A0(4Dh)` is four instructions and the only one of the nine with an honest return value.

## 8. The image's own display init — and nothing calls it

`0xBFC00460` is a display initialisation built entirely out of two of the nine, with a
settle between every pair:

| Call | Value | What |
| --- | --- | --- |
| `A0(48h)` | `0x00000000` | `GP1(00)` reset |
| `A0(48h)` | `0x03000000` | `GP1(03)` display enable |
| `A0(48h)` | `0x06C60260` | `GP1(06)` horizontal display range |
| `A0(48h)` | `0x07040010` | `GP1(07)` vertical display range |
| `A0(49h)` | `0xE1000400` | `GP0(E1)` draw mode |
| `A0(49h)` | `0xE3000000` | `GP0(E3)` drawing area top-left |
| `A0(49h)` | `0xE407FFFF` | `GP0(E4)` drawing area bottom-right |
| `A0(49h)` | `0xE5000000` | `GP0(E5)` drawing offset |
| `A0(48h)` | `0x08000000` | `GP1(08)` display mode — **three times**, with other work between |

The settle at `0xBFC03990` is four stores of zero to a fixed RAM word, `0xA000B068`. Not a
loop: `CDI-4a`'s shape, and the same reason it is not portable.

**Nothing reaches `0xBFC00460`.** No `j` or `jal` in the ROM or the relocated kernel targets
it, no data word anywhere in the 512 KB holds its address, and no `lui`/`addiu` pair
computes it. `0xBFC00778` is called twice, and both call sites are inside this same
region — so the whole of `0xBFC00460`-`0xBFC00890` is reachable only from itself.

So the eleven direct calls to `A0(48h)`, the eight to `A0(49h)` and the single one to
`A0(4Ah)` that `55` counted are **all inside code the image never executes**. The only
other direct call in the group is the reporter's, to `A0(4Ch)`. The nine slots exist for the shell and for
software, which reach them through the A0 vector — the same conclusion `PROTO-8` and
`FILE-2a` had to be corrected into, arrived at here before anything was built on the
opposite.

That does not make the sequence useless: it is the reference's own statement of what a
sane GPU setup looks like, and it is the only such statement in the image.

## 9. What this leaves

Settled: all nine entry points, the sync's three waits and which two can fail, both
transfer paths and their two different arithmetic, the return values (there are two), the
abort's three commands, the reporter, and the fact that the image's own display init is
unreachable.

Not settled:

- **`0xBFC00778`**, which the unreachable display init calls between its second and third
  `GP1(08)`. Unread.
- **`0xBFC0DD00`'s second copy of the `GP0`/`GP1` pair.** Still read by nothing found.
- **Why `A0(4Bh)` clears `DICR` and `A0(47h)` does not.** The behaviour is certain; there is
  no reading of it here.
- **What the shell does with the nine.** Out of scope: the shell is a separate program in
  the ROM and this project does not reimplement it.
- `A0(41h)`, `A0(42h)`, `A0(43h)` — adjacent, unread, not the GPU's (`55` §2a).
