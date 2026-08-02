# Analysis: The Controller Pad — the Second Driver, and the Three Addresses `53` Left

`docs/analysis/52-pad-survey.md` §5's third step: `B0(15h)` and `B0(16h)`, the later pad
API built on top of `InitPad`/`StartPad`. Plus the three addresses
`docs/analysis/53-pad-driver.md` §5 named and did not read — `0x4B70`'s four words,
`0x74C0`, and `0x5000`.

With this the pad's analysis is complete and the group can be specified.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x609c 0x61c4   # B0(15h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x61c4 0x6370   # B0(16h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4b70 0x4b90   # the four-word helper
tools/romdis.py assets/SCPH-7000.bin $K --range 0x5000 0x51f0   # the card's frame work
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4d3c 0x4d4c   # B0(50h) _new_card
```

The B0 table entries are at ROM `0x103C8` and `0x103CC`, which is kernel `0x8C8`/`0x8CC` —
`(0x8C8 - 0x874) / 4 = 0x15`. The pad code is byte-identical in `SCPH-7502`; only the data
region past `0x8510` differs between the two images. `SCPH-1000` carries both of `B0(15h)`'s
messages, so the driver is not a late addition.

---

## 1. `B0(15h)` — a self-contained init, not a query

`0x609C`, `B0(15h)(type, dest, _, _)`:

```
if (type == 0x10000001):
    printf(<message A>)                     # 0x6AE0, the A0(3Fh) thunk
    return 0
if (type != 0x20000000 && type != 0x20000001):
    printf(<message C>, dest)               # SS1a
    return 0
printf(<message B>)
[0x7570] = [0x7571] = 0xFF                  # and 0x7572..0x7591
[0x7598] = [0x7599] = 0xFF                  # and 0x759A..0x75B9
InitPad(0x7570, 0x22, 0x7598, 0x22)         # B0(12h)
[0x74C4] = dest
StartPad()                                  # B0(13h)
return 2
```

- **It is `InitPad` plus `StartPad` plus a destination**, so a caller that uses it never
  touches `B0(12h)`-`B0(14h)` and never supplies a buffer. The two `0x22`-byte buffers are
  the driver's own, at `0x7570` and `0x7598`.
- **`0x22` is `2 + 32`** — exactly the largest transfer `53` §3 says `readPad` can write.
  The reference's own client sizes its buffers to the bound the sizes it passes do not
  enforce. That is the strongest evidence available that `2 + 32` *is* the bound, and it is
  what the spec's buffer-length deviation should be written against.
- **`[0x74C4] = dest` is in `StartPad`'s branch delay slot**, so the hook is armed before
  the node is registered. The first frame after `StartPad` already calls `B0(16h)`; there is
  no window in which the node runs with a stale destination.
- The third and fourth arguments are stored to the argument save area and never read.
- **The return value is `2`** on the supported path and `0` on both refusals. Nothing in the
  image reads it and there is no evidence for what the `2` counts.

### 1a. The "unknown type" message prints the wrong argument

Message C carries a `%d`. The call sets `$a0` to the format string and **does not set
`$a1`**, which still holds the second argument — so the diagnostic for an unrecognised
*type* prints the *destination pointer*. The type it is complaining about is never shown.

`$a1` is untouched on the path that reaches it: the only writes to it are at `0x6130` and
`0x6180`, both inside the supported branch.

### 1b. The `0xFF` prefill is dead

Both buffers are filled with `0xFF` — 34 bytes each, `[0x7570]`/`[0x7571]` and
`[0x7598]`/`[0x7599]` written singly and the remaining 32 by a two-buffer loop — and then
`InitPad` `bzero`s both of them (`53` §4). Sixty-eight bytes written and immediately
erased.

It is not merely wasted. `0xFF` in `buf[0]` is `readPad`'s "the exchange failed" (`53` §3),
which is what a caller should see before the first frame has run; `0` is "it succeeded".
So the prefill sets the honest value and `InitPad` replaces it with the dishonest one.
`B0(16h)` survives that only because `buf[1]` is then `0` as well, which matches neither
device identifier and sends it to the next port.

The buffers are not contiguous: `0x7592`-`0x7597` is a six-byte hole between them, written
by nothing.

## 2. `B0(16h)` — the per-frame reducer

`0x61C4`, called from the chain node's handler every frame when `[0x74C4]` is set (`53`
§1a), and published as a B0 slot as well:

```
p = [0x74C4]
*(u32*)p = 0xFFFFFFFF                       # SS2c -- no null check
for each port (buf = 0x7570 then 0x7598, half = p+0 then p+2):
    if (buf[0] != 0) continue               # readPad reported failure
    id = buf[1]
    if (id != 0x41 && id != 0x23) continue
    *(u16*)half = (buf[2] << 8) | buf[3]
    if (buf[1] != 0x23) continue            # re-read, not the id above
    *(u16*)half |= 0x07C7                   # SS2b
    if (buf[5] >= 0x11) *(u16*)half &= ~0x0040
    if (buf[6] >= 0x11) *(u16*)half &= ~0x0080
return *(u32*)p
```

- **The destination is one word: port 1's buttons in the low halfword, port 2's in the
  high**, and the return value is that word reloaded. A caller can read either the word it
  supplied or the return value; they are the same bytes.
- **`0xFFFFFFFF` is the starting value**, and buttons are active-low, so a port with
  nothing plugged in reads as "nothing pressed" rather than as an error. **There is no way
  to distinguish an absent pad from an idle one** through this API — `buf[0]`, which does
  distinguish them, is not exposed.
- **The two bytes are assembled big-end first**: `buf[2] << 8 | buf[3]`. That is not a
  byte swap. The pad sends the digital-direction byte first and the face-button byte
  second, and the conventional halfword puts the directions in the high byte, so the shift
  is what makes the result conventional.
- **Only two device identifiers are recognised**, `0x41` and `0x23`. Anything else — an
  analog pad in analog mode among them — leaves that port's halfword at `0xFFFF`, which is
  indistinguishable from "no pad". The driver is not extensible: the set is two `bne`s.
- The second test re-loads `buf[1]` from memory rather than reusing the value it just
  compared. Harmless as called, because `readPad` has already finished for this frame.

### 2a. `0x23` is a device with analog buttons, and the driver digitises two of them

The `0x23` path is the whole reason `B0(16h)` exists rather than the caller reading
`buf[2..3]` itself:

| Step | What it does |
| --- | --- |
| `\|= 0x07C7` | force eight bits to "released" — the buttons this device does not have |
| `buf[5] >= 0x11` | clear bit `0x0040`, one of the face buttons |
| `buf[6] >= 0x11` | clear bit `0x0080`, another |

Its low nibble is `3`, so `readPad` moves three half-words: two button bytes and four more
at `buf[4]`-`buf[7]`. Two of those four are pressure values, and the driver reports each as
a digital press once it passes `0x11`. **The threshold is `0x11` and the comparison is
unsigned**, so seventeen counts as pressed and sixteen does not.

The mask direction is worth being explicit about, because it reads backwards: the buttons
are active-low, so `|= 0x07C7` means *released* and `&= ~0x0040` means *pressed*.

`0x0008` is deliberately not in `0x07C7` — one shoulder button is left alone while its pair
is forced released.

### 2b. What `0x07C7` says about the device

Eight bits forced released: `0x0001`, `0x0002`, `0x0004`, `0x0040`, `0x0080`, `0x0100`,
`0x0200`, `0x0400`. The last two are the stick-click bits, which no device of this era has,
and the two face buttons among them are exactly the two the pressure values then re-derive.
So the sequence is "assume absent, then synthesise" and not "clear, then set".

### 2c. The destination is written before it is checked, and it is never checked

`*(u32*)p = -1` is the second instruction, with no test of `p`. The handler only calls this
when `[0x74C4]` is non-zero, but **`B0(16h)` is a published slot**, and `InitPad` sets
`[0x74C4]` to `0` (`53` §4). So `InitPad(); B0(16h)()` — a legitimate call order for a
program that wants the reducer without the second driver's buffers — **writes `0xFFFFFFFF`
over address `0`, then two half-words over `0x00000000` and `0x00000002`.**

That is the exception vector. It is the same shape as `53` §3a's read through a null
pointer and strictly worse: this one is a write, and it lands on the one page where a write
is fatal rather than merely wrong.

`HEAP-0` splits it the same way `53` §3a is split. The write is undefined behaviour and is
not reproduced; ours returns with the destination untouched. What a caller can observe on
the reference — the returned word — is unaffected, because on the reference the machine
does not survive to observe anything.

## 3. `0x4B70` — which of the two per-port tables is which

`53` §5 asked. Four stores and a `return 1`:

```
0x4B70(a, b, c, d):   [0x74D0] = a;  [0x74E0] = b;  [0x74D4] = c;  [0x74E4] = d
```

So the arguments are **two pairs, one per port** — `(port0_out, port0_x, port1_out,
port1_x)` — while the storage is **two tables indexed by port**, `0x74D0 + port*4` and
`0x74E0 + port*4`.

- `0x74D0`/`0x74D4` is the pair `readPad` reads: the outgoing buffer, the one `53` §3a
  dereferences before testing (`53` §3).
- **`0x74E0`/`0x74E4` is read by nothing in the image.** Written here and zeroed by
  `InitPad`, and that is all. The obvious guess is the outgoing buffer's length — it is the
  second member of a per-port pair whose first member is a pointer — and `readPad` sending
  a fixed count regardless is consistent with it being ignored the same way `size1`/`size2`
  are. A guess, and it stays one.
- **`0x4B70` is not published.** The word `0x00004B70` appears nowhere in the image and its
  only caller is `InitPad`, with `(0, 0, 0, 0)`. So on an unmodified BIOS **both tables are
  always zero**, and `53` §3a's null dereference is not a corner case — it is what happens
  on every `readPad` call the reference can make.

That closes the question and makes the "send `out[i]`" branch of `readPad` dead code as
shipped. Ours implements it anyway; it is reachable by software that pokes the table
directly, which is the same reason the tables are in a fixed place.

## 4. `0x74C0` is `_new_card`'s flag — and `CARD-7d` should have cleared it

`53` §5's second loose end, and it is not the pad's at all.

`B0(50h)` `_new_card` at `0x4D3C` is two instructions: `[0x74C0] = 1`. The memory card's
protocol reads `[0x74C0]` at `0x5328`, `0x55A0`, `0x57CC` and `0x5C88` — the status checks
`docs/spec/32-card-protocol.md` says are skipped while the flag is set — and clears it at
`0x534C`, `0x55D8`, `0x57E8`, `0x5CA4`, `0x5CFC` and in the watchdog at `0x50BC`.

**And the port reset at `0x4450` clears it too.**

`docs/analysis/33-card-request-queue.md` recorded `[0x74C0]` twice — once as "read by
nothing in this group" under `_new_card`, and once, in the port reset, as "written by a
dozen functions in the pad driver's range and is not this group's". Both entries are about
the same word, and the second is wrong: the dozen functions are the card's own protocol
machines, which happen to be laid out after the pad's state block. `docs/spec/29`'s
`CARD-7d` followed the second reading and left the clear out:

> The reference also clears a word at kernel `0x74C0` on the way out. It belongs to the pad
> driver, which this project does not have, so it is recorded and not reproduced.

It does not belong to the pad driver. `src/lib/card.cpp`'s `startPort()` is therefore
missing one line, and the difference is observable: after `_new_card(); StartCard();`, the
reference has forgotten the flag and runs the status checks, and ours skips them.

**This is `DEV-2a`'s family again**, with a twist worth recording — the mistake was not
"we only read the consumers", it was **two half-observations of one address, filed in two
places under two owners, neither cross-checked against the other**. `33` had both halves
and still concluded wrongly, because the two notes were three sections apart and one of
them argued from *where the writers were in the address space*. Adjacency is not ownership.

The fix is one line and belongs to this group, since this group is the one restructuring
`card.cpp`'s node.

## 5. `0x5000` is `psxCardTick`, and the node is the only thing that differs

`53` §5's third loose end, and the answer is that ours already agrees.

```
0x5000():
    UnDeliverEvent(0xF0000011, spec) for spec in {4, 0x8000, 0x100, 0x200, 0x2000}
    if ([0x755A] != 0):  watchdog        # a transfer was in flight at the frame boundary
    else:                schedule        # alternate the channel and take one request
```

Which is `psxCardTick` line for line (`SCHED-2`, `SCHED-4`), including the watchdog's
`[0x74C0] = 0` at `0x50BC` — `g_newCard = 0` in ours — and the reinitialise of the four
port registers on the way out.

**So there is no disagreement to resolve.** The reference's `0x5000` is the card half of
the shared node's body, exactly as `psxCardTick` is the card half of ours. What the two
disagree about is one level up, and `53` §1 already stated it: the reference's node is
`pad; acknowledge; card`, and ours is `acknowledge; card`. The implementation is inserting
the pad half in front of an acknowledge that is already conditional on the right flag.

That settles the question `53` §5 opened as "the implementation question this group opens".

## 6. `InitCard`'s argument is the pad's enable flag

Read while implementing, and it changes who owns what.

`InitCard` at `0x5DA8` ends with `[0x74B8] = pad` — its own argument, stored in the `jr
$ra` delay slot. `[0x74B8]` is `53` §1a's gate on the handler's pad half and `53` §4's flag
that `InitPad` clears on entry and sets on exit.

So **the flag that decides whether the pads are polled has three writers**: `InitPad`'s
bracket, and `InitCard`'s argument. `docs/spec/29`'s `CARD-6` stored that argument as
`psxCardPadFlag` and said the pad group would supply its condition; this is the condition,
and the variable is the pad's rather than the card's.

`InitPad`'s two writes go through two one-instruction helpers at `0x4C54` and `0x4C64`
(set and clear). Neither is published and neither has another caller.

Consequences:

- **`InitCard(1)` turns on pad polling** without `InitPad` having run, so the handler polls
  into whatever the two buffer slots hold — zero on a fresh machine, which is `54` §2c's
  null-pointer write one more time, this time from the *card's* init.
- **`InitPad` overrides it in both directions**, because its bracket assigns rather than
  or-s.

## 7. The poll, in full

`53` §3 sketched `readPad` and left the payload loop as "the same dance". Read completely
while implementing, three things it did not record matter:

### 7a. The payload loop moves a half-word per iteration, and the two halves differ

`n` counts half-words, and each iteration exchanges **two** bytes and decrements `n` once.
The two exchanges are not the same code:

- The **first** waits for the receiver with a guard: while it waits it also watches the
  port's interrupt, and **if the interrupt arrives before the receiver is ready** it drains
  the data register and fails the whole exchange. That is an out-of-sync detector — the
  device acknowledged where a byte was expected.
- The **second** waits for the receiver with no such guard, and is where `n` is decremented.

Every wait for the port's interrupt in the loop is `53` §3b's bounded one; every wait on
the status register is unbounded, in both halves.

### 7b. The outgoing "buffer" sends bits, not bytes

The byte written to the data register is not `out[i]`. It is:

```
send = (out[1 + i] != 0 && out[0] != 0 && out != null) ? 1 : 0
```

`out[0]` is loaded once before the exchange starts — that is `53` §3a's dereference — and
its only effect is to enable or disable the whole stream. Each later byte contributes only
whether it is zero. **So the outgoing buffer is a sequence of flags and the values in it
are never transmitted**, which is worth knowing before naming it a buffer.

### 7c. A failed poll pulses the *other* connector

The failure tail sets `buf[0] = 0xFF` and then selects the connector this call was **not**
using — port `0` failing pulses connector 1 and port `1` failing pulses connector 0 —
waits, and deselects. Then it returns `0xFFFF`, which nothing reads.

It also writes the connector-select bit to `0x74A0` on the way in (`0x4554`). That word is
written by `readPad` and by four places in the card's protocol machines, and **read
nowhere in the image**.

## 8. What this leaves

Settled, and the group is ready to specify: both entry points, the type dispatch, the
button word's layout, the two recognised devices, the analog synthesis, the four-word
helper, `0x74C0`'s owner, and the fact that `0x5000` and `psxCardTick` are the same routine.

Not settled:

- **What `B0(15h)`'s `2` counts.** Nothing reads it.
- **`0x74E0`/`0x74E4`.** Written by one unpublished helper, read by nothing.
- **The six-byte hole at `0x7592`.** Written by nothing; probably alignment padding
  between two 34-byte buffers.
- **`0x74A0`.** Written by the poll and by four places in the card's protocol, read
  nowhere (§7c).
- **Why the outgoing stream is one bit per byte** (§7b). The mechanism is certain; what a
  device does with it is not established here.
- **`0x7594`-`0x7597` and the rest of `B0(15h)`'s state block past `0x75B9`** are not
  touched by either function.
- Whether a device identifier other than `0x41` and `0x23` was ever intended to reach
  `B0(16h)`. The dispatch is two comparisons and there is no table.
