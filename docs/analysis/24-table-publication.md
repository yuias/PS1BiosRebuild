# Analysis: The File and Device Tables Are Published in Low Memory

`C0(12h)` writes four low-memory words that neither `docs/analysis/21-device-table.md` nor
`docs/analysis/23-file-descriptor-table.md` saw, because both read the tables' *users* and
never the routine that sets them up. The consequence is a correction to two shipped
requirements, so it is recorded on its own.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x27c0 0x2870   # C0(12h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2150 0x2190   # the bzero it calls
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4360 0x4384   # the POST write
tools/romdis.py assets/SCPH-1000.bin $K --range 0x2780 0x27e4   # the same four stores
```

## The four words

```
*(0x00000140) = 0x8648          # file control block table base
*(0x00000144) = 0x2C0           # its size in BYTES -- 16 * 0x2C
*(0x00000150) = 0x6EE0          # device table base
*(0x00000154) = count * 0x50    # its size in BYTES
```

Written through `0xA0000140` and friends — the uncached alias, as the rest of the boot
path uses.

This is exactly the shape low memory already publishes the other two tables in:

| Address | Table |
| --- | --- |
| `0x0110` / `0x0114` | TCB table base / size in bytes |
| `0x0120` / `0x0124` | event descriptor table base / size in bytes |
| `0x0140` / `0x0144` | **file control block table base / size in bytes** |
| `0x0150` / `0x0154` | **device table base / size in bytes** |

Base then byte count, four words apart, byte count and not entry count — the same
convention in all four cases. That is what makes this a publication rather than an
incidental store: the pair is the documented way software walks a kernel table.

Identical in all three images, at the same four addresses and with the same `0x2C0`. Only
the two base values move, as they do everywhere else.

## The kernel never reads them back

This is the part that decides how much work the correction is.

`fileControlBlock` (`0x30C8`) computes `0x8648 + fd * 0x2C` from an immediate.
`allocFileControlBlock` (`0x3060`) loops between the immediates `0x8648` and `0x8908`.
`findDevice` (`0x3108`) walks from the immediate `0x6EE0` using the count at `0x7200`.
None of them loads `0x140`, `0x144`, `0x150` or `0x154`.

So the publication is **write-only**: it exists for software's benefit, and repointing it
would not move either table. Contrast the event descriptor table, where `EVT-2` has the
kernel itself read `0x120` back, so the pointer is load-bearing.

That means the correction adds a publication and changes nothing else — no accessor has
to route through low memory, and the tables can stay where they are.

## The rest of `C0(12h)`

Recorded because it is the file abstraction's init and the next group needs it, not
because anything here is settled:

```
*(0x8908) = arg                 # the argument is kept for later; B0(38h) reads it
publish the four words
bzero(0x8648, 0x2C0)            # 0x2150 -- the file table starts cleared
postCode(1)
C0(1Bh)(arg)                    # 0x2870: installs the tty device and opens stdin/stdout
postCode(2)
*(0x7480) = 0
*(0x8644) = 0
A0(96h)()                       # adds the CD-ROM device
A0(97h)()                       # adds the memory card device
```

`0x2150` is `bzero` — it returns `0` for a null pointer or a non-positive length, which is
the quirk `MEM-4` already records. `0x4360` writes its low byte to `0x1F802041`, the
boot-status register, so the reference posts its own progress codes through device init
just as our boot path does.

`0x8644`, between `errno` (`0x8640`) and the table (`0x8648`), and `0x7480` are two more
kernel variables. Neither is read here.

## What this corrects

- **`DEV-2`** says the device table's base and count are "ordinary kernel variables, not
  ABI-fixed low-memory pointers". The first half is wrong: they are published at
  `0x150`/`0x154`.
- **`FD-2`** says the same thing about the file table. Also wrong, at `0x140`/`0x144`.
- **`FD-9`** calls the file group free of any target-only part. A store to an absolute
  low-memory address is exactly such a part.

What both requirements got *right* is the conclusion — the addresses are still ours to
choose. Software reads the published pointer rather than a literal, which is the whole
point of publishing one. The reasoning was sound and the premise was not checked.

Worth stating plainly: both requirements were written from the tables' consumers, and a
table's consumers are the wrong place to look for who advertises it. The event and thread
tables were read the other way round, from `kernelInit`'s equivalent, which is why their
publications were never missed.
