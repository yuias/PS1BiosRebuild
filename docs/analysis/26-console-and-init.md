# Analysis: The Console Device and the File System's Init

The first actual device, and the boot-time sequence that installs it and opens `stdin`
and `stdout`. `docs/analysis/25-file-functions.md` left seven functions dispatching into
nothing; this is what puts something on the other side.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x27c0 0x2908   # C0(12h), C0(1Bh)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2908 0x2958   # the stdin/stdout opener
tools/romdis.py assets/SCPH-7000.bin $K --range 0x2fc8 0x3000   # ioabort
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3ce0 0x3dac   # B0(48h), for C0(1Bh)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc086b0 0xbfc086d0   # A0(99h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06fdc 0xbfc06fe4   # the shared stub
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d9f0 0xbfc0d9fc   # its B0 thunk
```

## Identification

| Slot | Address | Function |
| --- | --- | --- |
| `A0(99h)` | `0xBFC086B0` | `AddDummyTtyDevice()` |
| `A0(98h)` | `0xBFC0D4CC` | the serial console's installer — **not read** |
| `C0(12h)` | `0x27C0` | the file system's init |
| `C0(1Bh)` | `0x2870` | install the console and open `stdin`/`stdout` |
| — | `0x2908` | the `stdin`/`stdout` opener |
| — | `0x2FC8` | `ioabort(a, b)` |
| — | `0x4360` | `postCode(n)` — writes its low byte to `0x1F802041` |

## `A0(99h)` `AddDummyTtyDevice`

Four instructions: `AddDevice(0xBFC0E350)`.

**Through a thunk, not by name.** `0xBFC0D9F0` is `addiu $10, 0xB0; jr $10; addiu $9, 0x47`
— the B0 vector with function number `0x47`. `AddDummyTtyDevice` is ROM-resident and
`AddDevice` is `B0(47h)` in the relocated kernel, so a direct `jal` cannot encode
(`SYS-11`). Third independent confirmation, after `DEV-8` and our own first boot.

### The descriptor

`0xBFC0E350`, and the reason it is called a *dummy*:

| Offset | Value |
| --- | --- |
| `+0x00` `name` | `"tty"` |
| `+0x04` `flags` | `0x01` — not a tty by bit `0x02`, not a block device, not direct |
| `+0x08` `block_size` | `1` |
| `+0x0C` `description` | `"CONSOLE"` |
| `+0x10`-`+0x4C` | **sixteen copies of `0xBFC06FDC`** |

`0xBFC06FDC` is `jr $ra; move $2, $zero` — return zero, take no arguments, do nothing.

So every operation succeeds and nothing happens. An `open` returns `0`, which `FILE-5`
reads as success; a `write` returns `0` bytes; a `read` returns `0`. This is a device that
exists so that `open("tty00:")` has something to resolve to, not one that does anything.

Two consequences worth naming:

- **`isatty` on the dummy console is false.** Its flag word is `0x01`, and `isatty` tests
  `0x02`. The serial console at `0xBFC0E59C` has `0x03` and reports true. Two devices
  called `"tty"` disagree about whether they are one.
- **`write` to it reports `0`, not the length.** `FILE-8`'s buffered path adds the result
  to the position, so writing to the dummy console never advances anything.

## `C0(1Bh)`, the console installer

```
postCode(3)
*(0x8910) = 0
*(0x890C) = 0
RemoveDevice("tty")             # B0(48h), by name -- both are kernel
postCode(4)
switch (arg):
    0:  A0(99h)()               # the dummy console
    1:  A0(98h)()               # the serial console
    default: return             # WITHOUT opening stdin/stdout
postCode(5)
openStandardDescriptors()       # 0x2908
postCode(6)
```

The `RemoveDevice` comes first so the call is idempotent: whichever console is installed
is deinitialised and its slot freed before the new one is added. Both consoles register
under the same name `"tty"`, which is what makes that work and what makes them
mutually exclusive.

**An argument other than `0` or `1` leaves the machine with no console and no `stdin` or
`stdout` at all** — it returns before the opener. Not an error, and nothing reports it.

`0x8910` and `0x890C` are cleared here and read by nothing analysed. `0x890C` is also
cleared by `findDevice`'s not-found path.

## `0x2908`, the standard descriptors

```
close(0)
close(1)
if (open("tty00:", 1) != 0) return
open("tty00:", 2)
```

So `stdin` is descriptor `0` opened with mode `1`, and `stdout` is descriptor `1` with
mode `2`. Both name the same device and unit.

Three things fall out:

- **The descriptor numbers are not chosen, they are inherited.** Nothing asks for `0` or
  `1`; the two `close`s free the lowest two slots and `FD-5`'s first fit hands them back
  in order. The check `!= 0` after the first `open` is what enforces it — if `stdin` did
  not land on `0`, `stdout` is never opened.
- **`"tty00:"` is the device `"tty"` and unit `0`**, parsed by `FILE-4a`'s hexadecimal
  rule. A worked example of `FILE-4b`: the name ends in `y`, so only the `00` is eaten.
- **The modes are `1` and `2`**, which is the first evidence of what `open`'s `mode` bits
  mean — presumably read and write. Nothing in the file group tests either bit, so this
  is suggestive and not established.

## `C0(12h)`, the file system's init

```
*(0x8908) = arg
publish the four table words          # docs/analysis/24
bzero(0x8648, 0x2C0)                  # the file control block table
postCode(1)
C0(1Bh)(arg)                          # install the console, open stdin/stdout
postCode(2)
*(0x7480) = 0
*(0x8644) = 0
A0(96h)()                             # add the CD-ROM device
A0(97h)()                             # add the memory card device
```

One argument, threaded through to `C0(1Bh)` as the console selector and also stored at
`0x8908` for `B0(38h)` to read later.

The two variables cleared between the console and the drivers, `0x7480` and `0x8644`, are
read by nothing analysed. `0x8644` sits between `errno` (`0x8640`) and the table
(`0x8648`).

## The deferred diagnostics, now readable

`docs/analysis/25` and `FD-5a` deferred four messages without knowing their text. The
kernel's string table has all of them:

| Address | String | Used by |
| --- | --- | --- |
| `0x6DD4` | `"invalid lseek arg"` | `lseek`, bad `whence` |
| `0x6DE8`, `0x6E08` | `"offset not on block boundry\n"` | `read` and `write`, one copy each |
| `0x6E28` | `"ioabort exit:%s %s\n"` | `ioabort` |
| `0x6E3C` | `"out of file descriptors"` | the allocator, with `0x6E54` `""` |
| `0x6E58` | `"%s is not known device\n"` | `findDevice` |
| `0x6E70` | `"Known devices are:\n"` | `findDevice`, before `B0(49h)` |
| `0x6E84` | `"_is_samedev"` | `ioabort`'s caller at `0x33A4` |

Two of these settle open questions:

- **`0x6E84` names the function at `0x33A4`.** `docs/analysis/25` called it `sameUnit`
  from its behaviour; the reference calls it `_is_samedev`. The reading was right and now
  has a name.
- **`FD-5a`'s message is not just a message.** `ioabort` prints
  `"ioabort exit:%s %s\n"` and then calls `A0(B2h)` with `1`. So running out of file
  descriptors goes through an abort path, not a `printf`.

  **Correction, from `docs/analysis/31`:** this paragraph originally added "and `ioabort`
  does return, so the allocator's `0` still reaches its caller", on the strength of the
  `jr $ra` at the end of `0x2FC8`. That is wrong. `A0(B2h)` is a `longjmp`, so `ioabort`
  never comes back and the `jr $ra` is dead code.

`"boundry"` is the reference's spelling.

## What this leaves

Settled: the dummy console end to end, the console installer, the file system's init
order, and where `stdin` and `stdout` come from.

Not settled:

- `A0(98h)`, the serial console. It is a real driver over the SIO port and is the first
  thing here that needs hardware analysis.
- `A0(96h)` and `A0(97h)` — the CD-ROM and memory card installers, and the drivers behind
  them.
- `A0(B2h)`, `ioabort`'s tail.
- `0x7480`, `0x8644`, `0x890C`, `0x8910`.
- What `open`'s `mode` values `1` and `2` mean beyond "what `stdin` and `stdout` use".
