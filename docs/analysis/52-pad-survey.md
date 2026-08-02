# Survey: The Controller Pad

`B0(12h)`-`B0(16h)`, the last real driver in the B0 table
(`docs/analysis/51-published-stubs.md` §3). A survey rather than a group's analysis, for
the same reason `43` was one: the entry points are five, the state is a block, and reading
any one of them out of order means guessing at the others.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4ac8 0x4b90   # B0(12h) InitPad
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4b90 0x4c10   # B0(13h) StartPad
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4c10 0x4c54   # B0(14h) StopPad
tools/romdis.py assets/SCPH-7000.bin $K --range 0x609c 0x61c4   # B0(15h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x61c4 0x62c0   # B0(16h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x43e8 0x4ac8   # the chain node's handler
```

---

## 1. It is the memory card's port, and the memory card's chain

Three facts settle the shape before any of the five is read closely:

| Address | Holds | Meaning |
| --- | --- | --- |
| `0x7258` | `0x1F801040` | the **SIO0 data register** — the controller/memory-card port |
| `0x725C` | `0x1F801070` | `I_STAT` |
| `0x74A8` | the chain node | registered on **chain `2`** |

So the pad shares the port the memory card's transport already drives (`CARD-*`), and it
shares chain `2` with it. **`StartPad` also takes VBLANK's acknowledge**, with
`ChangeClearRCnt(3, 0)` — the same move `CARD-5`'s `StartCard` makes and for the same
reason — and `StopPad` gives it back with `ChangeClearRCnt(3, 1)`.

That makes the pad the memory card's sibling rather than a new subsystem, and it makes the
interaction between them the group's central question: **two drivers, one port, one chain,
one frame interrupt.** Nothing read so far arbitrates between them.

## 2. The five entry points

### `B0(12h)` `InitPad(buf1, size1, buf2, size2)` — `0x4AC8`

```
printf("%s\n", <banner>)                 # A0(3Fh), through the thunk at 0x6AE0
[0x74C4] = 0
[0x74B8] = 0                             # the enable flag, cleared
setFour(0, 0, 0, 0)                      # 0x4B70: [0x74D0], [0x74D4], [0x74E0], [0x74E4]
[0x74C8] = buf1;  [0x74D8] = size1
[0x74CC] = buf2;  [0x74DC] = size2
bzero(buf1, size1); bzero(buf2, size2)
0x4A94()                                 # not read
[0x74B8] = 1                             # the enable flag, set
return 1
```

Two caller-supplied buffers and their sizes, cleared on the way in. **`InitPad` prints a
banner**, which is the first driver in the image to announce itself.

### `B0(13h)` `StartPad()` — `0x4B90`

```
0x43E8()                                 # not read -- reaches 0x1F801040 through [0x7258]
EnterCriticalSection()
SysDeqIntRP(2, &node)                    # C0(03h) -- REMOVE first
SysEnqIntRP(2, &node)                    # C0(02h)
I_STAT  = ~0x0001                        # acknowledge VBLANK
I_MASK |= 0x0001                         # and unmask it
0x43D0(1)                                # [0x8914] = 1, returning the previous value
ChangeClearRCnt(3, 0)                    # take the frame acknowledge from the timer node
ExitCriticalSection()
return 1
```

- **It deregisters before it registers**, so it is idempotent — unlike `CDI-3`'s
  `EnqueueCdIntr`, which is additive, and like `CARD-5`'s `StartCard`.
- **Its critical section is balanced**, unlike the CD file system's (`CDF-16`).
- `[0x8914]` is a new kernel variable and is not one `project-state` lists.

### `B0(14h)` `StopPad()` — `0x4C10`

```
EnterCriticalSection()
ChangeClearRCnt(3, 1)                    # give the frame acknowledge back
SysDeqIntRP(2, &node)
ExitCriticalSection()
return <whatever ExitCriticalSection left in $v0>
```

**No return value of its own.** The function ends `jr $ra; nop` with nothing written to
`$v0`, so what a caller sees is the exit syscall's result. `CHR-5a`'s reasoning applies —
an unset register is not an observable result — but it is worth recording before the group
decides what to answer.

### `B0(15h)` — `0x609C`

A second, later driver. It dispatches on its first argument against `0x10000001`,
`0x20000000` and `0x20000001`, prints a different banner for each family, and writes `0xFF`
to `0x7598`. Not the same state block as `B0(12h)`'s.

### `B0(16h)` — `0x61C4`

Reads the pointer `InitPad` cleared at `0x74C4`, writes `-1` through it, then inspects
bytes at `0x7570` and `0x7571` and compares one against `'A'`. That looks like the received
pad identifier, which would make this the "what is plugged in" query.

## 3. The state block

Contiguous, and everything below `0x74E8` is zero in the image:

| Address | Written by | What |
| --- | --- | --- |
| `0x74A8` | `StartPad` | the chain node — handler, verifier, next |
| `0x74B8` | `InitPad` | the enable flag: `0` at entry, `1` at exit |
| `0x74C4` | `InitPad`, `B0(16h)` | a pointer, cleared then written through |
| `0x74C8`, `0x74CC` | `InitPad` | the two caller buffers |
| `0x74D0`, `0x74D4`, `0x74E0`, `0x74E4` | `0x4B70` | four words, all zeroed by `InitPad` |
| `0x74D8`, `0x74DC` | `InitPad` | the two buffer sizes |
| `0x8914` | `StartPad` | set to `1`, previous value returned |

`0x7570`, `0x7571` and `0x7598` belong to `B0(15h)`/`B0(16h)` and are outside this block.

## 4. The clean-room constraint this group has and no previous one did

`InitPad` prints a banner, and `B0(15h)` prints two more. **`docs/clean-room-policy.md`
says no original strings or branding are reproduced**, and these are the first strings in
the image that are branding rather than diagnostics — the ROM version handling is the only
comparable case so far.

So the group has a deviation to state up front: the banner is printed, because *that* is
observable behaviour, and its text is ours. That is a decision the spec has to make
explicitly rather than by omission.

## 5. Reading order

1. **The chain node and its handler** — `0x43E8` and whatever `0x4A94` is. This is where
   the port is actually driven, and it decides how the pad and the memory card share it.
2. **`InitPad`, `StartPad`, `StopPad`** — small once the handler is understood, and the
   two buffers only mean something after it.
3. **`B0(15h)` and `B0(16h)`** — a separate driver on separate state; last, and possibly
   its own group.

The question group 1 has to answer for the rest: **what happens when the pad's node and
the card's node are both on chain `2` and both want the port.** `CARD-*` owns a transport
that assumes it is alone; nothing in either driver has been seen to arbitrate.

## 6. What this leaves

Everything. This is a survey — no requirement is derived from it, and every address above
is a starting point rather than a conclusion. What it does settle is that the pad is not
DMA, GPU or SPU work, that it reuses two mechanisms the project already implements, and
that it is reachable on the emulator, which the remaining hardware groups are not.
