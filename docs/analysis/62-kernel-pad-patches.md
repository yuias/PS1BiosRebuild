# The Kernel Patches libpad Applies at Run Time

Why Ace Combat 2 (`SLPS-00830`) crashes our image at its pad init, measured to the
instruction; what its libraries actually write into kernel RAM; where the retail kernel
*expects* to be written; and the machinery the reference keeps for being patched that
groups 52-54 never read because nothing in the five entry points reaches it.

This is the analysis behind `docs/spec/47-kernel-patch-surface.md`.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0xc80  0xd40    # C0(06h), pre-patch
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6370 0x6480   # install helpers + X
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6590 0x65d0   # X's two exits
tools/romdis.py assets/SCPH-7000.bin $K --range 0x4c54 0x4c70   # B+884h / B+894h
```

The game-side evidence is a RAM dump of the game's own code, taken on our image at the
crash (§1) and disassembled at its load address:

```sh
tools/romdis.py game.bin --vma 0x801c8000 --range 0x801dbf18 0x801dbfa4  # PadInit
tools/romdis.py game.bin --vma 0x801c8000 --range 0x801dc278 0x801dc2e0  # patcher A
tools/romdis.py game.bin --vma 0x801c8000 --range 0x801d8dac 0x801d8e50  # patcher B
tools/romdis.py game.bin --vma 0x801c8000 --range 0x801d3680 0x801d3800  # hooks
```

---

## 1. The crash, and what it turned out to be

The shipping build boots the disc to its pad init and dies:

```
pad: type accepted
Encountered reserved opcode from 0x00000000, firing an exception
```

Chased with PCSX-Redux `-debugger` Lua breakpoints (`Exec` at 0, `Write` watches), the
trail is: `psxSetupPad` runs with garbage in its saved registers, the pad globals come
out as `g_buffer = {2, 0x801E4D78}`, `g_updateDest = 8`, the first VBLANK poll writes
pad response bytes over address 0, and the exception path jumps to an EPC slot nothing
wrote. None of that is the defect. Diffing the crashed RAM against the built ELF's
`.kernel` section finds the cause: **two regions of kernel code had been overwritten by
the game before any of it ran** —

| Ours, patched | Landed in |
| --- | --- |
| `0x0AE0..0x0B17` | `kernelExceptionHandler + 0x00..0x37` |
| `0x59F0..0x5A1B` | `psxInitPad + 0x08` — eleven words of NOP |

`psxInitPad + 0x08` is the prologue: the `$s` saves and the argument moves. NOPing
eleven words there is what produced every downstream symptom.

## 2. The game patches by table entry plus fixed offset

The patch routines derive every address from what our own kernel publishes. There are
no hardcoded kernel addresses in the game and no signature checks — the offsets *are*
the interface. Two anchors:

- **B** = the `B0(5Bh) ChangeClearPad` entry, read via `B0(57h) GetB0Table` —
  `lw $2, 0x16C($2)` (game `0x801DC294`).
- **E** = the `C0(06h) ExceptionHandler` entry, read via `B0(56h) GetC0Table` —
  `lw $2, 0x18($2)` (game `0x801D8DD0`).

What the game does with them, in its PadInit order (game `0x801DBF18`):

| # | Operation | Site | Game code |
| --- | --- | --- | --- |
| 1 | NOP 11 words | `B + 0x594` | `0x801DC2B4` loop |
| 2 | save two function pointers, called directly later | `B + 0x884`, `B + 0x894` | `0x801DC29C` |
| 3 | copy a 14-word exception prologue | `E + 0x00..0x37` | `0x801D8DDC` loop, template `0x801D8E14` |
| 4 | `FlushCache` | — | `A0(44h)` |
| 5 | register its own node, priority 1 | — | `C0(03h)` then `C0(02h)` |
| 6 | `OutdatedPadInitPad(0x20000001, dest)` | — | `B0(15h)` |
| 7 | read the `lui/addiu` pair at `E + 0x70/0x74` back, call the address **X** it encodes, then overwrite `X + 0x28..0x3B` with a jump into game code | `X + 0x28` | `0x801D36DC` |
| 8 | write a 5-word `jalr` detour, preserving the displaced original word *into its own trampoline* | `B + 0x9C8` | `0x801D3794` |

Step 7 is the subtle one: the pair it reads at `E + 0x70` is not the game's — **the
kernel itself writes it** during step 6 (§4). Step 8's displaced word gets executed
inside the game's hook, so whatever instruction sits at `B + 0x9C8` must be
position-independent. The game also carries an uninstaller that writes NOPs back over
`E + 0x70` (template of zeros at `0x801D388C`).

Writer attribution was measured, not inferred: `Write` breakpoints on each retail site
name the storing PC — sites 1, 3, 7, 8 are game stores; the `E + 0x70` pair is a kernel
store (PC `0x63EC`). `A0(44h)`'s cache-isolated stores also trip write watches on this
emulator; first-hit logs blame `0xBFC019xx` for writes the flush never made. Filter by
final value, not first hit.

## 3. What the retail kernel keeps at those offsets

With retail `B = 0x43D0`, `E = 0xC80` (`SCPH-7000`):

- **`E + 0x00..0x0F`**: four NOPs. The prologue proper starts at `+ 0x10`:
  `k0 = 0x100; k0 = [k0+8]; k0 = [k0]; k0 += 8` — the PCB pointer at `0x108`, the
  current TCB, the register block — then `$at,$v0,$v1,$ra` into `+4/+8/+0xC/+0x7C(k0)`,
  `jal 0xEA0` at `+ 0x38` (Cause/EPC helper), the GTE-skip check, EPC stored at
  `k0 + 0x80` by `+ 0x6C`. The game's 14-word copy (step 3) writes the *same prologue
  shifted to `+ 0x08`* plus `mfc0 $2, Cause; nop` at `+ 0x30` — on retail v4.0 it is a
  semantic no-op. It exists to normalise older kernels; the value for us is that the
  **post-patch image is a fixed point**: an entry already laid out that way is patched
  onto itself.
- **`E + 0x70..0xAC`**: NOPs, fallen through between the EPC store and the bulk
  register saves at `+ 0xB0`. This is deliberate patch slack, and the kernel's own
  pad-start fills `+ 0x70..0x7B` (§4).
- **`B + 0x594`** (`0x4964`): eleven words inside the chain-node handler of analysis
  `53` — the block that writes `0x2002/0x0002` to the SIO control and makes the
  `jal 0x445C` call with `$a0 = 0xA`. Removing it is the point of the patch: the game
  supplies its own SIO handling and wants the kernel's out of the way. The block is
  branch-free into and out of; NOPing it leaves a straight fall-through.
- **`B + 0x884` / `B + 0x894`** (`0x4C54/0x4C64`): two-instruction leaves —
  `[0x74B8] = 1` / `[0x74B8] = 0`, the store in the `jr $ra` delay slot. `[0x74B8]` is
  analysis `53`'s enable flag for the handler's pad half. The game flips the kernel
  poll off and on around its own transfers by calling these directly.
- **`B + 0x9C8`** (`0x4D98`): inside the transfer path, `lhu $15, 0xA($3)` — a SIO
  control read, position-independent, exactly one word before read-modify-write code
  the game replaces wholesale.

## 4. The reference expects to be patched: the machinery groups 52-54 missed

`0x63BC..0x65CC` — past `B0(16h)`'s body, reached only by fall-through and the
installed hook, which is why the five-entry-point survey never read it:

- `0x6380`: `[0x75C0] = 1; return` — arm.
- `0x6390`: disarm, then store `$a0/$a1/$a2` to `0x75C4/0x75C8/0x75CC` — the outdated
  driver's destination buffers.
- `0x63BC`: disarm and **copy four words from `0x6408` over `E + 0x70`**:
  `lui $2, %hi(X); addiu $2, %lo(X); jalr $2; nop` with `X = 0x641C`. This is the
  kernel patching its own exception handler on the `B0(15h)` path — the pair the game
  reads back in step 7.
- **`X = 0x641C`**, the pad exception routine, whose layout is the contract:

  | Offset | Retail content | Why it is load-bearing |
  | --- | --- | --- |
  | `+ 0x00..0x0B` | `[0x75C0]` armed? else exit | |
  | `+ 0x08` | `$3 = 0x1F800000` | the game's hook assumes `$3` on entry |
  | `+ 0x14..0x27` | `I_STAT` bit 7 set? else exit | |
  | `+ 0x28..0x37` | `I_MASK` bit 7 set? else exit | **the five words the game replaces** |
  | `+ 0x3C` | deliver: read `0x75C8` buffer, drive the port | the hook's resume point |
  | `0x6594` | `jr $ra` | idle exit — the hook returns here via `$ra` |
  | `0x659C` | re-derive TCB, reload `$1..$3,$ra`, `jr` saved EPC | the deliver exit skips the rest of the exception |

  The deliver path clobbers `$k0`, which is legal only because its exit never returns
  to the handler. The idle path touches `$2/$3` alone — both already saved by `E+0x28`.

## 5. The offsets are stable across kernels; the addresses are not

`SCPH-1000`'s kernel differs from `SCPH-7000`'s in bytes and in absolute addresses —
its handler sits `0x30` lower, its pad cluster `0x70` lower. But every anchor-relative
offset is identical, which is what lets one libpad patch every retail console:

```sh
python3 - <<'EOF'
import pathlib, struct
def hits(rom, ws):
    pat = b''.join(struct.pack('<I', w) for w in ws); o, out = -1, []
    while (o := rom.find(pat, o+1)) >= 0: out.append(o)
    return out
r1 = pathlib.Path('assets/SCPH-1000.bin').read_bytes()
r7 = pathlib.Path('assets/SCPH-7000.bin').read_bytes()
for name, ws in [('prologue', [0x241a0100, 0x8f5a0008]),
                 ('B+594h body', [0x24092002, 0x24080002]),
                 ('B+9C8h body', [0x37190012, 0xa479000a])]:
    print(name, [hex(x) for x in hits(r1, ws)], [hex(x) for x in hits(r7, ws)])
EOF
```

The pad-cluster hits differ by exactly `0x70`, the handler hits by exactly `0x30`, and
the table init data confirms the anchors: ROM offset `0x104E0` holds `B` (`0x4360` in
v1.0, `0x43D0` in v4.0) and `0x1018C` holds `E` (`0xC50` / `0xC80`) — same slots, same
relative layout, shifted wholesale.

## 6. Where the same offsets land on our image today

| Derived address | Retail meaning | Ours today |
| --- | --- | --- |
| `E + 0x00..0x37` | prologue, patched to its own image | live entry code, destroyed |
| `E + 0x70` | NOP slack, gets the `jalr X` pair | `kernelExceptionHandler + 0x70`, live code |
| `B + 0x594` | NOP-able SIO block | `psxInitPad + 0x08` — the prologue |
| `B + 0x884` | arm leaf | middle of `send()` |
| `B + 0x894` | disarm leaf | middle of `failPoll()` |
| `B + 0x9C8` | detour site | middle of `psxPutchar` |

Two pieces of luck bound the blast radius so far: our published ToT at `0x100` already
matches retail word-for-word (PCB `0xE1EC`, TCBs `0xE1F4`), and our TCB register block
already uses the retail slot layout — the copied prologue writes `$at/$v0/$v1/$ra`
into the right places even today. Everything else lands in unrelated functions.

## 7. Reproduction

```sh
cmake --build build-nost
pcsx-redux -cli -debugger -logfile boot.log -interpreter \
    -iso assets/SLPS-00830.CUE -bios build-nost/bios.bin -run
```

`game.bin` (the game-code dump the disassemblies above read) is regenerated by breaking
at the fault and writing RAM `0x1C8000..0x1E0FFF`; retail pre/post-patch kernel dumps
come from the same recipe against `SCPH-7000.bin` with the dump triggered at the EXE
entry (`0x801CCBB8`) and again after the pad init. Three emulator behaviours cost real
time and are worth knowing: `Exec` breakpoints fire on the *executed* address (retail
vectors run in kseg0, `0x80000080`, but handlers at their kuseg table values), the
emulator HLE-intercepts the TTY putchar so its address never executes, and stdout is
fully buffered so only `-logfile` or a graceful `PCSX.quit()` shows Lua prints.
