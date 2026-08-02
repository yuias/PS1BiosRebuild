# Survey: The GPU, the DMA, and the SPU

`project-state` §5 item 4 says the remaining interrupt sources — DMA, GPU, SPU — are
"hardware work rather than a group of slots", because "the BIOS has almost no surface for
any of them". **That is right about the SPU, right about the DMA, and wrong about the
GPU**, which has nine published A0 entry points.

This survey establishes which of the three has a surface, measures it, and reads the nine
at survey depth. No requirement is derived from it.

```sh
R="--slice 0 0x80000 --vma 0xBFC00000"
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03d80 0xbfc03ea0   # A0(46h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03ea0 0xbfc03f8c   # A0(47h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03f8c 0xbfc03fac   # A0(48h), and a twin
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03fac 0xbfc03fe0   # A0(49h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03fe0 0xbfc0403c   # A0(4Ah)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc0403c 0xbfc040ec   # A0(4Bh)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc040ec 0xbfc04138   # A0(4Ch), A0(4Dh)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc04138 0xbfc04298   # A0(4Eh) and its reporter
```

---

## 1. How much surface each of the three has

Every hardware register in this image is reached one of two ways: a `lui 0x1F80` in the
code, or a pointer word in ROM data that the code loads first. Scanning for both across
the whole 512 KB settles the question:

| Region | Addresses referenced anywhere in the image |
| --- | --- |
| **GPU** | `0x1F801810` and `0x1F801814`, twice each — a two-word table at `0xBFC0DD00` and the seven-word one at `0xBFC0DE90` |
| **DMA** | **channel 2 only** (`0x1F8010A0`/`A4`/`A8`), plus `DPCR` and `DICR`; and channel 3's `0x1F8010B0`, which is the CD-ROM's |
| **SPU** | **nothing.** No address in `0x1F801C00`-`0x1F801E80` appears anywhere, as data or as an offset |

So:

- **The SPU is genuinely absent.** There is no group to write, and item 4's "hardware
  work" reading is exactly right for it. Whatever configures the SPU on a real machine, it
  is not this ROM.
- **The DMA is not a subsystem either.** Only two channels are ever touched, each by the
  driver that owns the device on the other end: channel 3 by the CD-ROM (already
  implemented, `docs/spec/37-cdrom-interrupts.md`) and channel 2 by the GPU. `DPCR` and
  `DICR` are read-modify-written by both. There is no general DMA API.
- **The GPU is a group of slots**, and the rest of this document is about it.

Both scans are reproducible from the byte image; the second one — the pointer words — is
the one that matters, because the kernel and most of the ROM reach hardware through a
table rather than a `lui`, which is why a `lui`-only scan finds almost nothing.

## 2. The nine slots

The A0 master table is at ROM `0x4300` (`A0(3Fh)` there is `0xBFC018E0`, which
`docs/analysis/04` already identified as `printf`, so the base is confirmed rather than
guessed).

| Slot | Address | What it does |
| --- | --- | --- |
| `A0(46h)` | `0xBFC03D80` | copy a rectangle into VRAM by writing words to `GP0` |
| `A0(47h)` | `0xBFC03EA0` | the same, by DMA on channel 2 |
| `A0(48h)` | `0xBFC03F8C` | one command to `GP1` |
| `A0(49h)` | `0xBFC03FAC` | one command to `GP0`, after a sync |
| `A0(4Ah)` | `0xBFC03FE0` | `n` words to `GP0`, after a sync |
| `A0(4Bh)` | `0xBFC0403C` | a linked list to `GP0` by DMA on channel 2 |
| `A0(4Ch)` | `0xBFC040EC` | abort: stop the channel and reset the GPU |
| `A0(4Dh)` | `0xBFC04120` | read `GPUSTAT` |
| `A0(4Eh)` | `0xBFC04138` | wait until the GPU can take the next thing |

**All nine are on our unimplemented stub** (`src/boot/a0_master.S`,
`Unimplemented 0x0E /* A0(46h)-A0(53h) */`).

`A0(4Fh)`, `A0(50h)`, `A0(52h)` and `A0(53h)` are inside that same run and are
`docs/analysis/51`'s self-calling stubs, so they stay where they are. `A0(51h)` is a real
function and is not the GPU's.

### 2a. Three neighbours that are not the GPU

Adjacent in the table and adjacent in ROM, so worth naming before someone reads them as
part of this group:

| Slot | Address | Status here |
| --- | --- | --- |
| `A0(41h)`, `A0(42h)` | `0xBFC039B0`, `0xBFC03A18` | ~~the critical sections~~. **Wrong** -- `docs/analysis/57` §1: they are the program loader, and the critical sections are not A-functions at all. Unread here, on our stub. |
| `A0(43h)` | `0xBFC03CF0` | unread, on our stub, and it sits immediately before `A0(46h)`. `57` §3c reads it: it is `Exec`. |
| `A0(45h)` | `0xBFC042A0` | the syscall-vector installer, which this project already has — it is laid out *after* the GPU's code, which is a fact about the link order and nothing else |

## 3. The register table

Seven pointer words at `0xBFC0DE90`, in the A-functions' ROM data, and every one of the
nine reaches hardware through them:

| Address | Holds |
| --- | --- |
| `0xBFC0DE90` | `0x1F801810` — `GP0` |
| `0xBFC0DE94` | `0x1F801814` — `GP1`, which is `GPUSTAT` when read |
| `0xBFC0DE98` | `0x1F8010A0` — channel 2 `MADR` |
| `0xBFC0DE9C` | `0x1F8010A4` — channel 2 `BCR` |
| `0xBFC0DEA0` | `0x1F8010A8` — channel 2 `CHCR` |
| `0xBFC0DEA4` | `0x1F8010F0` — `DPCR` |
| `0xBFC0DEA8` | `0x1F8010F4` — `DICR` |

`0xBFC0DD00`/`0xBFC0DD04` is a **second** copy of the `GP0`/`GP1` pair, in a different part
of the data segment, read by nothing this survey found. Recorded, not read.

**There is no RAM state block.** Unlike every driver group so far, nothing here keeps a
variable: the nine functions are stateless, and everything they know they read back out of
`GPUSTAT`.

## 4. What the nine do, at survey depth

### `A0(4Eh)` — the sync, and everything else calls it

```
stat = GPUSTAT
if ((stat & 0x60000000) == 0):                 # no DMA direction selected
    if (stat & 0x10000000) return 0            # ready for a command
    spin up to 0x10000000 times for that bit
    on exhaustion: report("GPU_dw"-style, "GPU_sync(FG)"); return -1
    return 0
if (CHCR & 0x01000000):                        # the channel is still running
    spin up to 0x10000000 times for it to clear
    on exhaustion: report("GPU_sync(BG)"); return -1
if ((stat & 0x04000000) == 0):
    spin for it, WITHOUT a bound                # SS4a
GP1 = 0x04000000                               # DMA direction = off
return 0
```

Six of the other eight begin with a call to it, which makes it the group's spine and the
first thing to read properly.

### 4a. The third timeout cannot fire, and the loop it guards is unbounded

The last wait is written as if it were bounded like the other two, and it is not:

```
$2 = 0x100000                    # in the branch delay slot, so it is set either way
if (stat & 0x04000000) goto check
loop: stat = GPUSTAT             # <- no counter in this loop at all
      if ((stat & 0x04000000) == 0) goto loop
$2 = 0x100000                    # and again on the way out
check: if ($2 != 0) goto done    # always taken
report("GPU_sync(BG2)"); return -1
```

`$2` is loaded with `0x100000` on **both** paths into the test, so the branch is always
taken and the `"GPU_sync(BG2)"` report is **dead code**. The wait it was meant to guard has
no counter. A GPU that never asserts `0x04000000` hangs the machine, and the diagnostic
written for exactly that case can never print.

The other two waits are bounded at `0x10000000` iterations — 268 million, several seconds
of a 33 MHz R3000A, which is a timeout in name more than in practice.

### `A0(46h)` — the same wait again, with a different bound

Waits for `GPUSTAT & 0x04000000` **bounded at `0x100000`**, and on exhaustion reports
under the name `"GPU_dw"` and carries on anyway rather than returning an error. Then
`GP0 = 0xA0000000`, two packed coordinate words, and `(w * h) / 2` words pushed from the
caller's buffer.

So the same condition is waited for in two places with two different bounds and two
different failure behaviours, in functions eight instructions apart.

### `A0(47h)`, `A0(4Bh)` — the two DMA paths

Both select `GP1 = 0x04000002`, or `0x800` into `DPCR`, load `MADR`, and start `CHCR`:
`0x01000201` for the block transfer and `0x01000401` for the linked list. `A0(4Bh)` also
clears `DICR` outright, which is a whole-controller register and not channel 2's.

`A0(47h)`'s `BCR` is `((w * h / 2) + 15) / 16` blocks of `0x10` words, rounded up with the
usual arithmetic-shift correction.

### 4b. `A0(4Bh)` prints three debug lines on every call

`printf("0x01(%08x)\n", list)`, then `printf("0x02\n")`, then `printf("0x03\n")` — one
before the setup, one after `MADR`, one after `CHCR`. They are not conditional on anything.

This is tracing that was left in a shipped ROM, and it means **every linked-list DMA the
BIOS performs writes three lines to the console**. `docs/analysis/51` found stubs that
shipped; this is the same shape one level down.

### The three small ones

- `A0(48h)` is four instructions: `GP1 = arg`. No sync.
- `A0(4Dh)` is four instructions: `return GPUSTAT`.
- `A0(49h)` is `A0(4Eh)` then `GP0 = arg`; `A0(4Ah)` is `A0(4Eh)` then a loop of `n` words.

### 4c. `A0(48h)` has an unpublished twin

`0xBFC03F9C` is the same four instructions as `A0(48h)` — load the `GP1` pointer, store the
argument, return. It is not in the A0 table and nothing jumps to it. Sixteen bytes of
duplicate function between two published ones.

### `A0(4Ch)` — abort

`CHCR = 0x401`, then three `GP1` commands: `0x04000000`, `0x02000000`, `0x01000000` —
direction off, DMA-mode off, and reset the command buffer. The reporter every timeout path
calls ends by calling this, so **a timed-out GPU is left reset rather than left alone.**

## 5. Reading order

1. **`A0(4Eh)` and the reporter at `0xBFC04260`.** Six of the nine begin with it and every
   failure ends in it. Nothing else can be specified until its three waits, its two live
   timeouts and its dead one are settled.
2. **`A0(46h)` and `A0(47h)`** — the two rectangle paths, one polled and one by DMA. They
   are where the coordinate packing and the block arithmetic live, and where the second
   copy of `A0(4Eh)`'s wait is.
3. **`A0(48h)`, `A0(49h)`, `A0(4Ah)`, `A0(4Dh)`, `A0(4Ch)`** — small enough to take
   together once the sync is understood.
4. **`A0(4Bh)`** — last, because its three `printf`s are a policy question and not a
   reading one.

One group, not three: nine functions, one register table, no state.

## 6. What this leaves

Settled: that the SPU has no surface at all, that the DMA has no API of its own, that the
GPU has nine slots and where they are, that they share one seven-word pointer table, and
that they keep no RAM state.

Not settled — everything below survey depth, and in particular:

- The exact coordinate packing in `A0(46h)`/`A0(47h)`, and whether the two agree.
- What `A0(46h)` does after its timeout, which is not "return an error".
- Whether anything in the image calls the nine, or whether they exist only for software.
  The boot's own display path has not been looked at here.
- `0xBFC0DD00`'s second copy of the `GP0`/`GP1` pair.
- `A0(41h)`, `A0(42h)` and `A0(43h)`, which are adjacent, unread and not the GPU's.
