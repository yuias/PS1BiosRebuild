# Analysis: The CD-ROM's State Functions, and What the Tokens Are Steps Of

The rest of group 2b of `docs/analysis/43-cdrom-survey.md`. `46` read `INT3` and `INT1` and
left three handlers and twenty-odd sequence helpers unread. This reads all of them, which
completes the driver: every instruction from `0xBFC04850` to `0xBFC06680` has now been
disassembled, and `0xBFC06680` — where `43` put the region's end — turns out to be the
first function past it (§8).

It answers the question `45` and `46` both ended on — **who writes `A0(95h)`'s completion
state** — and closes spec `0x40`, the two read-token pairs, and what `0x10`, `0x11`, `0x50`,
`0x13`, `0x14`, `0xF14` and `0xFFF` are steps of.

It also establishes something neither could see: **most of the token map cannot be reached
from this ROM at all.**

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc05558 0xbfc057b0   # INT2
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc057b0 0xbfc0593c   # INT5
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc05a44 0xbfc05c18   # INT4
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc05c18 0xbfc064d8   # the sequence helpers
```

---

## 1. The state block, as far as this group settles it

Every address below is `0xA000` + the offset. `45` named the first six; the rest are this
document's.

| Address | Contents | Written by |
| --- | --- | --- |
| `0x9154` | the busy token | everything |
| `0x9158` | the token a seek interrupted, `0xFFFF` for none | `A0(78h)`, the pops in §5e |
| `0x915C` | "acknowledged, so preemptible" (`46` §2a) | `INT3` |
| `0x9164` | `GetStat`'s one-byte destination | `A0(7Ch)` |
| `0x9168` | token `0x0F`'s destination | **nothing** |
| `0x9174` | token `0x19`'s destination | **nothing** |
| `0x917C` | sectors whose DMA has been *started* | `A0(7Eh)`, `INT1` |
| `0x9180` | sectors whose DMA has *finished* (`CDI-5`) | `A0(7Eh)`, the DMA verifier |
| `0x9188` | the destination of the next sector | `A0(7Eh)`, `INT1` |
| `0x918C` | the destination of the sector in flight | `INT1` — and **read by nothing** |
| `0x9190` | the mode word | `A0(7Eh)`, `A0(81h)` |
| `0x9198` | words per sector | `A0(7Eh)` |
| `0x91A0` | tokens `0x10`/`0x11`'s destination | **nothing** |
| `0x91A4` | the TOC buffer, three bytes per track | **nothing** |
| `0x91AC` | token `0x1A`'s destination on `INT2` | **nothing** |
| `0x91B0` | token `0x1A`'s destination on `INT5` | **nothing** |
| `0x91B4`, `0x91B5` | `A0(94h)`'s error pair | `INT5`, unconditionally |
| `0x91B6`, `0x91B7` | first and last track number, binary | token `0x13` |
| `0x91B8` | the TOC walk's track cursor | tokens `0x13`, `0x14` |
| `0x91C4` | the init's completion state | `INT2` writes `1`, `INT5` writes `2` |
| `0x91C8` | the re-init has already been tried once | `INT5`, `INT2` |
| `0xB930`-`0xB937` | tokens `0x03`/`0x04`/`0x05`'s report buffer | `INT1` |

Two of those rows are the point of §6: **six destination pointers are dereferenced by the
handlers and stored to by nothing in the image.** `0x918C` is the mirror image — stored to
and read by nothing.

`0x9180` and `0x917C` are the same count kept twice, and `45` §6's guess that `0x917C` is
"the original, read back by nothing" is wrong. One counts sectors out, the other counts
them in; §5b is where they diverge.

## 2. `INT2` — the drive reports a command complete

`0xBFC05558`. One response byte is read and discarded before anything is decided, the same
way `INT1` reads one (`46` §3), and then `0x12` is tested before the compiled binary search
over everything else.

| Token | What `INT2` does |
| --- | --- |
| `0x12` | `0xBFC06218` — starts the TOC walk (§5d) |
| `0x08`, `0x09`, `0x15`, `0x16` | clear `0x9158` if it holds `0xE6`, `0xEB`, `3`, `4` or `5`; idle; deliver `0x20` |
| `0x1A` | copy four response bytes to `[0x91AC]`; idle; deliver `0x20` |
| `0xCCC` | **`[0x91C4] = 1`**; idle; deliver nothing |
| `0xDDD` | `[0x91C8] = 0`; idle; deliver `0x8000` |
| `0xFFF` | idle; deliver `0x20` |
| `0xFFFF` | deliver `0x200`, and leave the token alone |
| anything else | idle; deliver `0x20` |

- **`0xCCC` is `A0(95h)`'s answer.** The init's thirty-thousand-iteration poll ends when
  this handler runs, and it is the only success path. `46` §2c predicted the writer was
  here or in `INT5`; it is in both, one value each.
- **The init reports by variable and not by event.** Every other arm delivers something;
  this one writes `0x91C4` and returns. Consistent with `A0(95h)` polling rather than
  waiting, and it means an init started while somebody is watching class `0xF0000003`
  produces no event at all.
- **`0xDDD` succeeding is reported as `0x8000`.** `0x8000` is the spec every failure path in
  this document uses, and a completed re-init uses it too — so a client that reads `0x8000`
  as "the last command failed" is right about how it got here and wrong about what just
  happened. §3 is where `0xDDD` comes from.
- The `0x08`/`0x09`/`0x15`/`0x16` arm is the only one that touches the interrupted-token
  slot, and it clears rather than restores it: a `Stop`, `Pause` or seek that completes
  while a read is remembered at `0x9158` **discards the read** instead of resuming it. The
  pops in §5e do the opposite.

## 3. `INT5` — the error, and a re-init that is allowed to happen once

`0xBFC057B0`. Two response bytes go to `A0(94h)`'s pair before the dispatch, so **`A0(94h)`
reports the last error and not the last command** — the pair is written on every error
whatever was running.

```
[0x91B4] = cd[Reg1]; [0x91B5] = cd[Reg1]

if (busy == 0x1A):
    dest = [0x91B0]
    dest[0] = [0x91B4]; dest[1] = [0x91B5]
    for i in 2..3: dest[i] = cd[Reg1]
    [0x9158] = 0xFFFF; busy = 0xFFFF
    DeliverEvent(0xF0000003, 0x8000)

else if (busy == 0xCCC):
    [0x91C4] = 2                       # and the token is left at 0xCCC
    return

else if ([0x91C8] != 0):               # already retried
    [0x91C8] = 0
    [0x9158] = 0xFFFF; busy = 0xFFFF
    DeliverEvent(0xF0000003, 0x8000)

else:                                  # first error: reset the drive
    [0x91C8] = 1
    [0x9158] = 0xFFFF
    cd[Index] = 0
    cd[Reg1] = 0x0A                    # Init
    busy = 0xDDD
```

- **A failed init wedges the driver.** The `0xCCC` arm writes the completion state and
  leaves the busy token at `0xCCC`, so `A0(95h)` returns `0` and every entry point's
  `busy != 0xFFFF` guard refuses forever afterwards. Nothing in the image clears it. The
  only recovery is a second `A0(95h)`, which is refused by the same guard — so the
  reference's init cannot fail and be retried.
- **Every other error re-inits the drive**, once. The flag at `0x91C8` is set on the way in
  and cleared either by the re-init completing (§2's `0xDDD`) or by a second error giving
  up. So the driver absorbs one error per episode silently — the client sees nothing until
  the `0xDDD` completes, and then sees `0x8000` (§2).
- **The re-init writes the command before the token**, which is the reverse of every entry
  point's order (`45` §4) and of the `PRMWRDY` check, which it does not make at all. Inside
  a handler that is safe; it is worth recording because the entry points went out of their
  way to be safe and this does not.
- `busy == 0x1A` is tested first and `0xCCC` second, so an error during the init is never
  confused with anything else.

## 4. `INT4` — end of data, and a completion reported twice

`0xBFC05A44`. It reads no response byte at all. The handler is three cascades over one
register that holds "the token being dispatched", and each cascade may replace that
register with `0xFFFF`:

```
if (busy or [0x9158] is 0xF6 or 0xFB):
    if ([0x9180] > 0) DeliverEvent(0xF0000003, 0x80)
    clear whichever of the two held it            # busy -> local only, [0x9158] -> stored

if (busy or [0x9158] is 0xE6 or 0xEB):
    busy = token
    DeliverEvent(0xF0000003, 0x80)
    clear whichever of the two held it

if (token is 3, 4 or 5):
    busy = token; DeliverEvent(0xF0000003, 0x80); busy = 0xFFFF; return

busy = token
DeliverEvent(0xF0000003, 0x200)                   # both arms of a dead test, as in 46 §3
```

- **A read that ends on `INT4` is reported twice** — once as `0x80`, and then again as
  `0x200`, which `46` §2b established means "an interrupt arrived with nothing running".
  The second delivery is an artefact: the cascade clears its own copy of the token, and the
  final arm then finds `0xFFFF` in it and reports the interrupt as unsolicited. Commands
  `3`, `4` and `5` return before reaching it and are reported once.
- **`DeliverEvent` not queueing is what makes this harmless** (`DLV-2`): the two deliveries
  are on different specs, so neither hides the other, and a client polling `TestEvent` on
  `0x80` sees exactly one mark either way.
- The `0xF6`/`0xFB` arm delivers only while `0x9180` is positive — that is the *completed*
  sector count, so a drive that runs to the end of its data with every DMA already finished
  says nothing on `0x80`. The `0xE6`/`0xEB` arm has no such test.
- An `INT4` during anything else — a seek, a `SetMode`, the init — leaves the token running
  and delivers `0x200`.

## 5. The sequence helpers

`0xBFC05C18`-`0xBFC064D8`. Each is reached from one of the four handlers with the token
already dispatched on, and each either finishes the sequence or issues the next command.

| Address | Reached for | What it does |
| --- | --- | --- |
| `0xBFC05C18` | `INT3` `0xF2`, `0xE2` | issue `15h`/`16h`; token := the same |
| `0xBFC05C50` | `INT3` `0x10` | first three of eight response bytes to `[0x91A0]`; pop |
| `0xBFC05D04` | `INT3` `0x11` | last three of eight to `[0x91A0]`; pop |
| `0xBFC05DB0` | `INT3` `0x01` | the response byte to `[0x9164]`; idle; deliver `0x20` |
| `0xBFC05DF4` | `INT3` `0x0F` | one byte to `[0x9168]`, three discarded; idle; deliver `0x20` |
| `0xBFC05E58` | `INT3` `0xEE`, `0xFE` | issue the read (§5a) |
| `0xBFC05F08` | `INT1` `0xF6`, `0xFB` | DMA the sector (§5b) |
| `0xBFC06010` | `INT1` `0xE6`, `0xEB` | deliver `0x40` and nothing else (§5b) |
| `0xBFC06038` | `INT1` `0x03`, `0x04`, `0x05` | eight bytes to `0xA000B930`; deliver `0x40` |
| `0xBFC060DC` | `INT3` `0x19` | a caller-counted response to `[0x9174]` (§5c) |
| `0xBFC0615C` | `INT3` `0x0B`, `0x0C` | pop; deliver `0x20` |
| `0xBFC061A0` | `INT3` `0x0E`, `0x17` | idle; deliver `0x20` |
| `0xBFC061D4` | `INT3` `0x50` | pop; deliver `0x20` — byte for byte `0xBFC0615C` |
| `0xBFC06218` | `INT2` `0x12` | issue `14h` with parameter `0`; token := `0xF14` (§5d) |
| `0xBFC06288` | `INT3` `0xF14` | two bytes to `[0x91A4]`; issue `13h`; token := `0x13` |
| `0xBFC062CC` | `INT3` `0x13` | the track range; issue `14h` for the first track |
| `0xBFC063CC` | `INT3` `0x14` | one track's entry; issue `14h` for the next, or finish |

### 5a. `0xFE` and `0xEE` become four read tokens, and the pair index is the command

```
cd[Index] = 0
if ([0x9190] & 0x100) { busy = (busy == 0xFE) ? 0xFB : 0xEB; cd[Reg1] = 0x1B }
else                  { busy = (busy == 0xFE) ? 0xF6 : 0xE6; cd[Reg1] = 0x06 }
```

`46` recorded two pairs of read tokens and could not say which was which. Both digits mean
something:

- **The low digit is the command.** `6` is `06h` and `B` is `1Bh`, selected by mode bit
  `0x100` — the driver's own bit, since `A0(7Eh)` sends only the mode's low byte to the
  drive (`45` §6).
- **The high digit is who asked.** `0xFE` is what `A0(7Eh)` writes, so `0xF6`/`0xFB` are
  reads the driver is transferring for the caller. `0xEE` is written **nowhere in the
  image**, so `0xE6`/`0xEB` are unreachable here — see §6.

So `A0(7Eh)`'s two-step sequence is `SetMode` → `0x0E`, `INT3` → this, → `06h`/`1Bh`, and
the read proper begins.

### 5b. The two `INT1` routes are "the driver moves the sector" and "the caller does"

`0xBFC05F08`, for `0xF6`/`0xFB`:

```
if ([0x917C] <= 0):
    if ([0x917C] == 0) [0x917C] -= 1        # -1, and every later sector is dropped silently
    return
[0x918C] = [0x9188]
cd[Index] = 0; read it back
*(0x1F801803) = 0; read it back             # clear the data request
cd[Index] = 0
*(0x1F801803) = 0x80                        # ask for the sector
*(0x1F801018) = 0x00020943                  # the CD-ROM delay register
*(0x1F801020) = 0x0000132C                  # COM_DELAY
[0x917C] -= 1
startDma([0x9188], [0x9198])                # 45 §10
[0x9188] += [0x9198] * 4
if ([0x917C] == 0):
    cd[Index] = 0; busy = 0xFFF; cd[Reg1] = 0x09     # Pause
```

`0xBFC06010`, for `0xE6`/`0xEB`, in its entirety:

```
DeliverEvent(0xF0000003, 0x40)
```

- **Spec `0x40` is "a sector is ready and the driver has not moved it"** — `45` §8 left it
  unaccounted for and this is its only producer, along with the CD-DA report at
  `0xBFC06038`. It is also why the seek's undeliver set keeps `0x40` and `0x10` pending
  where the other three commands clear them (`45` §8): both are transfers already in
  flight, and a preempting seek must not throw them away.
- **The two memory-controller delay registers are rewritten before every sector**, not
  once at init. They are the only hardware outside the four-register table this subsystem
  touches, and they are written through two more pointers in the same ROM table
  (`0xBFC0DF50`, `0xBFC0DF54`).
- **The count that gates the DMA is not the count `CDI-5` acknowledges.** `0x917C` is
  decremented here, once per DMA started; `0x9180` is decremented by the DMA verifier, once
  per DMA finished. `A0(7Eh)` sets both.
- **An extra sector past the count decrements it to `-1` and is dropped** — no DMA, no
  report, no error. Every sector after that takes the `!= 0` early return.
- The destination is advanced by the *word* count times four, so a mode that changes
  `0x9198` mid-read would stride wrong; nothing does.

### 5c. `0x19`'s response length comes out of the caller's buffer

```
dest = [0x9174]
dest[0] = response
n = (dest[1] - 1) & 0xFF
for i in 0..n-1: dest[2 + i] = cd[Reg1]
```

**`dest[1]` is read, not written.** The caller states how many bytes it expects by leaving a
count in the second byte of its own buffer, and gets `n - 1` of them at offset 2. A caller
that leaves `0` there asks for `0xFF` bytes.

### 5d. `0x12` starts a four-command TOC walk

```
0xBFC06218   token 0x12 completed:  GetTD(0)            -> token 0xF14
0xBFC06288   token 0xF14:           two bytes to [0x91A4]; GetTN -> token 0x13
0xBFC062CC   token 0x13:            [0x91B6] = bcd2dec(first); [0x91B7] = bcd2dec(last)
                                    GetTD(dec2bcd(first)) -> token 0x14; [0x91B8] = first + 1
0xBFC063CC   token 0x14:            entry -> [0x91A4] + 3 * ([0x91B8] - 1)
                                    if ([0x91B8] > [0x91B7]) idle and deliver 0x20
                                    else GetTD(dec2bcd([0x91B8])); [0x91B8] += 1
```

- **The track numbers are converted out of BCD and back again.** `0x91B6`/`0x91B7` hold
  binary; the parameter FIFO gets `(n / 10) << 4 | n % 10`. Both conversions are open-coded.
- **The entry stride is three bytes and only two are written.** The third byte of each
  entry is never touched.
- **The offset is computed from the cursor's *next* value.** `0xBFC063CC` runs while
  `0x91B8` already names the track after the one being answered, so `3 * cursor - 3` puts
  track `T` at `3 * T` and leaves offsets `0`-`2` to `GetTD(0)`'s answer. The buffer is one
  three-byte entry per track with the lead-out at index `0`, and nothing overwrites
  anything.
- **The `PRMWRDY` check's failure path is a full re-init.** Both `0xBFC06218` and the two
  `GetTD` issuers call `0xBFC0661C` (`45` §1's `0xDDD` path) when the parameter FIFO is not
  writable, so a busy FIFO in the middle of a TOC walk restarts the drive and abandons the
  walk with no report.

### 5e. Popping the interrupted token

Five helpers end a command by restoring `0x9158` instead of going idle:

```
busy = [0x9158]; [0x9158] = 0xFFFF; DeliverEvent(0xF0000003, 0x20)
```

`0xBFC05C50` and `0xBFC05D04` guard it with `[0x9158] != 0xFFFF` and go idle otherwise;
`0xBFC0615C`, `0xBFC061D4` and the `0xE2`/`0xF2` path do it unguarded, which reaches the
same place because the slot's empty value *is* the idle value. This is the other half of
`45` §7's one-deep stack: a seek pushes the read it interrupted, and the command that
displaced it pops the read back into the busy word when it finishes. Nothing re-issues the
read's command, so what resumes is the driver's belief that a read is running.

## 6. Most of the token map cannot be reached from this ROM

Every store to the busy word in the image, by value:

| Written | By |
| --- | --- |
| `0xFFFF` | the idle path in every handler |
| `0x01` | `A0(7Ch)` |
| `0x0E` | `A0(81h)` |
| `0xF2` | `A0(78h)` |
| `0xFE` | `A0(7Eh)` |
| `0xCCC` | `A0(95h)` |
| `0xDDD` | `INT5`, `0xBFC0661C` |
| `0x15`, `0x16` | `0xBFC05C18` |
| `0xF6`, `0xFB`, `0xE6`, `0xEB` | `0xBFC05E58` |
| `0xFFF` | `0xBFC05F08` |
| `0xF14`, `0x13`, `0x14` | the TOC walk |
| `[0x9158]` | the five pops in §5e |

Nothing writes `0x03`, `0x04`, `0x05`, `0x07`, `0x08`, `0x09`, `0x0B`, `0x0C`, `0x0F`,
`0x10`, `0x11`, `0x12`, `0x17`, `0x19`, `0x1A`, `0x50`, `0xE2` or `0xEE`. Two consequences,
and they corroborate each other:

- **The TOC walk is dead code.** It is reachable only from `INT2`'s `0x12` arm, and `0x12`
  is never written. So is `0xE2`'s `SeekP` — `0xBFC05C18`'s argument is `1` only for `0xE2`,
  so the only seek this ROM can perform is `SeekL`.
- **Six destination pointers are dereferenced and never stored to** (§1). Every one of them
  belongs to a token in that list. A handler for a reachable token either writes through a
  pointer `A0(7Ch)`/`A0(7Eh)` set (`0x9164`, `0x9188`) or writes a fixed variable.

So the driver is a superset of what the image publishes: the four asynchronous commands
`45` read, plus an init, are the whole reachable surface, and the rest of the token space
belongs to a caller that is not in this ROM. That is consistent with `43`'s "two register
tables for one part" surprise — this is code shared with something else, cut down to five
entry points here.

**This is a specification decision, not just a note.** The unreachable arms cannot be
exercised by any test this project can write, and their destinations are null in any machine
that runs this image, so implementing them faithfully means implementing a null-pointer
store. `HEAP-0` — reproduce a defect whose effect is an observable result, not one whose
effect is undefined behaviour — is the convention that decides it, and the spec should say
which arms exist and why.

## 7. What this corrects in `45` and `46`

- `45` §6 called `0x917C` "the original, and nothing read so far reads it back". `INT1`
  decrements it, and it — not `0x9180` — is what gates the DMA and issues the final
  `Pause`. §5b.
- `45` §9 said `A0(94h)`'s pair is written by "group 2b". Precisely: `INT5`, before it
  dispatches, on every error.
- **`45` §3 has the init's two critical-section calls the wrong way round**, and it is
  load-bearing. `0xBFC0D960` is `syscall(1)` and `0xBFC0D8C0` is `syscall(2)`, so the init
  *enters* a critical section at the top and *leaves* it before issuing the command — the
  setup runs with interrupts off and the poll with them on. The other way round the poll
  waits inside a critical section for a variable only `INT2` can write, and no init could
  ever succeed. Found by writing the self-test step, not by reading: the step would have
  failed on a CPU, which is the whole reason `CDC-17` exists.
- `46` §2's table gives `0xBFC05C18(1)` for `0xE2` and `(0)` for `0xF2`. The argument
  selects `16h` over `15h`; only the `0` case is reachable.
- `46` §4 asked which read-token pair is which. Neither pair is a kind of read: the low
  digit is the command byte and the high digit is which entry token started the sequence.
  §5a.

## 8. What this leaves

Settled: `INT2`, `INT5` and `INT4` end to end; all twenty-odd sequence helpers; the init's
completion state and both its writers; the re-init and its one-shot flag; spec `0x40`; the
four read tokens; the two sector counts; the TOC walk; and which half of the token map the
image can reach.

The driver's region ends at `0xBFC06680`, not `0xBFC06700`: what follows is a function that
masks bits in `RAM_SIZE` at `0x1F801060`, publishes its argument at low memory `0x60` and
prints one of two strings. It touches nothing this subsystem owns and **nothing in the image
calls it**, so it belongs with `43`'s "what is not part of this" rather than here.

The driver is now completely read. What is left is not in it:

- **Spec `0x100`.** Still no producer anywhere in the driver — `45` §8 undelivers it before
  every command and nothing delivers it. Group 3 or nothing.
- **`0xEE`'s writer**, if there is one outside this image, and with it whether `0xE6`/`0xEB`
  are meant to be a caller-driven read or the same read under a different owner.
- **`A0(A1h)` `SystemError`**, which group 3 calls eight times and which is still named by
  convention.
- The disc's directory format, and whether `0xBFC0D5F0`'s second register table is used by
  anything the machine depends on (`43`).
