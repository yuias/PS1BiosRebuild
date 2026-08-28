# Analysis: Twenty-One Aliases, and the Slots That Return Nothing

[`51`](51-published-stubs.md) settled the twenty-three slots whose implementation is a
thunk that calls them back. It did not ask the complementary question: of everything
*else* this project leaves on `syscallUnimplemented`, what does the reference actually
put there?

The answer splits three ways, and only one of the three is a gap.

The scan is the same shape as `51`'s — read every table, group the entries by target:

```sh
tools/dumpvectors.py assets/SCPH-7000.bin --table a0
tools/dumpvectors.py assets/SCPH-7000.bin --table b0
tools/dumpvectors.py assets/SCPH-7000.bin --table c0
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06fdc 0xbfc06fe4   # the A0 do-nothing
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 \
    --range 0x35a4 0x35ac                                            # the C0 do-nothing
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0b0c4 0xbfc0b0d0   # A0(6Fh)
```

---

## 1. Fifty-one slots hold a function that does nothing

Two addresses account for all of them, and both are two instructions:

| Address | Region | Code |
| --- | --- | --- |
| `0xBFC06FDC` | ROM | `jr $ra; move $2, $zero` |
| `0x35A4` | kernel | `jr $ra; move $2, $zero` |

`0xBFC06FDC` is not new — [`26`](26-console-and-init.md) named it the shared stub the
dummy console fills its device table with, and [`41`](41-card-directory-api.md) §"the
bare stub" and [`49`](49-cdrom-directory.md) both walk past it. What is new is the
count in the **syscall tables**, as opposed to the device tables:

| Table | Target | Slots | Count |
| --- | --- | --- | --- |
| A0 | `0xBFC06FDC` | `00h`-`09h`, `3Bh`-`3Eh`, `57h`-`5Ah`, `73h`-`77h`, `79h`-`7Bh`, `7Dh`, `7Fh`-`80h`, `82h`-`8Fh`, `B0h`-`B1h`, `B3h` | 46 |
| C0 | `0x35A4` | `0Eh`-`11h`, `14h` | 5 |

**Fourteen of the forty-six are not really empty.** `A0(00h)`-`A0(09h)` and
`A0(3Bh)`-`A0(3Eh)` are `SYS-7`'s file and character aliases: `C0(1Ch)` overwrites them
with the `B0` pointers during init, so the do-nothing is what occupies the slot for the
window before that call and nothing more. The remaining thirty-two are the reference's
answer for good, and so are the five `C0` ones.

### 1a. They return `0`, and this project returns `-1`

`SYS-6` chose a single stub returning `-1`, on the reasoning that a diagnosable failure
beats a jump to address zero, and `HEAP-9` extended it to `51`'s twenty-three on the
reasoning that a diagnosable failure beats a hang. Both of those reference behaviours are
crashes. **These fifty-one are not.** A caller of `A0(85h)` on retail hardware gets `0`
and carries on; on ours it gets `-1`.

`SYS-6`'s own sentence — "some software probes for optional functions by calling them" —
argues against the deviation here rather than for it. There is no hang to improve on, and
`0` is a value software can have been written against.

Nothing in this project reads the difference, so it has been invisible. It is a
deviation, it was never decided, and it is not recorded anywhere.

## 2. Twenty-four slots are null, and stay null

| Table | Slots | Count |
| --- | --- | --- |
| A0 | `B5h`-`BFh` | 11 |
| B0 | `11h`, `24h`-`29h`, `2Ch`-`31h` | 13 |

Calling one on retail hardware jumps to address `0`. `SYS-6` deviates deliberately and
these keep the `-1` stub; the reasoning there is unchanged and nothing below touches
them.

## 3. Twenty-one slots hold a function this project already has

This is the finding. `A0(5Bh)`-`A0(6Fh)` publish the **device entry points** of the
three real device drivers a second time, as plain A0 numbers, alongside their place in
each device's `+0x10`-`+0x4C` operation table.

| A0 | `SCPH-7000` | Device | Entry point | This project's symbol |
| --- | --- | --- | --- | --- |
| `5Bh` | `0xBFC0C890` | `tty` (serial) | `init` | `psxSerialInit` |
| `5Ch` | `0xBFC0C9CC` | `tty` (serial) | `open` | `psxSerialOpen` |
| `5Dh` | `0xBFC0CAB4` | `tty` (serial) | `transfer` | `psxSerialTransfer` |
| `5Eh` | `0xBFC0CC68` | `tty` (serial) | `ioctl` | `psxSerialIoctl` |
| `5Fh` | `0xBFC078A4` | `cdrom` | `open` | `psxCdFsOpen` |
| `60h` | `0xBFC07A04` | `cdrom` | `read` | `psxCdFsRead` |
| `61h` | `0xBFC079F8` | `cdrom` | `close` | `psxCdFsClose` |
| `62h` | `0xBFC081FC` | `cdrom` | `firstfile` | `psxCdFsFirstFile` — **already published** |
| `63h` | `0xBFC08098` | `cdrom` | `nextfile` | `psxCdFsNextFile` — **already published** |
| `64h` | `0xBFC08354` | `cdrom` | `chdir` | `psxCdFsSetDir` — **already published** |
| `65h` | `0xBFC0996C` | `bu` | `open` | `psxCardDeviceOpen` |
| `66h` | `0xBFC09D3C` | `bu` | `read` | `psxCardDeviceRead` |
| `67h` | `0xBFC0A080` | `bu` | `write` | `psxCardDeviceWrite` |
| `68h` | `0xBFC09CDC` | `bu` | `close` | `psxCardDeviceClose` |
| `69h` | `0xBFC0A5E4` | `bu` | `firstfile` (`+0x34`) | `psxCardDeviceFirstFile` |
| `6Ah` | `0xBFC0A4B4` | `bu` | `nextfile` (`+0x38`) | `psxCardDeviceNextFile` |
| `6Bh` | `0xBFC0A8BC` | `bu` | `delete` (`+0x2C`) | `psxCardDeviceDelete` |
| `6Ch` | `0xBFC0AD08` | `bu` | `undelete` (`+0x30`) | `psxCardDeviceUndelete` |
| `6Dh` | `0xBFC0B0D0` | `bu` | `format` (`+0x3C`) | `psxCardDeviceFormat` |
| `6Eh` | `0xBFC0AB60` | `bu` | `rename` (`+0x44`) | `psxCardDeviceRename` |
| `6Fh` | `0xBFC0B0C4` | `bu` | §4 | — |

The addresses come straight out of [`30`](30-serial-console.md)'s identification table,
[`43`](43-cdrom-survey.md) §"the cdrom device", [`49`](49-cdrom-directory.md) §"the
device table", [`32`](32-memory-card-survey.md) §"the bu device" and
[`41`](41-card-directory-api.md) §"the dispatchers". Not one of them needed disassembling
for this document: every function is already read, specified and implemented.

**`41` says the opposite and is wrong.** Its sentence "The A0 table has no aliases for
any of these" was drawn from `A0(41h)`-`A0(46h)`, which are indeed the string and cache
groups. The aliases are twenty-four slots further up. Corrected here rather than in
place, because the reasoning around it — that the directory API's *dispatchers* exist at
`B0` only — is still right; it is only the entry points that are published twice.

### 3a. So the publication is a pattern, not three coincidences

Every device driver in the image publishes its entry points at A0. The `cdrom`
device's directory three are already in this project's table, put there by `CDF-1`
because they keep the device signature — `A0(62h)` takes a file control block it does not
read. That reasoning was correct and incomplete: it applies to eighteen more slots.

`+0x40` and `+0x4C` are the exception that confirms it. The memory card declines both
(`DAPI-10`), filling them with `0xBFC0C1F4`'s bare `jr $ra`, and neither has an A0
number. Only entry points that exist get published.

### 3b. What a caller gets is the device signature, not a friendly one

None of these is a wrapper. `A0(65h)` is `open(fcb, name, mode)` — a *file control
block*, which the caller has to have obtained from somewhere — and not
`open(name, mode)`. That is what makes them different from `B0(32h)`, and it is why
`CDF-1` called `A0(62h)` "published raw".

## 4. `A0(6Fh)` is three instructions and clears the error word

```
bfc0b0c4:  sw   $zero, 0x18($4)
bfc0b0c8:  jr   $ra
bfc0b0cc:  move $2, $zero
```

`+0x18` of a file control block is `error` (`FD-3`, and [`22`](22-errno-and-file-table.md)
reads it back). So it is `clearError(fcb)`: zero the block's error word, return `0`.

**It is not in the `bu` device's operation table.** [`32`](32-memory-card-survey.md)
lists every offset from `+0x10` to `+0x4C` and this address is not among them; it sits
in ROM immediately before `format` at `0xBFC0B0D0`. So unlike the twenty above, `A0(6Fh)`
is published *only* as an A0 number.

What it belongs to is unestablished. It is in the memory card's neighbourhood and it
takes the card's own argument type, which is suggestive and no more — nothing in the
image calls it.

## 5. `C0(13h)` is `0x2908`, which is already implemented

[`26`](26-console-and-init.md) read `0x2908` as `openStandardDescriptors` — `close(0)`,
`close(1)`, `open("tty00:", 1)`, and `open("tty00:", 2)` only if the first landed on
descriptor `0` — and found it called from `C0(12h)`. It is also a published slot in its
own right, and this project left that slot on the stub.

`CON-5` specifies the routine and `src/lib/console.cpp` implements it. It is kernel-
resident, which is what the `C0` table wants. The slot is one word.

## 6. `C0(09h)` points at the kernel's first instruction

`0x00000500` in all three images, which [`03`](03-syscall-tables.md) already records
under the v1.0/v4.0 comparison. The kernel image's first instruction is the relocator's
`lui $8, 0x0; addiu $8, $8, 0x598; jr $8` — an entry point, not a function with a
signature.

Nothing in the image calls `C0(09h)`, and what a caller would be asking for is not
established. Left alone.

## 7. What this changes

- **`51`'s twenty-three keep their `-1`**, and so do §2's twenty-four nulls. §1's
  fifty-one should not: the reference returns `0` there and nothing is being improved on.
- **Twenty-one slots are one table entry each away from working**, using functions that
  are already written, specified and — for the card and CD-ROM — exercised on a CPU by
  the boot self-test.
- **`C0(13h)` is one more**, over a function `C0(12h)` already calls on every boot.
- **`A0(6Fh)` is the one small function here that has to be written**, and it is three
  instructions.

## 8. What this leaves

- **What `A0(6Fh)` is for.** Its shape is certain; which subsystem owns it is not.
- **`C0(09h)`'s contract.** Its target is an entry point, not a callable function.
- **`0xBFC0C1F4`**, the bare `jr $ra` the memory card declines `+0x40` and `+0x4C` with.
  Unlike `0xBFC06FDC` it does not set `$v0` at all, and it has no A0 number.
