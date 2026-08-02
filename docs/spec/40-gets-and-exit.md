# Specification: `gets`, `exit`, and the Init's Two Devices

Derived from [`docs/analysis/50-gets-exit-and-the-init.md`](../analysis/50-gets-exit-and-the-init.md).
The rest of stdio: `CHR-8`'s deferred `gets`, the one slot left unimplemented in the file
function range, and the two `AddDevice` calls `CON-1` omitted.

It **corrects `CDF-17`** (`STD-5`) and closes two of `project-state`'s open questions
(`STD-4`).

## STD-1: Two slots, four numbers

| Slot | Alias | Name here | What |
| --- | --- | --- | --- |
| `B0(3Eh)` | `A0(3Dh)` | `psxGets` | a line editor over `getchar`/`putchar` |
| `B0(38h)` | `A0(06h)` | `psxExit` | close everything, reinstall the console, hang |

`SYS-7`'s `adjustA0Table` publishes both aliases with no new code, the same way `CHR-1a`
published the character functions: `B0(32h)`-`B0(3Bh)` become `A0(00h)`-`A0(09h)` and
`B0(3Ch)`-`B0(3Fh)` become `A0(3Bh)`-`A0(3Eh)`.

### STD-1a: The A0 aliases have no ROM behaviour of their own

`A0(00h)`-`A0(09h)` hold the shared do-nothing stub in the master table and are overwritten
at install time. `project-state` carried "the `A0(00h)`-`A0(09h)` file aliases' own
behaviour" as unread; there is none to read. Nothing changes here — the entry is recorded
so the question stops being asked.

**There is no `sprintf` and no `sscanf`** in the image either, under any slot.

## STD-2: `psxGets` — the line editor

```
psxGets(buf):
    p = buf
    forever:
        c = psxGetchar()
        if (c == 0x08 or c == 0x7F):                   # backspace and delete are one key
            if (p > buf):
                p -= 1
                psxPutchar(0x08); psxPutchar(' '); psxPutchar(0x08)
            continue
        if (c == 0x0A or c == 0x0D):
            psxPutchar(0x0A)
            *p = 0
            return buf
        if (c == 0x16):                                # Ctrl-V: the next one, verbatim
            c = psxGetchar()
            if (p < buf + 0x7D): *p++ = c; psxPutchar(c)
            else:                psxPutchar(0x07)
            continue
        if (c == 0x09): c = ' '                        # a tab is stored as a space
        if ((ctype[c] & 0x97) == 0):                   # STD-2a
            psxPutchar(0x07)
            continue
        if (p < buf + 0x7D): *p++ = c; psxPutchar(c)
        else:                psxPutchar(0x07)
```

- **125 characters and a terminator, so a caller must supply 126 bytes.** `gets` takes no
  size, and this is the reference choosing one. Every refusal is a `0x07`, so **a full line
  beeps rather than overflowing** — the one place in this image where a bound is both
  present and reported.
- **It cannot end.** `CHR-6`'s `getchar` masks to seven bits and ignores the read's result,
  so there is no end of input to observe; only `0x0A` or `0x0D` leaves the loop. **`psxGets`
  never returns null**, which is the value a caller of the standard `gets` tests.
- **The tab conversion happens before the class test**, and has to: a tab's own class is
  `0x08`, which the mask rejects. Converted, it passes on the space's `0x18`.
- **`Ctrl-V` skips the class test**, so it is the only way to get a control character into
  the buffer, and the echo is raw.
- **The echo is `putchar`'s**, so `CHR-2`'s column tracking, tab expansion and CRLF all
  apply to it. The terminating `psxPutchar(0x0A)` therefore emits `'\r'` first and resets
  the column, which is what makes the erase sequence line up on the next line.

### STD-2a: The mask is `0x97` and one of its bits is inert

Upper | lower | digit | punct | `0x80`. `project-state` records `0x80` as set by no table
entry, so the accepted set is the printable characters — **including the space**, whose
entry is `0x18` and which therefore passes on the punct bit rather than on any bit meant
for it.

Implemented as `0x20 <= c <= 0x7E` rather than as a table lookup, for `FILE-4a`'s reason
and with its guarantee. `psx::ctypeFlags` is an A-function and `gets` is kernel code, so
`SYS-11` forbids the direct call; and the two are **exactly** equivalent over the only
range that can reach the test, because `CHR-6`'s `getchar` masks to seven bits and over
`0x00`-`0x7F` those four bits are set for `0x20`-`0x7E` and for nothing else. The mask is
what the requirement states; the range is how it is written.

### STD-2b: `CHR-8` is closed

`gets` was deferred because "specifying it properly means settling six control-character
cases and their interaction with `CHR-2`'s column". All six are above. The interaction with
the column is `putchar`'s and needs nothing new.

## STD-3: `psxExit`

```
psxExit(code):
    for (fd = 0; fd < 16; ++fd) psxClose(fd)
    psxInitConsole(g_console)                          # C0(1Bh), STD-4's stored selector
    psxSystemError3A(code)                             # A0(3Ah) -- does not return
```

- **It closes by number, not by walking the table**, so it closes free blocks too;
  `psxClose` answers `EBADF` for those and `psxExit` reads no result. A block whose device
  close fails still loses its handle (`FILE-6a`), so after this the table is empty whatever
  happened.
- **It reinstalls the console** rather than removing it, which resets `putchar`'s column
  and the flow-control switch as a side effect (`C0(1Bh)`).
- **It ends in `A0(3Ah)`**, whose table entry is the thunk that calls `A0(3Ah)`
  (`HEAP-9`) — so in the reference `exit` hangs. `HEAP-9` keeps that slot on the
  unimplemented stub, which returns, so **ours returns from `A0(3Ah)` and then from
  `psxExit`**. That is `CDF-18d` again and it is `STD-7a`.

A slot that `exit` hands control to is the clearest case yet for `48` §1's reading of the
self-calling family: as shipped it hangs, and a program that wants `exit` to mean something
patches `A0(3Ah)`.

## STD-4: `C0(12h)`'s two words

`psxInitFileSystem` gains two clears the reference has and ours did not:

- **The memory card's find mode** (`DIR-10`) goes back to `0`, so a file-system init puts
  the card's lookup back to "find live entries" whatever a previous caller left it as. The
  reference keeps it at `0x8644`, which `project-state` listed as an unidentified kernel
  variable; it is `C0(1Ah)`'s and `C0(1Dh)`'s.
- **`firstfile`'s control block** (`DAPI-3`) is released, so `C0(12h)` is the only thing in
  the image that ever gives it back. `psxResetListingBlock` is the new accessor; the
  pointer itself stays private to `src/lib/file.cpp`.

The console selector `C0(12h)` already stored is `CON-6b`'s, and `STD-3` is the reader it
was stored for. `project-state`'s "the word at `0x8908`, immediately after the file table"
was answered before it was asked.

## STD-5: `C0(12h)` registers the CD-ROM and the memory card

Two `AddDevice` calls at the end, through `A0(96h)` and `A0(97h)`. `CON-1` omitted them
because neither driver existed; both do now, so `psxInitFileSystem` makes them.

**This corrects `CDF-17`**, which says no thunk anywhere in the reference loads `0x96`. The
thunk is at kernel `0x6AA0`, and the grep behind that claim covered the ROM only — the
kernel has to be disassembled from its own slice at its own VMA. `docs/analysis/50` §5 has
the correction; the comment on `A0(96h)` in `src/boot/a0_master.S` goes with it.

### STD-5a: The init is idempotent for descriptors and not for devices

`C0(1Bh)` removes `"tty"` before installing it, so the console does not accumulate.
**Nothing removes `"cdrom"` or `"bu"`**, so every `C0(12h)` adds two more entries, and a
ten-slot table (`DEV-2`, and the reference's `[0x7200]` holds `10` too) is full after four
calls. Reproduced: `AddDevice` not deduplicating is `DEV-4`, and this is the consequence.

`CON-4`'s "idempotent" is about descriptors and stays true. The two claims sit next to each
other and disagree about the word, which is why this requirement exists.

### STD-5b: The self-test stops registering them itself

Steps 15 and 17 each added the device they needed and removed it afterwards. The boot now
registers both, so they use what is there — which is a stronger check, because it means the
step fails if `C0(12h)` did not do its job.

Step 11 calls `psxInitFileSystem` three more times to test `CON-4` and `CON-4a`. Under
`STD-5a` that is six extra device entries, which would fill the table before step 15. The
step therefore removes the duplicate pair after each extra call, and says why: **on the
reference the fourth `C0(12h)` fills the table**, and the self-test is the only thing that
calls it four times.

## STD-6: Portable except the calls it makes

`psxGets` reaches `getchar`, `putchar` and the character table, all of which are portable
already, so it is the first stdio function with no target-only part at all.

`psxExit`'s `A0(3Ah)` is a vector crossing and lives in the kernel's existing shim
alongside the other A0 calls `src/lib/file.cpp`'s neighbours make. `psxInitFileSystem`'s two
new `AddDevice` calls go through the A0 vector for the same reason
`psxVectorAddMemCardDevice` already does.

## STD-7: Deviations

### STD-7a: `exit` returns

`HEAP-9` keeps `A0(3Ah)` on the stub, so `psxExit` comes back where the reference's hangs.
The alternative is a deliberate infinite loop in kernel code, which would make the
self-test unable to call it and would reproduce a defect whose only effect is that the
machine stops — `HEAP-0`'s categories put a hang on the "observable result" side, but
`HEAP-9` already decided this family and consistency with it is worth more than one more
hang.

### STD-7b: `gets` is bounded by the reference, not by us

Unusually, no deviation is needed: `CDF-18a` had to invent bounds for five copies because
the reference had none, and here the reference has one. The `0x7D` is reproduced exactly,
including that the terminator lands on the 126th byte.

## STD-8: Verification

| Layer | What it covers |
| --- | --- |
| `tests/test_stdio.cpp` | every one of `psxGets`'s branches, against `tests/`'s existing character stubs — the six control characters, the bound and its beep, the tab conversion, `Ctrl-V`, and that a line ends only on `0x0A`/`0x0D` |
| `tests/test_console.cpp` | `STD-4`'s two clears and `STD-5`'s two registrations |
| `tools/checkimage.py` | `B0(38h)` and `B0(3Eh)` pinned, and the two A0 aliases the adjuster writes |
| `tools/runimage.py` | `STD-8a` |

### STD-8a: The self-test calls `gets` on a CPU

Step 12 already drives `putchar` through the dummy console and checks the column, which is
what makes an echo observable without capturing output. `psxGets` cannot be driven the same
way — the dummy console's `read` reports zero bytes, so `getchar` returns the same value
forever and the loop never sees a newline.

So the step is the negative one that is actually available: **`psxExit` is called and
returns**, closing all sixteen descriptors and reinstalling the console, and the step
checks that `stdin` and `stdout` come back. That exercises `STD-3`'s loop, `C0(1Bh)` and
`STD-7a` in one call. `psxGets` stays host-tested, and this is recorded rather than
glossed: `CHR-6`'s `getchar` is what blocks it, not the shape of the step.

## STD-9: Requirement summary

| ID | Requirement |
| --- | --- |
| STD-1 | Two slots and their two aliases, published by the existing adjuster. |
| STD-1a | The `A0(00h)`-`A0(09h)` aliases hold the stub in ROM; there is no `sprintf` or `sscanf`. |
| STD-2 | `gets`: six control characters, a 125-character bound, and a beep for everything refused. |
| STD-2a | The class mask is `0x97`, one of whose bits no table entry sets. |
| STD-2b | `CHR-8` is closed. |
| STD-3 | `exit`: close sixteen by number, reinstall the console, hand off to `A0(3Ah)`. |
| STD-4 | `C0(12h)` also clears the card's find mode and releases `firstfile`'s block. |
| STD-5 | `C0(12h)` registers `"cdrom"` and `"bu"` — which corrects `CDF-17`. |
| STD-5a | It is idempotent for descriptors and not for devices; four calls fill the table. |
| STD-5b | The self-test uses the boot's registrations instead of making its own. |
| STD-6 | Portable except `A0(3Ah)` and the two `AddDevice` calls. |
| STD-7a | `exit` returns, because `HEAP-9` keeps `A0(3Ah)` on the stub. |
| STD-7b | No bound had to be invented — `gets` has one. |
| STD-8 | Host tests for every branch; `checkimage` for the slots. |
| STD-8a | The self-test calls `exit`; `gets` cannot be driven there, and why. |
