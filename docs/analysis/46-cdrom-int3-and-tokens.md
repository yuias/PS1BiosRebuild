# Analysis: The CD-ROM's Acknowledge Handler, and the Token Map

Group 2b of `docs/analysis/43-cdrom-survey.md`, first part. `45` established that the busy
word at `0xA0009154` is a token and that the command entry points only ever write eight of
its values. This reads the handler that consumes it — `INT3`, the drive's acknowledge —
and with it the whole token space, which is twice the size.

It closes two of `45`'s open questions: what `0xA000915C` is, and what spec `0x200` means.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc05120 0xbfc05194   # the init's clear
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc05194 0xbfc05558   # INT3
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0593c 0xbfc05a44   # INT1
```

---

## 1. `0xBFC05120` — what the init calls before unmasking

```
cd[Index] = 1
cd[Reg3] = 0x1F
settle()
```

`0x1F` into the **flag** register at index `1`, where `CDI-7`'s `psxCdEnableIrqs` writes the
same value into the **enable** register at `0x1F801802`. So `A0(95h)` clears every pending
cause and then enables every cause, in that order, with `CDI-4a`'s four stores to address
zero between the write and whatever comes next.

Two registers one byte apart, the same constant, opposite meanings. Worth naming carefully
in the specification.

## 2. `INT3` dispatches on the token, and the token space is bigger than `45` saw

`0xBFC05194`. Two values are handled before the switch — `0x10` and `0x11`, which go
straight to `0xBFC05C50` and `0xBFC05D04` — and then one response byte is read from
`cd[Reg1]` and a compiled binary search runs over everything else.

| Token | What `INT3` does |
| --- | --- |
| `0x01` | `0xBFC05DB0` |
| `0x03`, `0x04`, `0x05` | `[0x915C] = 1`, then `DeliverEvent(0xF0000003, 0x20)` |
| `0x07`, `0x08`, `0x09`, `0x12`, `0x15`, `0x16`, `0x1A` | nothing at all |
| `0x0B`, `0x0C` | `0xBFC0615C` |
| `0x0E`, `0x17` | `0xBFC061A0` |
| `0x0F` | `0xBFC05DF4` |
| `0x10` | `0xBFC05C50` — before the switch |
| `0x11` | `0xBFC05D04` — before the switch |
| `0x13` | `0xBFC062CC` |
| `0x14` | `0xBFC063CC` |
| `0x19` | `0xBFC060DC` |
| `0x50` | `0xBFC061D4` |
| `0xE2` | `0xBFC05C18(1)` |
| `0xE6`, `0xF6` | `[0x915C] = 1` and nothing else |
| `0xEB`, `0xFB` | `[0x915C] = 1` and nothing else |
| `0xEE`, `0xFE` | `0xBFC05E58` |
| `0xF2` | `0xBFC05C18(0)` |
| `0xF14` | `0xBFC06288` |
| `0xCCC`, `0xDDD`, `0xFFF` | nothing at all |
| `0xFFFF` | `DeliverEvent(0xF0000003, 0x200)` |

`45` recorded eight token values because the entry points write eight. Twenty-three appear
here, so the rest are written by the state functions as sequences advance — `0xE6`/`0xEB`
and `0xF6`/`0xFB` are two pairs of read states, `0xEE`/`0xFE` two more, and `0x10`, `0x11`,
`0x50`, `0xE2`, `0xF14`, `0xFFF` are steps of sequences this document does not reach.

### 2a. `0x915C` means "acknowledged, so it may be preempted"

`45` recorded that `A0(78h)`'s seek may interrupt a read only when the token is `0xE6` or
`0xEB` **and** `0x915C` is non-zero, and that `A0(7Eh)` clears `0x915C` as it starts one.
This is the writer: `INT3` sets it for exactly the four read tokens, and for commands `3`,
`4` and `5`.

So a read becomes preemptible **when the drive has acknowledged its command** and not
before. The window `A0(7Eh)` opens by clearing the flag is the interval between issuing a
command and the drive answering — the one time the parameter FIFO is not safe to reuse.

### 2b. Spec `0x200` is "an interrupt arrived with nothing running"

The `0xFFFF` case. `45` found seven specs undelivered before each command and only five
opened by the file system, leaving `0x100` and `0x200` unaccounted for; this is `0x200`'s
producer. Nothing in the reference opens an event for it, so it is delivered to whoever
asked — the same shape as the memory card's fifth outcome (`PROTO-9`).

### 2c. Seven tokens dispatch to nothing

`0x07`, `0x08`, `0x09`, `0x12`, `0x15`, `0x16`, `0x1A`, plus `0xCCC`, `0xDDD` and `0xFFF`,
all fall through the switch to the return. For the three large ones that is the point —
`0xCCC` is the init's token and `A0(95h)` polls `0x91C4` rather than waiting for a
delivery, so `INT3` genuinely has nothing to do. For the small ones it means those commands
are acknowledged and never reported, which is a caller's problem and not the driver's.

**`0xCCC` doing nothing here means `A0(95h)`'s completion state is written elsewhere** —
`INT2` or `INT5`, which this document does not reach. The init waits for a value only they
can produce.

## 3. `INT1` — data ready, and a dead test

```
response = cd[Reg1]                       # read first, unconditionally
token = busy
saved = [0x9158]                          # what a seek interrupted (45 §7)
if (token or saved is 0xF6 or 0xFB)  0xBFC05F08()
else if (token or saved is 0xE6 or 0xEB)  0xBFC06010()
else if (token is 3, 4 or 5)              0xBFC06038(response)
else if (token == 0xFFFF)                 DeliverEvent(0xF0000003, 0x200)
else                                      DeliverEvent(0xF0000003, 0x200)
```

- **It routes on the interrupted token as well as the current one.** `0x9158` is the
  one-deep stack `45` §7 records a seek pushing to, so data arriving for a read that a seek
  has preempted still reaches the read's own handler.
- **Two pairs of read tokens, two different handlers.** `0xF6`/`0xFB` and `0xE6`/`0xEB` are
  distinct kinds of read; which is which is not established here.
- **The last two arms are identical.** The `token == 0xFFFF` test selects a block that
  delivers `0x200`, and falling past it delivers `0x200` too. The test is inert — the same
  shape as `DEFI`'s tests that decide nothing, and reproducible at no cost.
- The response byte is read before anything is decided, so a data-ready interrupt always
  consumes one byte of the response FIFO whatever state the driver is in.

## 4. What this leaves

Settled: the init's clear, `INT3` end to end, the twenty-three-value token space, `0x915C`,
spec `0x200`, `INT1`'s routing and its dead test.

Not settled, and the rest of group 2b:

- `INT2` (`0xBFC05558`), `INT5` (`0xBFC057B0`) and `INT4` (`0xBFC05A44`) — and one of the
  first two is what writes `A0(95h)`'s completion state at `0x91C4`.
- The sequence helpers at `0xBFC05C18`-`0xBFC063CC`: twenty-odd routines that turn one
  token into the next command, including the two `INT1` routes and `0xBFC065C0`'s DMA
  start, which `45` §10 already read.
- Which read token pair is which, and what `0x10`, `0x11`, `0x50`, `0xE2`, `0xF14` and
  `0xFFF` are steps of.
- Specs `0x40` and `0x100`, still unaccounted for.
