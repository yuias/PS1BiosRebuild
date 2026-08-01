# Analysis: The CD-ROM — Survey

`A0(96h)` and everything behind it. A survey rather than a group's analysis, for the same
reason `docs/analysis/32-memory-card-survey.md` was one: the subsystem is about `0x3200`
bytes across two disjoint regions of ROM, which is half again what the memory card came to,
and specifying it in one pass would mean guessing at parts of it.

What this establishes: the boundaries, the shared state, which pieces depend on which, and
where the hardware actually is.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc085b0 0xbfc085d0   # A0(96h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04850 0xbfc04910   # A0(A2h), A0(A3h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04a10 0xbfc04a50   # a register access
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc04bc4 0xbfc04c70   # A0(7Ch), A0(7Eh)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc071a0 0xbfc07260   # the file system's init
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d570 0xbfc0d620   # NOT part of it
tools/dumpvectors.py assets/SCPH-7000.bin --table a0
```

## `A0(96h)` and the descriptor

Four instructions, the same shape as `A0(97h)`, `A0(98h)` and `A0(99h)`:
`AddDevice(0xBFC0E2F0)` through the `B0(47h)` thunk.

| Field | Value |
| --- | --- |
| `name` | `"cdrom"` |
| `flags` | `0x14` |
| `block_size` | `0x800` |
| `description` | `"CD-ROM"` |
| `init` `+0x10` | the shared stub |
| `open` `+0x14` | `0xBFC078A4` |
| `transfer` `+0x18` | the stub |
| `close` `+0x1C` | `0xBFC079F8` |
| `ioctl` `+0x20` | the stub |
| `read` `+0x24` | `0xBFC07A04` |
| `write` `+0x28` | the stub |
| `erase` `+0x2C`, `undelete` `+0x30` | the stub |
| `firstfile` `+0x34` | `0xBFC081FC` |
| `nextfile` `+0x38` | `0xBFC08098` |
| `format` `+0x3C` | the stub |
| `+0x40` | `0xBFC08354` |
| `rename` `+0x44` | the stub |
| `deinit` `+0x48` | `0xBFC072B8` |
| `+0x4C` | the stub |

Four things fall out.

- **`0x14` is `block | direct` again**, with a block size of `0x800` — a CD sector. So
  `FILE-8`'s direct path applies exactly as it does for the memory card, and `FILE-8`'s
  boundary check rejects a position that is not a multiple of `0x800`.
- **It is read-only.** No `write`, no `erase`, no `undelete`, no `format`, no `rename`.
- **It is the device that answers `+0x40`.** `DAPI-1` named `B0(40h)`'s entry point after
  its slot because the only device that populated the rest of the directory API declined
  this one. `0xBFC08354` takes `(fcb, name)`, walks the name a character at a time and
  builds something in a static at `0xA0009D80` — consistent with a working directory, and
  the group that reads it will settle it.
- **A name a filename can reach.** `"cdrom"` ends in `m`, which is not a hex digit, so
  `FILE-4b`'s trailing-hex rule leaves it alone. `docs/analysis/25` noted that a device
  called `"cd"` could not be opened by any filename; this is not that device.

## Three halves, not two

| Region | Size | What it is |
| --- | --- | --- |
| `0xBFC04850`-`0xBFC06700` | `0x1EB0` | the driver: commands, interrupts, events |
| `0xBFC072B8`-`0xBFC085B0` | `0x12F8` | the file system: the `"cdrom"` device |
| `0xBFC0D5F0`-`0xBFC0D800` | `0x210` | **not part of either** — see below |

The memory card's two halves met at three kernel functions. These two meet at **six A0
slots and one event class**, and the file system contains no hardware access at all.

## Where the hardware is

The driver never materialises a register address. It loads each one from a **table of four
pointers in ROM data** at `0xBFC0DF58`:

| Address | Contents |
| --- | --- |
| `0xBFC0DF58` | `0x1F801800` — the index register |
| `0xBFC0DF5C` | `0x1F801801` |
| `0xBFC0DF60` | `0x1F801802` |
| `0xBFC0DF64` | `0x1F801803` |

Nineteen `lw` sites read them, and every register access in the subsystem is a byte load or
store through one of the four. A scan of the whole ROM for `lui rX, 0x1F80` finds nothing
in either region — the only `0x1F80xxxx` constants near this code are the SPU's and
`RAM_SIZE`'s, in unrelated functions.

That is the shape `docs/emulator-harness.md` §5a asks for and the serial console had to be
given by hand: **the part is already behind one accessor**, and it is a data table rather
than code, so `tests/` can substitute a fake by pointing four words somewhere else.

And unlike the DUART, the part on the other side of those pointers is emulated here:
§5b records what the four registers actually read back, and `-iso` attaches a CUE+BIN. So
this subsystem can be checked against something other than a fake -- the first in the
project that can.

## The driver

### Two chain nodes, not one

`A0(A2h)` (`0xBFC04850`) is `EnqueueCdIntr`:

```
node1 = {next: 0, handler: 0xBFC0506C, verifier: 0xBFC04DEC}   # 0xA00091D0
SysEnqIntRP(0, node1)
node2 = {next: 0, handler: 0xBFC050A4, verifier: 0xBFC04FBC}   # 0xA00091E0
SysEnqIntRP(0, node2)
```

and `A0(A3h)` (`0xBFC048D0`) is the mirror, two `SysDeqIntRP` calls. Both nodes go on
**chain `0`**, where the memory card's go on chain `2` (`CARD-1`).

The four functions they name are `A0(90h)`-`A0(93h)`, and the pairing makes the naming
plain: `A0(90h)`/`A0(92h)` are one verifier/handler pair and `A0(91h)`/`A0(93h)` the other.
Which is the drive's interrupt and which the DMA's is not established here.

### One command at a time

`0xA0009154` is the busy word — the most-referenced variable in the subsystem, 59 sites.
`A0(7Ch)`, `A0(7Eh)` and `A0(81h)` all begin the same way:

```
if (commandInFlight != 0xFFFF) return 0
```

so **`0xFFFF` is idle** and anything else is a command number. All three then go through one
shared entry at `0xBFC06548`. That is the memory card's `CARD-3`'s "a channel takes one
request at a time", one layer lower and with the drive as the only channel.

### It reports through events, heavily

Twenty-nine `DeliverEvent` calls and twelve `UnDeliverEvent`s, all from the driver. Two
`ReturnFromException` calls, which is the handlers ending the way `IRQ-6b`'s do.

The class is **`0xF0000003`**, which `DEFI`'s table already calls the CD-ROM's — so the
first real client of the class `C0(0Ch)`'s default node has been reporting all along is the
CD's own driver, which claims the interrupt for itself.

## The file system

`0xBFC071A0` is its init, and it is the whole interface in one function:

```
EnqueueCdIntr()                                    # A0(A2h)
for spec in (0x0010, 0x0020, 0x0040, 0x0080, 0x8000):
    ev = OpenEvent(0xF0000003, spec, 0x2000, 0)    # mode 0x2000: mark, not callback
    store it
enable all five
```

- **Five events on five specs**, the same shape as the memory card's five outcome flags —
  and for the same reason: the driver is asynchronous and the file system is not.
- **Mode `0x2000` is the marking mode**, so the file system waits by polling `TestEvent`
  (seven call sites) rather than blocking in `WaitEvent`. `EVT-1`'s "`OpenEvent` leaves the
  event disabled" is why the five `EnableEvent` calls exist.
- **`A0(A1h)` `SystemError` is called eight times.** This is the most diagnostic-heavy code
  in the reference so far, and `A0(A1h)` is still only named by convention
  (`project-state` §5) — reading it is now on the critical path rather than a loose end.
- `A0(A4h)` (`0xBFC07B88`) and `A0(A5h)` (`0xBFC07C1C`) live inside this region and are
  called from it, so they are the file system's own published entry points rather than the
  driver's.

## The A0 slots

Everything the subsystem publishes, by region:

| Slot | Address | Region |
| --- | --- | --- |
| `A0(78h)` | `0xBFC04ABC` | driver |
| `A0(7Ch)` | `0xBFC04BC4` | driver |
| `A0(7Eh)` | `0xBFC04C38` | driver |
| `A0(81h)` | `0xBFC04D50` | driver |
| `A0(90h)`-`A0(93h)` | `0xBFC04DEC`, `0xBFC04FBC`, `0xBFC0506C`, `0xBFC050A4` | driver — the two chain pairs |
| `A0(94h)` | `0xBFC04AA0` | driver |
| `A0(95h)` | `0xBFC04910` | driver |
| `A0(9Eh)` | `0xBFC050DC` | driver |
| `A0(A2h)`, `A0(A3h)` | `0xBFC04850`, `0xBFC048D0` | driver — enqueue/dequeue |
| `A0(A4h)`, `A0(A5h)` | `0xBFC07B88`, `0xBFC07C1C` | file system |
| `A0(96h)` | `0xBFC085B0` | the device registration |

Sixteen slots, which is more than the memory card's fifteen.

## The state

| Range | Used by |
| --- | --- |
| `0xA0009150`-`0xA00091F4` | the driver, including both chain nodes at `0x91D0`/`0x91E0` |
| `0xA0009D70`-`0xA0009E14` | the file system's path handling |
| `0xA000B0C0`-`0xA000B111` | the file system |
| `0xA000B930`-`0xA000B9C8` | the file system, including the five event handles at `0xB9B8` |

Note `0xA000B9B8` sits directly below the memory card's five outcome flags at
`0xA000B9D0` — the two file systems' state is interleaved in the same block, which is worth
knowing before assuming an address belongs to whichever driver is being read.

## What is not part of this

`0xBFC0D5F0`-`0xBFC0D800` touches the same four registers through a **second** pointer
table at `0xBFC0E620`, and is reached from a wrapper at `0xBFC0D570` that stops the drive,
diagnoses `SystemError('D', 0x38B)` on failure, and then tail-calls an ordinary library
function. No device entry point reaches it and no A0 slot points into it.

Two register tables for one part, used by two pieces of code that do not call each other,
is worth recording as the survey's one genuine surprise. Which piece the machine actually
depends on is not established here.

## How this splits

Three groups, in dependency order. Each is comparable to a memory card group.

1. **The CD-ROM driver's interrupt plumbing.** `A0(A2h)`/`A0(A3h)`, the two chain nodes,
   `A0(90h)`-`A0(93h)`, `A0(9Eh)` and `A0(94h)`, and the event reporting. This is where the
   hardware and the register table live, and it answers what the twenty-nine deliveries
   say. Nothing above it works without it.
2. **The command interface.** `A0(78h)`, `A0(7Ch)`, `A0(7Eh)`, `A0(81h)`, `A0(95h)` and the
   shared entry at `0xBFC06548` — issuing a command and finding out what happened. The busy
   word and its `0xFFFF` belong here.
3. **The file system.** The `"cdrom"` device's seven entry points, `A0(A4h)`/`A0(A5h)`, the
   five events, and the directory format on the disc. Entirely portable if group 1 has put
   the registers behind an accessor, which the reference has already done for us.

Reading them in that order also answers the questions each raises for the one before, the
way the memory card's did: group 1 settles what the events mean, group 2 settles what the
busy word holds, and group 3 settles what a sector contains.

## What this leaves

Settled: the descriptor, the three regions, where the hardware is and how it is reached,
the two chain nodes and their chain, the busy word's idle value, the event class and the
five specs, the A0 slot map, the state block's extent, and the boundary against
`0xBFC0D570`'s block.

Not settled — deliberately, and each is a named group above:

- Every command the driver can issue, and what the twenty-nine deliveries report.
- Which of the two chain nodes is the drive's interrupt and which the DMA's.
- What `+0x40` is, beyond that it parses a path into a static.
- ~~`A0(A1h)` `SystemError`~~. Closed by `48` §1: its table entry is the thunk that calls
  `A0(A1h)`, so it loops. Three other slots do the same.
- The two register tables, and which code the machine depends on.
- The disc's directory format, and whether the reference reads ISO 9660 or something of its
  own.
