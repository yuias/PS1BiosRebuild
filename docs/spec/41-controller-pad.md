# Specification: The Controller Pad

Derived from [`docs/analysis/52-pad-survey.md`](../analysis/52-pad-survey.md),
[`53-pad-driver.md`](../analysis/53-pad-driver.md) and
[`54-pad-second-driver.md`](../analysis/54-pad-second-driver.md).

`B0(12h)`-`B0(16h)`, the last real driver in the B0 table. It is not a new subsystem: it
shares the controller port, the chain, the frame interrupt **and one chain node** with the
memory card, so most of this specification is about the restructure that sharing forces.

It **corrects `CARD-7d`** (`PAD-3a`) and closes the last of `docs/analysis/53` §5.

## PAD-1: Five slots, and no aliases

| Slot | Name here | What |
| --- | --- | --- |
| `B0(12h)` | `psxInitPad` | record two caller buffers, fill the shared node, enable polling |
| `B0(13h)` | `psxStartPad` | reset the port and register the shared node |
| `B0(14h)` | `psxStopPad` | deregister the shared node |
| `B0(15h)` | `psxSetupPad` | `psxInitPad` + `psxStartPad` over the driver's own buffers |
| `B0(16h)` | `psxUpdatePad` | fold both pads into one word |

No A0 alias publishes any of them, and `B0(11h)` stays on the unimplemented stub.

**`psxSetupPad` and `psxUpdatePad` are a second API over the first three**, not a second
driver: they share the port, the node and the poll, and differ only in owning their buffers
and decoding the result. The reference names them as if they were the pad's `init` and
`read`, which is why `PAD-1`'s names deliberately do not mirror `psxInitPad`.

## PAD-2: One node, two clients — the restructure

There is **one** chain node. `psxInitPad` and `psxInitCard` both fill it with the same four
values, `psxStartPad` and `psxStartCard` both register it on chain `2`, and `psxStopPad`
and `psxStopCard` both remove it.

`SCHED-1` gave the node to the memory card, which was right about everything except who
owns it. **The node is therefore moved out of `src/lib/card.cpp` into its own translation
unit**, `src/lib/port_node.cpp`, and neither driver owns it:

```
psxPortNodeHandler():
    if (pad polling is enabled):                 # psxInitPad's flag
        psxPadTick()                             # PAD-6, both ports
    if (the ChangeClearPad flag is set):         # SCHED-1c, unchanged
        acknowledge VBLANK
    if (the card is started):                    # psxStartCard's flag
        psxCardTick()                            # SCHED-2, unchanged
    return
```

Leaving the node in `card.cpp` and calling into the pad from it would make the card own the
pad's gate, which is backwards; putting it in `pad.cpp` would make the card unusable
without the pad. A third unit that knows about both is the only arrangement in which either
driver can be read on its own.

### PAD-2a: The pad runs before the acknowledge and the card after it

The order is fixed and observable. A frame in which the pads take a long time delays the
VBLANK acknowledge, and `SCHED-1c`'s "clearing the flag leaves VBLANK asserted" is now a
property of the whole node rather than of the card.

### PAD-2b: The verifier is unchanged

VBLANK, mask before status, `SCHED-1a`'s shape. It moves with the node and its behaviour
does not change.

### PAD-2c: Both inits fill the node, with identical values

`psxInitPad` and `psxInitCard` each call the same fill. It is idempotent, so the order they
are called in does not matter and calling only one is enough to make the node registrable.
This is why `psxStartCard` has always been safe without `psxInitPad` — and it is a real
constraint, not an accident: `psxStartPad` registers whatever is in the node, so a node
that no init had filled would put a null verifier on chain `2`.

### PAD-2d: `Start*` and `Stop*` are one routine each, with one difference

```
start(ack_vblank):
    psxStartPort()                       # PAD-3, outside the critical section
    enter critical section
    psxSysDeqIntRP(2, node)              # remove first, so both are idempotent
    psxSysEnqIntRP(2, node)
    if (ack_vblank): acknowledge VBLANK  # psxStartPad only
    unmask VBLANK
    psxChangeClearPad(1)
    psxChangeClearRCnt(3, 0)
    <the caller sets its own client flag>
    exit critical section
    return 1
```

`psxStartPad` passes `1` and `psxStartCard` passes `0`. Everything else about the two is
the same, including `CARD-7`'s deregister-before-register and `CARD-7a`'s taking the frame
acknowledge from the timer node.

`psxStopPad` and `psxStopCard` are `ChangeClearRCnt(3, 1)` and one `SysDeqIntRP`, inside a
critical section.

### PAD-2e: Stopping either subsystem stops the other, and `psxStopPad` does not disable the pad

Two consequences of one node, both reproduced:

- **`psxStopCard` stops pad polling and `psxStopPad` stops the card.** Neither checks
  whether the other client is still running. A program that stops the memory card stops
  reading controllers.
- **`psxStopPad` removes the node but leaves `psxInitPad`'s enable flag set.** Only
  `psxStopCard` clears its own client flag. So after `psxStopPad(); psxStartCard();` the
  pads are polled again, by a driver the caller believes it stopped.

### PAD-2f: `psxStopPad` has no return value

It ends without writing one, so a caller sees whatever the exit-critical-section syscall
left behind. `CHR-5a`'s reasoning applies — an unset register is not an observable result —
so ours returns `0` and the spec records that the reference promises nothing.
`psxStopCard` returns `1` and keeps doing so.

## PAD-3: The port reset is shared, and it belongs to whoever starts first

`CARD-7d`'s routine — reset, baud `0x88`, mode `0x0D`, a select pulse on each connector in
turn with a countdown of ten between the control writes. **It touches both connectors**,
which is why one reset serves both clients, and both `psxStartPad` and `psxStartCard` run
it before entering their critical section.

### PAD-3a: It clears the new-card flag — `CARD-7d` did not

`CARD-7d` recorded the reference's final store as "a word that belongs to the pad driver,
which this project does not have" and left it out. It is not the pad's: it is `CARD-8`'s
`_new_card` flag, the one `PROTO-*`'s status checks are skipped while set
(`docs/analysis/54` §4).

**`psxStartPort` clears the new-card flag.** The difference is observable — after
`psxNewCard(); psxStartCard();` the reference runs the status checks and the uncorrected
version skips them — and the fix belongs here because this group is the one that touches
the routine.

## PAD-4: `psxInitPad(buf1, size1, buf2, size2)`

```
psxInitPad(buf1, size1, buf2, size2):
    psxKernelPrintf("%s\n", <our banner>)        # PAD-4a
    clear the psxUpdatePad destination
    pad polling enabled = 0                      # PAD-4c
    clear both outgoing-buffer slots             # PAD-5
    record buf1/size1 and buf2/size2
    psxBzero(buf1, size1); psxBzero(buf2, size2)
    fill the shared node                         # PAD-2c
    pad polling enabled = 1
    return 1
```

### PAD-4a: The banner is printed and its text is ours

`psxInitPad` is the first driver in the image to announce itself, and the call is
observable behaviour: it goes through `stdout`, so a program with the serial console
installed sees a line appear. **The call is reproduced. The string is not**
(`docs/clean-room-policy.md` rule 3), and this requirement states the substitute rather
than leaving it to the implementation.

The format is `"%s\n"` applied to a pointer, not a literal with a newline in it, because
*that* is what a caller intercepting `printf` observes.

### PAD-4b: The sizes are recorded and never read

Nothing reads `size1` or `size2` — not `psxInitPad` after the `bzero`, and not the poll.
**The poll writes as many bytes as the attached device asks for, up to `2 + 32`**, and
compares against nothing, so a buffer smaller than 34 bytes is overrun.

`HEAP-0` splits this the way `CDF-18a` split its analogue:

- **"The sizes are ignored" is an observable result** — a caller passing `size1 = 4` gets
  four bytes cleared and thirty-four written — and is reproduced.
- **The overrun itself is undefined behaviour** and is not defended against. Ours does not
  clamp, because clamping would change what a correctly-sized caller observes in the one
  case that matters: a device asking for the full sixteen half-words.

`psxSetupPad` sizes its own buffers at exactly `0x22`, which is the reference's own client
observing the bound its arguments do not enforce (`docs/analysis/54` §1). That is the
evidence this requirement rests on.

### PAD-4c: The enable flag brackets the whole function

Cleared on entry and set on exit, so a frame interrupt landing in the middle finds the
driver disabled and skips the pad half. Without it the handler would poll into buffers
that are half-recorded.

It is also the flag `PAD-2e` says `psxStopPad` does not clear.

### PAD-4d: `psxInitCard`'s argument is that same flag — `CARD-6` deferred it here

`psxInitCard(pad)` ends by storing its argument into the pad's enable flag
(`docs/analysis/54` §6). `CARD-6` kept it as a card-side variable and said the pad group
would supply its condition; **the variable is the pad's**, and `psxInitCard` writes it
rather than owning it.

So **`psxInitCard(1)` turns on pad polling** with no buffers recorded, which is `PAD-6c`'s
null pointer reached from the card's init. `psxInitPad` overrides it in both directions,
because its bracket assigns rather than or-s.

`psxCardPadFlag` is removed; `psxPadEnabled` replaces it.

## PAD-5: The two outgoing-buffer slots, and the pair nothing reads

The poll takes an optional per-port **outgoing** buffer — the bytes to send while the pad's
answer is shifted in. `psxInitPad` clears both slots and **nothing in the image ever sets
them**: the only writer is an unpublished four-store helper whose only caller is
`psxInitPad`, with zeroes (`docs/analysis/54` §3).

- The outgoing-buffer slots exist and the poll reads them, so software that reaches them
  works. Ours are ordinary driver state and not at any fixed address; the reference's
  positions are not part of the ABI (`project-state` §3).
- **The reference's second per-port pair is not implemented.** It is written by the same
  helper and read by nothing anywhere in the image. Recording a value no code path can
  observe would be inventing state, so ours has none, and `docs/analysis/54` §6 keeps the
  question open.

## PAD-6: `psxPadTick` — both ports, every frame, in order

```
psxPadTick():
    pollPort(0)
    pollPort(1)
    if (a psxUpdatePad destination is registered):
        psxUpdatePad()                     # PAD-8, called FROM the interrupt
```

There is no "which port changed" and no way to ask for one port. Both are polled
unconditionally.

**`psxUpdatePad` is called from the interrupt**, not by the caller. The destination pointer
is both the hook and the output, so registering one is what turns the call on.

### PAD-6a: `pollPort(port)` — a polled exchange

```
pollPort(port):
    buf = the caller's buffer for this port
    buf[0] = 0xFF                          # assume failure
    out = the outgoing buffer for this port # PAD-5, PAD-6c
    select = port ? 0x2000 : 0
    control = select | 0x0002; discard the data register; settle
    control = select | 0x1003              # TXEN | DTR | ACKIEN
    send 0x01, acknowledge, wait for the port's interrupt, receive
    id = the next byte;  buf[1] = id
    n = id & 0x0F;  if (n == 0) n = 0x10   # half-words to follow
    the device must answer 0x5A;  otherwise give up with buf[0] still 0xFF
    repeat n times: send the outgoing byte, receive one byte into buf[2 + i]
    buf[0] = 0
    control = 0
```

- **`buf[0]` is the whole result a caller gets**: `0` when the exchange completed, `0xFF`
  when anything timed out or the device did not answer. The function's own return value is
  discarded by the handler and is not reproduced as anything a caller can see.
- **`buf[1]` is the device identifier and its low nibble is the transfer length**, where
  `0` means sixteen half-words — a device asks for the longest transfer by asking for none.
- The port is left deselected.

### PAD-6d: The payload is half-words, and the two halves of one are not the same

`n` counts half-words and each iteration exchanges **two** bytes, decrementing `n` once.
The first of the two watches the port's interrupt while it waits for the receiver, and
**fails the whole exchange if the interrupt arrives before a byte does** — the device
acknowledged where data was expected. The second has no such guard.

Reproduced as written. The asymmetry is not obviously deliberate, but it decides which
kinds of desynchronisation are caught, which is an observable result.

### PAD-6e: The outgoing stream is one bit per byte

The byte sent during the payload is not the outgoing buffer's byte. It is
`(out[1 + i] != 0 && out[0] != 0) ? 1 : 0` — `out[0]` gates the whole stream and every
later byte contributes only whether it is zero (`docs/analysis/54` §7b). **The values in
the outgoing buffer are never transmitted.**

`PAD-5` calls it a buffer because the reference's helper treats it as one; what travels is
a sequence of flags.

### PAD-6f: A failed poll pulses the other connector

The failure tail writes `0xFF` into `buf[0]`, then selects the connector this call was
**not** using — port `0` failing pulses connector 1, and port `1` failing pulses
connector 0 — waits, and deselects. Reproduced; it is a write to a hardware register and
therefore observable, whatever it is for.

The connector-select bit the reference also stores to a kernel word on the way in is read
by nothing anywhere in the image, and is not reproduced.

### PAD-6b: Eighty-one iterations for the interrupt, and no bound at all on the status

Every wait for the port's interrupt is bounded at 81 iterations; **every wait on the status
register is unbounded.** A device that never raises its interrupt is given up on; a port
that never reports its transmitter or receiver ready spins forever, inside the VBLANK
handler.

The count is reset before each wait rather than shared across the exchange, so a device
that acknowledges slowly but consistently is never abandoned — only a single missing
acknowledge ends the poll.

Both are reproduced. The unbounded waits are the reference's behaviour on hardware that
always becomes ready, and inventing a bound would change what a caller observes on hardware
that does.

### PAD-6c: The outgoing buffer is tested before it is dereferenced. Deviation.

The reference loads the first byte of the outgoing buffer one instruction **before** it
tests the pointer for null, so on an unmodified machine — where `PAD-5` says the pointer is
always null — every poll reads through address `0`. It cannot fault on this CPU, which is
presumably why it survived.

`HEAP-0`: undefined behaviour, not an observable result. **Ours tests first.** For every
input the reference can produce a defined answer for, the two agree.

## PAD-7: `psxSetupPad(type, dest)`

```
psxSetupPad(type, dest):
    if (type == 0x10000001):
        psxKernelPrintf(<our "this type is not supported" message>)
        return 0
    if (type != 0x20000000 && type != 0x20000001):
        psxKernelPrintf(<our "unknown type (%d)" message>, dest)     # PAD-7a
        return 0
    psxKernelPrintf(<our "this type is supported" message>)
    psxInitPad(pad0, 0x22, pad1, 0x22)      # its own buffers
    register dest as the psxUpdatePad destination
    psxStartPad()
    return 2
```

- **Three constants and nothing else.** `0x10000000` is *not* accepted; only
  `0x10000001` reaches the first message.
- **The third and fourth arguments are not read.** The reference saves them to its argument
  area and never loads them back.
- **The buffers are `0x22` = `2 + 32` bytes**, which is `PAD-4b`'s bound.
- The destination is registered **before** `psxStartPad`, so the first frame after the node
  is registered already has somewhere to write. There is no window in which the handler
  runs against a stale destination.
- **The return value is `2` on success and `0` on both refusals.** Nothing in the image
  reads it and there is no evidence for what the `2` counts; it is reproduced as a
  constant.

### PAD-7a: The "unknown type" message prints the second argument

The reference sets up the format string and **does not set the second printf argument**,
which still holds `dest`. So the diagnostic for an unrecognised *type* prints the
*destination pointer*, and the type it is refusing is never shown.

`HEAP-0`: which value is printed is an observable result, so it is reproduced. Our message
text is ours (`PAD-4a`'s rule), but it keeps a single `%d` and it is passed `dest`.

### PAD-7b: The `0xFF` prefill is not reproduced

The reference fills both of its buffers with `0xFF` — 34 bytes each — immediately before
calling `psxInitPad`, which `bzero`s exactly those 68 bytes. The prefill is dead, and it is
dead in the direction that matters: `0xFF` in `buf[0]` means "the exchange failed", which is
the honest value before the first frame has run, and the `bzero` replaces it with `0`,
which means "it succeeded".

Nothing can observe the difference, so `HEAP-0` says do not write it. Ours does not, and
the resulting state — both buffers zero — is the reference's.

## PAD-8: `psxUpdatePad` — the fold

```
psxUpdatePad():
    p = the registered destination
    if (p == 0) return 0                              # PAD-8a. Deviation.
    p[0..3] = 0xFF                                    # both halves "nothing pressed"
    for each port, writing the low halfword then the high:
        if (buf[0] != 0) continue                     # the poll failed
        if (buf[1] != 0x41 && buf[1] != 0x23) continue
        half = (buf[2] << 8) | buf[3]
        if (buf[1] == 0x23):                          # PAD-8b
            half |= 0x07C7
            if (buf[5] >= 0x11) half &= ~0x0040
            if (buf[6] >= 0x11) half &= ~0x0080
        store half
    return the destination word
```

- **The destination is one word**: port 1's buttons in the low half, port 2's in the high.
  The return value is that word read back, so a caller may use either.
- **`0xFFFFFFFF` is the starting value.** Buttons are active-low, so a port with nothing
  attached reads as "nothing pressed" rather than as an error. **There is no way to tell an
  absent pad from an idle one** through this entry point — `buf[0]`, which does tell them
  apart, is not exposed and the poll's buffers belong to `psxSetupPad`.
- **The two bytes are assembled high byte first.** This is not a byte swap: the device
  sends the direction byte first and the face-button byte second, and the conventional
  halfword puts the directions in the high byte.
- **Exactly two device identifiers are recognised.** Anything else leaves that port's
  halfword at `0xFFFF`, indistinguishable from "nothing attached". The set is two
  comparisons and no table, and it is reproduced as two comparisons.

### PAD-8a: A null destination returns instead of writing to address `0`. Deviation.

The reference writes the destination word as its **second instruction**, with no test.
`psxPadTick` only calls it when a destination is registered, but `B0(16h)` is a published
slot: after a bare `psxInitPad`, which clears the destination, a direct call writes
`0xFFFFFFFF` and then two half-words **over address `0`** — the exception vector.

`HEAP-0`, the same split as `PAD-6c` and one step worse, because this one is a store. Ours
returns `0` with nothing written. The only thing a caller could observe on the reference is
the returned word, and on the reference nothing survives to observe it.

### PAD-8b: `0x23` is a device with analog buttons, and two of them are digitised

The `0x23` path is the reason this entry point exists rather than the caller reading the
buffer itself. Its identifier's low nibble is `3`, so the poll moves three half-words: two
button bytes and four more, of which two are pressure values.

| Step | Effect |
| --- | --- |
| `\|= 0x07C7` | eight bits forced to **released** — the buttons this device does not have |
| `buf[5] >= 0x11` | clear `0x0040`: report that face button **pressed** |
| `buf[6] >= 0x11` | clear `0x0080`: the same for the other |

**The polarity reads backwards and is correct**: buttons are active-low, so setting a bit
means released and clearing it means pressed. The threshold is `0x11` and the comparison is
unsigned, so seventeen counts as pressed and sixteen does not. One shoulder bit is
deliberately outside the mask while its pair is inside.

The bits are reproduced as the single constant `0x07C7` rather than as named buttons: what
is established is which bits, not what every one of them is called.

## PAD-9: Target-only in one call

The decisions — the flags, the buffers, the transfer length, the fold, the thresholds — are
portable and `tests/` builds them. The SIO registers, `I_STAT` and `I_MASK` are not.

**`CARD-9`'s shim already exports every register accessor the pad needs**, because it is
the same port and the same two interrupt registers. They keep their `psxCard…` names:
renaming ten symbols across three files would be churn, and a comment at the pad's use of
them says why a card-named accessor is driving a controller. The naming is a debt this
specification records rather than pays.

What is left is one call. **`bzero` is `A0(28h)` and therefore ROM-resident** (`SYS-10`),
and `psxInitPad` is kernel-resident, so `SYS-11` applies and the call has to cross through
the A0 vector rather than jumping at the address. That is one function, and it gets its
own shim — which is also what the reference does, so a program that has replaced `A0(28h)`
sees its own routine clear the pad buffers.

`psxKernelPrintf` is `PRN-11a`'s tail jump, already available to kernel-resident code.

## PAD-10: What verifies it

- **`tests/`** covers everything but the registers: the node's three gates and their order,
  both inits filling it identically, `PAD-2e`'s two consequences, the poll driven against a
  fake port, `PAD-4b`'s ignored sizes, `PAD-6c`'s and `PAD-8a`'s two null cases,
  `psxSetupPad`'s dispatch including `PAD-7a`'s argument, and every branch of the fold —
  both identifiers, the analog synthesis, and the threshold's two sides.
- **`checkimage.py`** pins `B0(12h)`-`B0(16h)` (`PAD-1`) and keeps `B0(11h)` on the stub.
- **The self-test** (step 19, POST `0xF5`) runs `psxInitPad` and `psxStartPad`, then spins
  until the buffer stops being zero — either a device answered, or the poll timed out and
  wrote `0xFF`. Both prove the pad half of the node ran on a CPU, against the emulator's
  own controller port, which is the port `CARD-7d` already proved is real. The node, the
  chain registration and the acknowledge are step 15's and already proven; what is new is
  the poll.

## Requirements summary

| ID | Requirement |
| --- | --- |
| PAD-1 | Five `B0` slots, no aliases, `B0(11h)` stays a stub. |
| PAD-2 | One chain node, shared, moved into its own translation unit. |
| PAD-2a | Pad before the acknowledge, card after it. |
| PAD-2b | The verifier is `SCHED-1a`, unchanged. |
| PAD-2c | Both inits fill the node identically. |
| PAD-2d | `Start*`/`Stop*` are one routine each, differing by the VBLANK acknowledge. |
| PAD-2e | Stopping either stops the other; `psxStopPad` leaves the pad enabled. |
| PAD-2f | `psxStopPad` has no return value of its own. |
| PAD-3 | The port reset is shared and runs before the critical section. |
| PAD-3a | It clears the new-card flag. Corrects `CARD-7d`. |
| PAD-4 | `psxInitPad` records two buffers and enables polling. |
| PAD-4a | The banner call is reproduced; its text is ours. |
| PAD-4b | The sizes are recorded and never read; the write bound is `2 + 32`. |
| PAD-4c | The enable flag brackets the whole function. |
| PAD-4d | `psxInitCard`'s argument is that flag. `CARD-6` deferred it here. |
| PAD-5 | The outgoing-buffer slots exist; the pair nothing reads does not. |
| PAD-6 | Both ports are polled every frame, in order. |
| PAD-6a | The exchange, and what the two result bytes mean. |
| PAD-6b | 81 iterations for the interrupt; no bound on the status register. |
| PAD-6c | The outgoing pointer is tested before use. Deviation. |
| PAD-6d | The payload moves half-words; the first byte of each has an out-of-sync guard. |
| PAD-6e | The outgoing stream is one bit per byte; its values are never sent. |
| PAD-6f | A failed poll pulses the other connector. |
| PAD-7 | `psxSetupPad` is init + start over its own `0x22`-byte buffers. |
| PAD-7a | The "unknown type" diagnostic prints the second argument. |
| PAD-7b | The `0xFF` prefill is dead and is not written. |
| PAD-8 | `psxUpdatePad` folds both pads into one word. |
| PAD-8a | A null destination returns rather than writing to address `0`. Deviation. |
| PAD-8b | The `0x23` device's two analog buttons are digitised at `0x11`. |
| PAD-9 | `CARD-9`'s shim is reused for the registers; `bzero` crosses through the A0 vector. |
| PAD-10 | What `tests/`, `checkimage` and the self-test each cover. |
