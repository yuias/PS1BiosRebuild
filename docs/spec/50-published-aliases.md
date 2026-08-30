# Specification: Published Aliases, and the Slots That Return Nothing

Derived from [`docs/analysis/65-aliases-and-the-empty-slots.md`](../analysis/65-aliases-and-the-empty-slots.md),
with [`51`](../analysis/51-published-stubs.md) for the slots this group deliberately does
*not* touch.

Nothing here is a new subsystem. Every function this group publishes is already
specified, implemented and — for all but one — running: what is missing is the table
entry that makes it reachable by its published number. The one function that has to be
written is three instructions long.

`SYS-6` said "unimplemented entries return `-1`" and meant it about entries that crash on
retail hardware. `docs/analysis/65` §1 found fifty-one that do not, and this group draws
the line `SYS-6` did not need to.

## ALIAS-1: The A0 table publishes the device entry points

`A0(5Bh)`-`A0(6Eh)` are the entry points of the three real device drivers, published a
second time as plain A0 numbers alongside their place in each device's operation table.
They must hold the same code as the operation table does:

| Slot | Device | Entry point | Function |
| --- | --- | --- | --- |
| `A0(5Bh)` | `tty` (serial) | `init` | `psxSerialInit` |
| `A0(5Ch)` | `tty` (serial) | `open` | `psxSerialOpen` |
| `A0(5Dh)` | `tty` (serial) | `transfer` | `psxSerialTransfer` |
| `A0(5Eh)` | `tty` (serial) | `ioctl` | `psxSerialIoctl` |
| `A0(5Fh)` | `cdrom` | `open` | `psxCdFsOpen` |
| `A0(60h)` | `cdrom` | `read` | `psxCdFsRead` |
| `A0(61h)` | `cdrom` | `close` | `psxCdFsClose` |
| `A0(65h)` | `bu` | `open` | `psxCardDeviceOpen` |
| `A0(66h)` | `bu` | `read` | `psxCardDeviceRead` |
| `A0(67h)` | `bu` | `write` | `psxCardDeviceWrite` |
| `A0(68h)` | `bu` | `close` | `psxCardDeviceClose` |
| `A0(69h)` | `bu` | `firstfile` | `psxCardDeviceFirstFile` |
| `A0(6Ah)` | `bu` | `nextfile` | `psxCardDeviceNextFile` |
| `A0(6Bh)` | `bu` | `delete` | `psxCardDeviceDelete` |
| `A0(6Ch)` | `bu` | `undelete` | `psxCardDeviceUndelete` |
| `A0(6Dh)` | `bu` | `format` | `psxCardDeviceFormat` |
| `A0(6Eh)` | `bu` | `rename` | `psxCardDeviceRename` |

`A0(62h)`-`A0(64h)` are the same thing and were already published by `CDF-1`. This
requirement generalises that decision rather than adding to it.

### ALIAS-1a: The signature is the device's, unchanged

A caller of `A0(65h)` passes `(fcb, name, mode)` — a file control block it has to have
obtained elsewhere — not `(name, mode)`. These are not convenience wrappers and must not
become any; `CDF-1` already recorded the reasoning for `A0(62h)`, which "takes a file
control block neither reads".

The practical consequence is that the descriptor-taking `B0` functions remain the way
software is expected to reach these devices. The A0 numbers exist for a caller that
already owns a block.

### ALIAS-1b: One implementation, two publications

The A0 entry and the device operation table entry are the same address. They are not two
copies, and a change to one is a change to both. `SYS-11a` applies: all seventeen live in
`src/boot/`, so they are ROM-resident and the A0 table's residency check holds.

## ALIAS-2: `A0(6Fh)` clears a file control block's error word

```
clearError(fcb):
    fcb->error = 0
    return 0
```

Three instructions in the reference, and the whole of it. `+0x18` is `FD-3`'s `error`.

**What it belongs to is unestablished** (`docs/analysis/65` §4): the address sits in the
memory card's region and takes the card's argument type, but it is not in the `bu`
device's operation table and nothing in the image calls it. It is published only as an
A0 number.

Specified anyway, because the behaviour is unambiguous even where the purpose is not —
which is the same position `HEAP-9` took from the other side, and the opposite decision,
because there the behaviour was a hang.

## ALIAS-3: `C0(13h)` opens the standard descriptors

The slot holds `CON-5`'s `openStandardDescriptors` — `close(0)`, `close(1)`,
`open("tty00:", 1)`, and `open("tty00:", 2)` only if the first landed on descriptor `0`.

`C0(12h)` already calls it (`CON-4`), so this publishes a routine that runs on every
boot. It is kernel-resident, which is what the `C0` table holds.

`CON-5a`'s reasoning is untouched: the descriptor numbers are inherited from `FD-5`'s
first fit, not assigned, and calling `C0(13h)` while a file is open will not produce
`0` and `1`. That is the reference's behaviour and it is not defended against.

## ALIAS-4: A second stub, which returns zero

`SYS-6` requires every slot to hold a valid code address and specifies one stub returning
`-1`. There are now two, and which one a slot gets is decided by what the reference has
there:

| Reference's entry | Behaviour on retail hardware | Ours |
| --- | --- | --- |
| null | jumps to address `0` | `syscallUnimplemented`, returns `-1` |
| a thunk that calls the slot back (`docs/analysis/51`) | hangs | `syscallUnimplemented`, returns `-1` |
| a function we have not written | — | `syscallUnimplemented`, returns `-1` |
| `0xBFC06FDC` / `0x35A4`, `jr $ra; move $2, $zero` | returns `0` | **`syscallNoOp`, returns `0`** |

The first three are `SYS-6`'s and `HEAP-9`'s cases and are unchanged: the reference
crashes or hangs, and a diagnosable `-1` is better than reproducing that.

The fourth is not. `A0(85h)` on retail hardware returns `0` and the caller carries on.
Answering `-1` there is a deviation with nothing to recommend it — and `SYS-6`'s own
justification, that software probes for optional functions by calling them, argues for
the reference's value rather than against it.

### ALIAS-4a: Which slots

| Table | Slots | Count |
| --- | --- | --- |
| A0 | `00h`-`09h`, `3Bh`-`3Eh`, `57h`-`5Ah`, `73h`-`77h`, `79h`-`7Bh`, `7Dh`, `7Fh`-`80h`, `82h`-`8Fh`, `B0h`-`B1h`, `B3h` | 46 |
| C0 | `0Eh`-`11h`, `14h` | 5 |

`A0(00h)`-`A0(09h)` and `A0(3Bh)`-`A0(3Eh)` are in the list for completeness: `SYS-7`'s
`C0(1Ch)` overwrites all fourteen with the `B0` pointers during init, so what the master
holds is only in effect for the window before that call. Matching the reference there
costs nothing and keeps the rule one rule.

### ALIAS-4b: Both assignments are pinned

`tools/checkimage.py` already pins `docs/analysis/51`'s twenty-three to
`syscallUnimplemented` (`STUB-1`) so that a later group cannot quietly fill one. The
same reasoning applies in both directions now, so it pins `ALIAS-4a`'s fifty-one to
`syscallNoOp` as well. A three-way assignment that is only a convention is one refactor
away from being two-way again.

## ALIAS-5: What stays on the stub, and why

- **`docs/analysis/51`'s twenty-three reserved slots.** Unchanged (`HEAP-9`).
- **The twenty-four null slots** — `A0(B5h)`-`A0(BFh)`, `B0(11h)`, `B0(24h)`-`B0(29h)`,
  `B0(2Ch)`-`B0(31h)`. Unchanged (`SYS-6`).
- **`A0(0Bh)` and `A0(32h)`** — `atof` and `strtod`. Deferred by choice, for
  [`05`](05-numeric-conversion.md)'s scope paragraph's reason; this group does not revisit
  them. (`A0(23h)`, `strtok`, was on this list too until `STR-9` landed.)
- **`C0(09h)`.** The reference points it at the kernel image's first instruction, which
  is the relocator's entry and not a function with a signature
  (`docs/analysis/65` §6). What a caller would be asking for is unestablished, so
  there is nothing to implement.

## ALIAS-6: Verification

`ALIAS-1`'s seventeen and `ALIAS-3` publish functions that already run: the card and
CD-ROM entry points are reached by the boot self-test through their device tables, and
`openStandardDescriptors` runs on every boot inside `C0(12h)`. What is *not* covered by
any of that is the table wiring — the same `SELF-9`-shaped gap as `KMEM-8`'s — so this
group's verification is a self-test step that calls one of each through its A0 number and
compares against the same call made through the device.

`ALIAS-2` is new code with no caller. It is pure and takes a struct pointer, so `tests/`
covers it completely.

`ALIAS-4` is a link-time property and belongs to `checkimage.py` (`ALIAS-4b`); no
run-time step can distinguish `0` from `-1` without a caller, and inventing one would be
testing the test.

## Requirements summary

| ID | Requirement |
| --- | --- |
| ALIAS-1 | `A0(5Bh)`-`A0(6Eh)` publish the three device drivers' entry points. |
| ALIAS-1a | The published signature is the device's, unwrapped. |
| ALIAS-1b | One implementation per entry point, ROM-resident, reached two ways. |
| ALIAS-2 | `A0(6Fh)` clears the file control block's error word and returns `0`. |
| ALIAS-3 | `C0(13h)` is `CON-5`'s `openStandardDescriptors`. |
| ALIAS-4 | A second stub returning `0`, for slots the reference fills with a working do-nothing. |
| ALIAS-4a | The fifty-one slots that get it. |
| ALIAS-4b | `checkimage.py` pins both stub assignments. |
| ALIAS-5 | The reserved, null and deferred slots keep `syscallUnimplemented`. |
| ALIAS-6 | A self-test step for the wiring; `tests/` for `ALIAS-2`; `checkimage` for `ALIAS-4`. |
