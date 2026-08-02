# Analysis: The Controller Pad — the Node, the Port and the Poll

`docs/analysis/52-pad-survey.md` §5's first two steps: the chain node and its handler, then
`InitPad`, `StartPad` and `StopPad`. `B0(15h)` and `B0(16h)` are a separate driver on
separate state and are not read here.

The survey asked what arbitrates between the pad and the memory card, both on chain `2`
and the same port. **Nothing does, because there is only one node** — §1.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4a94 0x4ac8   # the node's setup
tools/romdis.py assets/SCPH-7000.bin $K --range 0x49bc 0x4a94   # its handler and verifier
tools/romdis.py assets/SCPH-7000.bin $K --range 0x43e8 0x4498   # the port reset and delay
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4498 0x49bc   # the poll
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4ac8 0x4c54   # InitPad, StartPad, StopPad
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4c70 0x4d40   # StartCard, StopCard
```

---

## 1. One node, two clients

`0x4A94`, which `InitPad` calls, fills the node at `0x74A8`:

| Offset | Value |
| --- | --- |
| `+0x00` next | `0` |
| `+0x04` handler | `0x49BC` |
| `+0x08` verifier | `0x4A4C` |
| `+0x0C` | `0` |

and **`B0(13h)` `StartPad` and `B0(4Bh)` `StartCard` register that same node.** Line for
line they are the same routine with one difference each:

| | `StartPad` `0x4B90` | `StartCard` `0x4C70` |
| --- | --- | --- |
| `0x43E8` — reset the port (§2) | yes | yes |
| `EnterCriticalSection` | yes | yes |
| `SysDeqIntRP(2, node)` then `SysEnqIntRP(2, node)` | yes | yes |
| `I_STAT = ~0x0001` | **yes** | no |
| `I_MASK \|= 0x0001` | yes | yes |
| `B0(5Bh)`-style flag: `[0x8914] = 1` | yes | yes |
| `ChangeClearRCnt(3, 0)` | yes | yes |
| set the client flag | — | `[0x74BC] = 1` |
| `ExitCriticalSection`, return `1` | yes | yes |

So:

- **The two subsystems do not share a chain; they share a node.** Whichever `Start*` runs
  last leaves exactly one registration, because both deregister first — which also makes
  both of them idempotent, unlike `CDI-3`'s `EnqueueCdIntr`.
- **`StopCard` and `StopPad` both remove that node.** Stopping either one stops the other:
  `B0(14h)` and `B0(4Ch)` are the same three calls, and neither checks whether the other
  client is still running. A program that stops the card stops reading pads.
- The one asymmetry is `StartPad` acknowledging VBLANK on the way in and `StartCard` not.

`SCHED-1` gave the memory card a node of its own. That was right about everything except
the sharing: `psxStartCard` already resets the port (`CARD-7d`), already deregisters first
(`CARD-7`), and already gates its acknowledge on `[0x8914]` (`SCHED-1c`). What it does not
do is leave room in front of itself for the pad.

### 1a. The handler

`0x49BC`, and it is short because everything it does is a flag test:

```
if ([0x74B8] != 0):                 # InitPad's enable flag
    readPad(0)                      # 0x4498, SS3
    readPad(1)
    if ([0x74C4] != 0) B0(16h)()    # 0x61C4 -- the OTHER driver's, called from here
if ([0x8914] != 0):                 # B0(5Bh)'s flag, which both Start* set
    I_STAT = ~0x0001                # acknowledge VBLANK
if ([0x74BC] != 0):                 # StartCard's flag
    0x5000()                        # the memory card's per-frame work
return 0
```

- **Both pads are read every frame, unconditionally and in order.** There is no "which port
  changed" and no way to ask for one.
- **The pad half runs before the acknowledge and the card half after it.** So a frame in
  which the pads take a long time delays the acknowledge, and `SCHED-1c`'s "clearing
  `[0x8914]` leaves VBLANK asserted" applies to the whole node rather than to the card.
- **`B0(16h)` is called from the interrupt**, not by a caller — `[0x74C4]` is a hook that
  `B0(15h)` installs. That inverts the survey's guess: `B0(16h)` is not a query.
- Returning `0` sends the exception walk on to the next node (`SCHED-1b`).

### 1b. The verifier

```
if ((I_MASK & 1) == 0) return 0
if ((I_STAT & 1) == 0) return 0
return 1
```

VBLANK, mask first — the same shape as `CDI-4`'s and as ours.

## 2. The port reset

`0x43E8`, called first by both `Start*` and outside their critical sections:

```
SIO_CTRL = 0x0040                   # reset
SIO_BAUD = 0x0088
SIO_MODE = 0x000D
SIO_CTRL = 0
delay(10)
SIO_CTRL = 0x0002                   # TXEN
delay(10)
SIO_CTRL = 0x2002                   # TXEN, port 2 selected
delay(10)
SIO_CTRL = 0
[0x74C0] = 0
```

This is `CARD-7d`'s routine — the one this project spent four groups not having. **It
touches both ports on the way through**, which is why one reset serves both clients.

`delay(n)` at `0x445C` is two nested countdowns of a stack word, and the value never leaves
the stack; it is a spin, not a timer.

## 3. `readPad(port)` — a polled exchange with an 81-iteration patience

`0x4498`. `$17` is the SIO base, `$16` is `port ? 0x2000 : 0` — the port-select bit — and
two per-port tables are indexed by it:

| Table | Holds |
| --- | --- |
| `0x74C8 + port*4` | the caller's buffer, from `InitPad` |
| `0x74D0 + port*4` | a second pointer, zero unless something set it |

```
buf = [0x74C8 + port*4]
buf[0] = 0xFF                          # assume failure
out = [0x74D0 + port*4]
long = (*out != 0 && out != 0)         # SS3a
SIO_CTRL = sel | 0x0002
discard SIO_DATA
delay(0x28)
SIO_CTRL = sel | 0x1003                # TXEN | DTR | ACKIEN
wait for SIO_STAT & 0x01               # transmitter ready
SIO_DATA = 0x01                        # address the controller
delay(0x14)
SIO_CTRL |= 0x0010                     # acknowledge
I_STAT = ~0x0080                       # and the port's own interrupt, bit 7
wait for SIO_STAT & 0x02               # receiver ready
discard SIO_DATA
delay(0x28)
wait for I_STAT & 0x0080, at most 81 times      # SS3b
SIO_DATA = 0x42                        # "read the buttons"
... acknowledge, wait, receive ...
id = the byte received
buf[1] = id
n = id & 0x0F; if (n == 0) n = 0x10     # half-words to follow
... the same dance for the 0x5A the pad answers, which must match ...
repeat n times:
    send out[i] (or 0/1 -- SS3a), receive one byte into buf[2 + i]
buf[0] = 0
SIO_CTRL = 0
return 0
```

- **`buf[0]` is the whole result a caller gets**: `0` when the exchange completed, `0xFF`
  when anything timed out or the pad did not answer `0x5A`. The function's own return value
  is `0` or `0xFFFF` and nothing reads it — the handler discards it.
- **`buf[1]` is the device's identifier and its low nibble is the length.** `0` means
  sixteen half-words, which is how a device asks for the longest transfer rather than the
  shortest.
- **Every wait for the port's interrupt is bounded at 81 iterations and every wait for a
  status bit is not.** `SIO_STAT`'s ready bits are spun on forever; only `I_STAT` bit 7 has
  a count. A port that never raises its interrupt gives up; a port that never becomes ready
  does not.

### 3a. The outgoing buffer is dereferenced before it is checked

```
out = [0x74D0 + port*4]
b = *out                               # loaded here
if (b != 0 && out != 0) long = -1      # tested here
```

`InitPad` zeroes both slots, so on a machine where nothing has set one the load is from
address `0` — the exception vector — and reads whatever is there. It cannot fault on this
CPU, which is presumably why it survived.

`HEAP-0` says do not reproduce undefined behaviour, so ours tests first. The result is the
same for every input the reference can produce a defined answer for.

### 3b. The 81

`0x51`, and the count is reset before each wait rather than shared across the exchange. So
a pad that acknowledges slowly but consistently is never given up on, and only a single
missing acknowledge ends the poll.

## 4. `InitPad`, and the banner

`0x4AC8`, `InitPad(buf1, size1, buf2, size2)`:

```
printf("%s\n", <banner>)                # A0(3Fh)
[0x74C4] = 0                            # the other driver's hook
[0x74B8] = 0                            # the enable flag, off while this runs
[0x74D0] = [0x74D4] = [0x74E0] = [0x74E4] = 0
[0x74C8] = buf1; [0x74D8] = size1
[0x74CC] = buf2; [0x74DC] = size2
bzero(buf1, size1); bzero(buf2, size2)
0x4A94()                                # fill the node -- SS1
[0x74B8] = 1                            # the enable flag, on
return 1
```

- **The enable flag brackets the whole thing**, so a frame interrupt landing in the middle
  finds the driver disabled and skips the pads.
- **The sizes are recorded and never read** by anything in §3 — `readPad` writes as many
  bytes as the device asks for, up to sixteen half-words, and compares against nothing. A
  buffer smaller than `2 + 32` bytes is overrun and `size1`/`size2` do not stop it.
- The banner is `"%s\n"` applied to a string in ROM data. **`docs/clean-room-policy.md`
  forbids reproducing it**, so the group has a deviation to state: the call happens, the
  text is ours.

`StopPad` `0x4C10` is `EnterCriticalSection`, `ChangeClearRCnt(3, 1)`, `SysDeqIntRP(2,
node)`, `ExitCriticalSection` — and **no return value of its own**, so a caller sees what
the exit syscall left in `$v0`.

## 5. What this leaves

**All four are answered in `docs/analysis/54-pad-second-driver.md`**, noted here in place.

- **`B0(15h)` and `B0(16h)`.** `0x74C4` is the hook that makes the handler call `B0(16h)`
  every frame, and `B0(15h)` at `0x6198` is what installs it. A separate driver on separate
  state (`0x7570`, `0x7571`, `0x7598`), and the next thing to read. — `54` §1, §2.
- **`0x5000`**, the memory card's per-frame work as the reference organises it. Ours is
  `psxCardHandler`, and whether the two agree once the node is shared is the implementation
  question this group opens. — `54` §5: it is `psxCardTick` line for line, so the only
  difference is the node body §1 already describes.
- **`0x74C0`**, cleared by the port reset and by nothing else read here. — `54` §4: it is
  **`B0(50h)` `_new_card`'s flag**, not the pad's, and `CARD-7d` should clear it.
- Which of the two per-port tables `0x74D0`/`0x74E0` is which. `InitPad` zeroes four words
  through one helper and `readPad` reads only `0x74D0 + port*4`; `0x74E0` and `0x74E4` are
  written by `0x4B70` and read by nothing yet read. — `54` §3: `0x74D0 + port*4` is the
  outgoing buffer, `0x74E0 + port*4` is read by nothing, and the helper is unpublished and
  only ever called with zeroes — so §3a's null dereference is what happens on **every**
  `readPad` call the reference can make.
