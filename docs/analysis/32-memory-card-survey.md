# Analysis: The Memory Card Subsystem — Survey

`A0(97h)` and everything behind it. A survey rather than a group's analysis: the
subsystem is about `0x2000` bytes across ROM and the kernel, which is more than every
device group so far put together, and specifying it in one pass would mean guessing at
parts of it.

What this establishes: the boundaries, the shared state, and which pieces depend on which
— enough to split the work honestly and to know what each piece has to answer.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0c1fc 0xbfc0c220   # A0(97h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4c70 0x4d3c        # B0(4Bh), B0(4Ch)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5da8 0x5e30        # B0(4Ah)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5e30 0x6070        # B0(58h), 4Fh, 4Eh, 4Dh, 5Ch
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5688 0x5760        # the read state machine
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4a94 0x4ac8        # the chain node's fields
```

## `A0(97h)` and the descriptor

Four instructions, the same shape as `A0(98h)` and `A0(99h)`: `AddDevice(0xBFC0E3E4)`
through the `B0(47h)` thunk at `0xBFC0D9F0`.

| Field | Value |
| --- | --- |
| `name` | `"bu"` |
| `flags` | `0x14` |
| `block_size` | `0x80` |
| `description` | `"MEMORY CARD"` |
| `init` `+0x10` | the shared do-nothing stub |
| `open` `+0x14` | `0xBFC0996C` |
| `transfer` `+0x18` | the stub |
| `close` `+0x1C` | `0xBFC09CDC` |
| `ioctl` `+0x20` | the stub |
| `read` `+0x24` | `0xBFC09D3C` |
| `write` `+0x28` | `0xBFC0A080` |
| `+0x2C`-`+0x44` | `0xBFC0A8BC`, `0xBFC0AD08`, `0xBFC0A5E4`, `0xBFC0A4B4`, `0xBFC0B0D0`, `0xBFC0C1F4`, `0xBFC0AB60` |
| `deinit` `+0x48` | `0xBFC0994C` |
| `+0x4C` | `0xBFC0C1F4` |

Three things fall out immediately.

- **`0x14` is `block | direct`.** This is the first device to set either. `FILE-8`'s direct
  path applies, so `read` and `write` take `(fcb, buffer, length)` and own the position
  themselves — `transfer` is the stub and is never reached. And `block_size` is `0x80`, so
  `FILE-8b` divides the caller's length into blocks and `FILE-8`'s boundary check rejects a
  position that is not a multiple of `0x80`.
- **It is the first device to populate the directory API.** `FILE-14` recorded `+0x2C`
  through `+0x44` as reserved and reached by nothing; seven of them are filled here.
  `0xBFC0C1F4` appears twice, at `+0x40` and `+0x4C`, which is the reference's way of
  saying "not this one" for a device that has the rest.
- **A name a filename cannot reach.** `"bu"` ends in `u`, which is not a hex digit, so
  `FILE-4b`'s trailing-hex rule leaves the name alone — `"bu00:"` resolves to device
  `"bu"`, unit `0`. Contrast `"cd"`, which `docs/analysis/25` noted could not be opened at
  all because `d` *is* a hex digit.

## The two halves

The ROM half is the file system: a directory format, a block allocator, and the seven
directory calls. The kernel half is the transport: it moves `0x80`-byte sectors over the
controller port and knows nothing about files.

They meet at three kernel functions, and only those three.

| Slot | Address | Name | What it does |
| --- | --- | --- | --- |
| `B0(4Ah)` | `0x5DA8` | `InitCard` | fills the chain node, marks both channels present, installs the two callbacks |
| `B0(4Bh)` | `0x4C70` | `StartCard` | registers the chain node, unmasks VBLANK, takes over its acknowledge |
| `B0(4Ch)` | `0x4CF4` | `StopCard` | the mirror |
| `B0(4Dh)` | `0x5FB8` | `_card_info` | request: identify the card in this port |
| `B0(4Eh)` | `0x5F04` | `_card_write` | request: one sector out |
| `B0(4Fh)` | `0x5E50` | `_card_read` | request: one sector in |
| `B0(50h)` | `0x4D3C` | `_new_card` | — |
| `B0(58h)` | `0x5E30` | — | returns the stored `port` of the channel `0x751c` names |
| `B0(5Ch)` | `0x605C` | — | returns a channel's state byte |

## The shared state

A block of kernel variables, indexed by channel. `port >> 4` is the channel — arithmetic,
so `port` is signed and the shift rounds toward zero — and `port & 0xF` is the card within
it.

| Address | Indexed | Contents |
| --- | --- | --- |
| `0x7500` | by channel | the `port` of the request |
| `0x7508` | by channel | the sector. Stored as a word, read back as a **halfword** |
| `0x7550` | by channel | the caller's buffer |
| `0x7528` | by channel | the state machine to run for this request |
| `0x7568` | by channel, **bytes** | the channel's state — see below |
| `0x7514` | — | the running state machine's step |
| `0x7264` | — | the channel currently being serviced |
| `0x751c` | — | the channel `B0(58h)` reports on |
| `0x74A8`-`0x74B4` | — | the exception chain node, `{next, handler, verifier}` plus one |
| `0x7258` | — | `0x1F801040`, initialised data |
| `0x725C` | — | `0x1F801070`, initialised data |

`0x7568`'s bits, from the three request calls and `InitCard`:

| Bit | Meaning |
| --- | --- |
| `0x01` | the channel exists — `InitCard` sets it on both, and every request tests it |
| `0x02` | a read is pending |
| `0x04` | a write is pending |
| `0x08` | an info request is pending |

The request bits are **assigned, not or-ed**: each call stores its own bit as the whole
byte, which clears `0x01` as a side effect. Whether that matters depends on what the state
machine does with the byte afterwards, and that is not established here.

## The three request calls are one function

`_card_read`, `_card_write` and `_card_info` differ in four constants and nothing else:

```
_card_read(port, sector, buffer):
    chan = port / 16
    if (!(state[chan] & 0x01)) return 0
    if (sector < 0 || sector > 0x400) return 0          # info omits this test
    step = 0
    0x74A4 = 0
    port_of[chan]   = port
    buffer_of[chan] = buffer                            # info stores 0
    machine_of[chan] = 0x5688                           # write 0x51F4, info 0x5B64
    sector_of[chan] = sector                            # info stores 0
    state[chan] = 0x02                                  # write 0x04, info 0x08
    return 1
```

- **They only queue.** Nothing is transferred by the time they return, and the `1` means
  "accepted", not "done". What reports completion is an event, and which event is not
  established here.
- **The bound is `0x400` inclusive**, so sector `0x400` is accepted — one past the last
  sector of a `0x400`-sector card, if that is what the geometry is. Recorded, not judged;
  `0x400 * 0x80` is 128 KiB, which is the card's size, so this looks like an off-by-one in
  the reference. It needs the state machine to confirm.
- **`_card_info` skips the range check** because it has no sector.

## The transport

The state machines drive the controller port directly.

| Register | Use |
| --- | --- |
| `0x1F801040` | data, byte reads and byte writes |
| `0x1F80104A` | control, halfword writes |

The read machine's first step writes control `0x1003`, or `0x3003` on channel 1 — the
`0x2000` bit is the second connector — reads and discards one data byte, then writes
`0x81 + (port & 0xF)`. `0x81` is the memory card's device select, where a controller
would be `0x01`.

Each machine is a **jump table indexed by a step counter**, dispatched from
`0x7514 - 1` with a bound of 13 entries for the read; the table is at `0x6C98`. So one
SIO interrupt advances one step, and the whole transfer is 13 interrupts.

`StartCard` also does something the transport does not obviously need:

```
SysDeqIntRP(2, node)          # first, so a second StartCard is idempotent
SysEnqIntRP(2, node)
I_MASK |= 0x01                # VBLANK
ChangeClearPad(1)             # B0(5Bh)
ChangeClearRCnt(3, 0)         # VBLANK: stop the timer node acknowledging it
```

`RCNT-1` already implements that last call. Its effect here is that the card's own chain
node becomes responsible for the VBLANK acknowledge, which is `DEFI`'s mechanism used for
a purpose no group so far has had. Why a card driver wants a VBLANK tick is an
**inference** — a timeout, most likely — and is not established.

## How this splits

Four groups, in dependency order. Each is comparable in size to the serial console.

1. **The card request queue and lifecycle.** `B0(4Ah)`-`B0(4Ch)`, `B0(4Dh)`-`B0(4Fh)`,
   `B0(58h)`, `B0(5Ch)`, and the state block above. Almost all portable: the only target
   parts are `I_MASK` and the chain registration, both of which this project already has.
   It cannot transfer anything on its own — exactly the position `docs/spec/26` was in
   before the serial console existed.
2. **The transport.** The three state machines, the two callbacks `InitCard` installs at
   `0x7544`/`0x7548`, and the completion events. This is where the controller port,
   the interrupt wiring and the timeouts live.
3. **The `"bu"` file system.** `open`, `close`, `read`, `write` in ROM, and whatever
   directory format they share.
4. **The directory API.** The seven entry points at `+0x2C`-`+0x44`.

Reading them in that order also answers the questions each raises for the one before:
group 2 settles what the state byte and the `0x400` bound mean, and group 3 settles what
the sectors contain.

## What this leaves

Settled: the descriptor, the slot map, the variable block, the request calls end to end,
and the lifecycle's interaction with the interrupt system.

Not settled — deliberately, and each is a named group above:

- Everything the state machines do, including which event reports completion.
- Whether assigning the request bit over `0x01` is meaningful or incidental.
- The `0x400` bound.
- `B0(50h)` `_new_card` and `B0(5Dh)`, both unread.
- ~~What `0x43E8` is.~~ Closed by `33`: the controller port's start -- reset, baud,
  mode and a select pulse per connector, and the only thing that configures the port at
  all. What `0x74BC` is, also touched by `StartCard`, is still open.
- The card's on-disk format, and every ROM-side entry point.
