# Specification: The Kernel Patch Surface

What the kernel must keep at the addresses games derive from its published tables and
then write to. Derived in `docs/analysis/62-kernel-pad-patches.md`; the client is any
title using the `PS-X Control PAD Driver Ver 3.0` family (the `B0(15h)` outdated pad
driver — Ace Combat 2, `SLPS-00830`, is the measured instance), and the anchors are:

- **B** — the address published in `B0(5Bh)` (`psxChangeClearPad`)
- **E** — the address published in `C0(06h)` (`kernelExceptionHandler`)
- **X** — the address the kernel itself embeds at `E + 0x70` (`PATCH-4`)

Games write machine code at fixed offsets from these anchors and call other offsets
directly. The offsets are therefore ABI, exactly as the table addresses of `SYS-*` are:
not one of them may drift by a byte, and what sits at each must be *designed to be
overwritten*.

## PATCH-1: The surface is these six sites and nothing else

| Site | Game operation | Kernel obligation |
| --- | --- | --- |
| `E + 0x00..0x37` | overwritten with a fixed 14-word prologue | be that prologue already (`PATCH-2`) |
| `E + 0x70..0x7B` | read back as `lui/addiu/jalr`, later zeroed | kernel installs it; run correctly patched or zeroed (`PATCH-4`) |
| `X + 0x28..0x3B` | replaced by a jump into game code | replaceable check block (`PATCH-5`) |
| `B + 0x594..0x5BF` | eleven words NOPed | removable block (`PATCH-6`) |
| `B + 0x884`, `B + 0x894` | called directly | arm/disarm leaves (`PATCH-7`) |
| `B + 0x9C8..0x9DB` | five-word detour; first word re-executed remotely | detourable site (`PATCH-8`) |

Everything is measured from the *published values*, so the anchors themselves may sit
anywhere; it is the interior distances that are fixed. The reference keeps them stable
from `SCPH-1000` to `SCPH-7000` while moving both anchors (`62` §5), which is the
existence proof that the contract, not the addresses, is what games depend on.

## PATCH-2: The exception entry is byte-fixed for its first 0x38

The game copies in the retail prologue without looking first. The only layout that
survives every ordering — patched before first use, after, or never — is the fixed
point: **our entry is the post-patch image, so the copy writes what is already there.**
These are exact encodings, not semantics:

| `E +` | Word | Meaning |
| --- | --- | --- |
| `0x00` | `00000000` | patch slack |
| `0x04` | `00000000` | |
| `0x08` | `241A0100` | `addiu $k0, $zero, 0x100` |
| `0x0C` | `8F5A0008` | `lw $k0, 8($k0)` — the PCB pointer at `0x108` |
| `0x10` | `00000000` | |
| `0x14` | `8F5A0000` | `lw $k0, 0($k0)` — the current TCB |
| `0x18` | `00000000` | |
| `0x1C` | `235A0008` | `addi $k0, $k0, 8` — the register block |
| `0x20` | `AF410004` | `sw $at, 4($k0)` |
| `0x24` | `AF420008` | `sw $v0, 8($k0)` |
| `0x28` | `AF43000C` | `sw $v1, 0xC($k0)` |
| `0x2C` | `AF5F007C` | `sw $ra, 0x7C($k0)` |
| `0x30` | `40026800` | `mfc0 $v0, Cause` (dead value; part of the copied image) |
| `0x34` | `00000000` | |

This is `EXC-1`'s entry re-slotted, not new behaviour: the ToT publication and the TCB
register layout it stores through are already retail-shaped (`62` §6). The encodings
above force one source change beyond padding: the PCB pointer is reached as
`0x100 + 8`, not as a direct `0x108` constant.

## PATCH-3: The entry's own continuation is position-fixed too

From `E + 0x38` the code is ours, but its positions are constrained by what the game
leaves alone and by where the fall-through must land:

- `E + 0x38`: the `jal` to the Cause/EPC helper (`EXC-2`). The patch never touches it,
  so the target stays free — but the slot must hold that call, because the copied
  prologue falls into it.
- `E + 0x40..0x68`: the ExcCode test and the GTE-skip fixup (`EXC-4`), ending with the
  EPC store at `E + 0x6C`. The current implementation is exactly eleven instructions
  plus the store; this spacing is now load-bearing.
- `E + 0x70..0xAC`: sixteen NOPs, fallen through. `+ 0x70..0x7B` is the hook slot
  (`PATCH-4`); `+ 0x7C` is its delay slot and must remain a NOP; the rest is the slack
  the reference also keeps.
- `E + 0xB0`: the bulk register saves begin. Until this point only `$at/$v0/$v1/$ra`
  and the EPC slot are saved, so nothing before `+ 0xB0` may touch another register —
  the constraint that shaped the retail layout in the first place.

## PATCH-4: The kernel installs — and games remove — the `E + 0x70` hook

On the `B0(15h)` path (`PAD-7`), before the driver is armed, the kernel writes four
words at `E + 0x70`:

```
lui   $v0, %hi(X)
addiu $v0, %lo(X)     # games decode X from this pair -- it must be lui/addiu
jalr  $v0
nop
```

Games read the pair back to locate `X`, and their uninstall writes four zero words over
the site. Both states are legal at any exception: unpatched, the handler falls through
the NOPs; patched, it calls `X` with `$k0` = the register block, `$ra` = `E + 0x80`,
and `$v0/$v1` already saved. `B0(14h) StopPad` does not remove the hook (the reference
leaves it, and its `X` gates itself on its own flag instead — `PATCH-5`).

## PATCH-5: `X`, the pad exception routine, and its two exits

`X` is called on every exception while installed, so it must gate itself and get out
fast. Layout obligations (offsets from `X`):

- `+ 0x00..0x27`: the guards — armed flag, then `I_STAT` bit 7 — each exiting via a
  plain `jr $ra` path on failure. **`$3` must hold `0x1F800000` from `+ 0x08` on**: the
  game's replacement block enters at `+ 0x28` assuming it.
- `+ 0x28..0x3B`: the `I_MASK` bit 7 guard, five words, self-contained: the game
  overwrites all five with a jump to its own code, which either returns through `$ra`
  (idle) or jumps back to `+ 0x3C` (deliver). The fifth word is the guard's branch
  delay slot and must be a NOP — the retail diff shows only four words changing
  because it already is one. Nothing after `+ 0x3C` may depend on values computed
  inside this block.
- `+ 0x3C`: the deliver path — acknowledge the source and return through `$ra`, the
  same way the idle path does, so the chains and the ordinary exception exit run.
  This is a deliberate deviation from the reference, which receives the type-6
  exchange here and leaves through a TCB-restore fast exit: our outdated driver's
  data flows through the frame poll (`PAD-8`), so there is no per-interrupt receive
  engine to run, and returning normally keeps the `SR`/`rfe` bookkeeping correct by
  construction. The game-visible contract — the `+ 0x3C` resume offset and a sane
  continuation for a hook that jumps there — is unchanged. Registers available are
  `$at/$v0/$v1/$ra/$k0/$k1` only, and this path may not clobber `$k0` since it
  returns to the handler.

**Noted, no longer gating** (`docs/analysis/62` §4): the retail deliver exit restores
no `SR` and executes no `rfe`, and whether its deliver body compensates was never
read. Our exit does not copy it, so the question stops blocking; it returns the day
someone implements the per-interrupt receive engine for a client that needs one.

## PATCH-6: `B + 0x594` — eleven removable words

The block of the frame poll that writes the SIO control words and makes the
`ChangeClearPad`-adjacent call (`53`'s handler, `PAD-6`'s tick) sits at exactly
`B + 0x594`, is exactly eleven words, and is branch-free in both directions: control
enters at `+ 0x594` only by fall-through and leaves at `+ 0x5C0` only by fall-through.
Games replace all eleven with NOPs, so the poll must remain correct — the game's own
driver takes over the removed duties — and therefore the block may not contain saves,
restores, or anything a later instruction depends on. No `jal` may target the block:
NOPing its interior must never strand a return.

## PATCH-7: `B + 0x884` and `B + 0x894` — the arm/disarm leaves

Two-instruction functions, called directly by games with interrupts live:

```
B + 0x884:  addiu $t6, $zero, 1        B + 0x894:  jr $ra
            jr    $ra                              sw $zero, %lo(flag)($1)
            sw    $t6, %lo(flag)($1)
```

The flag is the poll gate the frame tick consults (`PAD-4c`'s enable), so a game can
fence the kernel poll off around its own transfers. The exact register split above is
not the contract; the offsets, the leaf-with-delay-slot-store shape (three words then
one word), and the flag's effect are.

## PATCH-8: `B + 0x9C8` — the detour site

Games write five words at `B + 0x9C8` — `lui/addiu/jalr $t0/nop/nop` — after copying
the *original first word* into their own trampoline, where it executes far from home.
Therefore:

- the word at `B + 0x9C8` must be a single position-independent instruction — no
  branch, no jump, not a delay slot, no `$pc`-relative anything;
- the four words after it must be replaceable as a unit: the game's hook performs the
  displaced word plus its own version of their work, then returns to `B + 0x9DC`;
- nothing at or after `B + 0x9DC` may depend on the `$ra` the transfer path arrived
  with: the detour enters the window through a `jalr`, which repoints `$ra` *into the
  window*. The reference is immune because its window sits mid-function; an
  implementation that reaches the window by call must park the return address before
  `B + 0x9C8` and reload it after (measured the hard way — a `jr $ra` at `B + 0x9DC`
  loops on the spot the first time a game's detour runs);
- the site sits in the transfer path (`PAD-6`'s exchange), at the SIO control
  read-modify-write the game wants to own.

## PATCH-9: Implementation shape — one assembly region, asserted

The B-anchored offsets span `0x9DC` bytes of driver interior; compiled C++ cannot pin
them. The game-visible sites — `psxChangeClearPad` at the head, the `PATCH-6` block,
the `PATCH-7` leaves, the `PATCH-8` window, and `X` in the first gap — become one
fixed-layout assembly region (`src/kernel/pad_patch_surface.S`), `.org`-pinned and
NOP-filled between sites exactly as the reference keeps slack, with
`src/link/bios.ld` asserting every anchor distance named in `PATCH-1`. The driver's
logic stays in C++ (`PAD-*` unchanged) and flows through the sites by call: the tick
ends in the `PATCH-6` tail, the exchange strobes through the `PATCH-8` window. The
exception entry stays in `exception_entry.S`, re-slotted per `PATCH-2/3`, its layout
asserted the same way.

`tools/checkimage.py` grows a check that decodes the built image and verifies, for
each site, the exact bytes (`PATCH-2`, the NOP runs) or the structural predicate
(`PATCH-5..8`) — the same class of gate as `SYS-11c`, and cheap enough to never skip.

## PATCH-10: What verifies it

1. `checkimage`'s site checks, above — every build.
2. `runimage.py`'s existing gate — the re-slotted entry and restructured driver must
   not move a single POST code.
3. The measured client: boot `assets/SLPS-00830.CUE` on the shipping build and require
   the TTY to reach the game's steady state (its `VSync: timeout` loop headless) with
   no exception fault — scripted the same way as the analysis reproduction. Tales of
   Phantasia (`SLPS-01770`), which patches nothing, must still boot alongside.

## Requirements summary

| ID | Requirement |
| --- | --- |
| PATCH-1 | The six sites, at fixed offsets from published anchors, are ABI |
| PATCH-2 | Exception entry `E+0x00..0x37` is byte-for-byte the patch's own image |
| PATCH-3 | Entry continuation: helper call at `+0x38`, EPC stored at `+0x6C`, NOPs to `+0xB0` |
| PATCH-4 | Kernel installs the `lui/addiu/jalr X` pair at `E+0x70` on the `B0(15h)` path; both patched and zeroed states run |
| PATCH-5 | `X`: guards, `$3=0x1F800000` by `+0x08`, replaceable block at `+0x28`, deliver resume at `+0x3C`; deliver acknowledges and returns normally, the receive engine stays deferred |
| PATCH-6 | `B+0x594`: eleven branch-free, dependency-free, NOP-able words |
| PATCH-7 | `B+0x884/0x894`: arm/disarm leaves gating the poll |
| PATCH-8 | `B+0x9C8`: relocatable first word, four replaceable followers |
| PATCH-9 | Fixed-layout assembly region + link and checkimage assertions for every offset |
| PATCH-10 | Gates: checkimage, runimage, SLPS-00830 boots, SLPS-01770 still boots |
