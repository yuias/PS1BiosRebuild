# Specification: The CD-ROM's Interrupt Plumbing

Derived from `docs/analysis/44-cdrom-interrupts.md`. Group 1 of the CD-ROM
(`docs/analysis/43-cdrom-survey.md`): the two chain nodes, `A0(A2h)`/`A0(A3h)`,
`A0(90h)`-`A0(93h)` and `A0(9Eh)`.

It is the whole of the subsystem's hardware surface, and nothing else in it touches a
register.

## CDI-1: Six slots

| Slot | Name here | What |
| --- | --- | --- |
| `A0(A2h)` | `psxEnqueueCdIntr` | register both chain nodes |
| `A0(A3h)` | `psxDequeueCdIntr` | remove both |
| `A0(90h)` | `psxCdIrqVerifier` | the drive's verifier, and the five-way dispatch |
| `A0(91h)` | `psxCdDmaIrqVerifier` | the DMA's verifier |
| `A0(92h)` | `psxCdIrqHandler` | acknowledge the drive, conditionally |
| `A0(93h)` | `psxCdDmaIrqHandler` | acknowledge the DMA, conditionally |
| `A0(9Eh)` | `psxSetCdIrqAutoAck` | the switch the two handlers test |

## CDI-2: The registers, and where they come from

The reference keeps ten pointers in ROM data and loads one before every access. Ours are
constants behind an accessor, for `SIO-13`'s reason: the addresses are the part, and a host
test has to be able to answer for them.

| Name | Address |
| --- | --- |
| `kPsxCdIndex` | `0x1F801800` |
| `kPsxCdReg1` | `0x1F801801` |
| `kPsxCdReg2` | `0x1F801802` |
| `kPsxCdReg3` | `0x1F801803` |
| `kPsxDicr` | `0x1F8010F4` |
| `kPsxIStat` | `0x1F801070`, with `I_MASK` at `+4` |

`0x1F801801`-`0x1F801803` mean different things per index, which is why they are named after
their offsets rather than after a function.

## CDI-3: Two nodes, on chain `0`

```
psxEnqueueCdIntr():
    node[0] = {next: null, handler: psxCdIrqHandler,    verifier: psxCdIrqVerifier}
    psxRomSysEnqIntRP(0, &node[0])
    node[1] = {next: null, handler: psxCdDmaIrqHandler, verifier: psxCdDmaIrqVerifier}
    psxRomSysEnqIntRP(0, &node[1])
```

- **Chain `0`.** The memory card uses chain `2` and the default interrupt node chain `3`,
  so the CD's nodes are walked first. Nothing else in the project uses chain `0`.
- **Neither call deregisters first**, so a second `psxEnqueueCdIntr` enqueues both nodes a
  second time and the chain then contains each twice. `CARD-5`'s `StartCard` is idempotent
  and this is not. Reproduced.

## CDI-4: The drive's verifier

```
psxCdIrqVerifier():
    if ((I_MASK & 0x04) == 0) return 0
    g_lastStatus = I_STAT
    if ((I_STAT & 0x04) == 0) return 0

    cd[Index] = 1
    flags = cd[Reg3]
    cause = flags & 0x07
    extra = flags & 0x18
    if (cause != 0) { cd[Index] = 1; cd[Reg3] = 7; settle() }
    if (extra != 0) { cd[Index] = 1; cd[Reg3] = extra; settle() }
    if (cause - 1 < 5) dispatch(cause)
    return 1
```

- **`I_MASK` first**, so a masked interrupt does not even reach `g_lastStatus`.
- **`g_lastStatus` is the whole of `I_STAT`**, written before the source test, so it holds
  every pending source rather than the CD's bit.
- **One read, two fields.** `cause` and `extra` come from the same byte, so the second
  acknowledge writes a value read before the first landed.
- **The verifier claims the interrupt on every path past the source test**, including a
  `cause` of `0`, `6` or `7`, which dispatch to nothing at all.
- Causes `1`-`5` are the drive's own numbering; what the five do is group 2's, and until it
  lands `CDI-9`'s stub stands in.

### CDI-4a: `settle()` is four stores to address zero

The reference's delay between an acknowledge and the next register access is four word
stores to address `0x00000000`, leaving `3` there — the TLB-refill vector, which this
machine has no TLB to use.

The delay is the point and the address is not an object, so this is target-only: the shim
does what the reference does, and `tests/` substitutes a counter. Same split as `SIO-13a`'s
register accesses and `DLV-7`'s callback — a host cannot make the store meaningfully, and
the decision belongs in one place rather than inside the logic.

## CDI-5: The DMA's verifier

```
psxCdDmaIrqVerifier():
    if ((I_MASK & 0x08) == 0) return 0
    g_lastStatus = I_STAT
    if ((I_STAT & 0x08) == 0) return 0
    DICR = (DICR & 0x00FFFFFF) | 0x88000000
    if (--g_sectorsLeft == 0) psxRomDeliverEvent(kPsxCdEventClass, 0x0010)
    g_dmaBusy = 0
    return 1
```

- **`0x88000000`** is the master interrupt flag and channel 3's; the low 24 bits, which
  hold the enables, are preserved.
- **Spec `0x0010` means "the transfer has finished"**, not "a sector arrived" — the count
  reaches zero once per request. It is the first of the five specs the file system opens
  on class `0xF0000003`.
- **The count is decremented before the test**, so a DMA interrupt arriving with the count
  already at zero wraps it and the event is then `0xFFFFFFFF` interrupts away. Reproduced;
  the result is observable and the arithmetic is defined.

## CDI-6: The handler halves, and the switch

```
psxCdIrqHandler(unused):
    if (g_autoAck[0] == 0) return
    I_STAT = ~0x04
    psxRomReturnFromException()

psxCdDmaIrqHandler(unused):
    if (g_autoAck[1] == 0) return
    I_STAT = ~0x08
    psxRomReturnFromException()
```

**With the flag clear the interrupt is claimed and never acknowledged.** The verifier has
already returned `1`; the handler returns normally, so the exception continues with the
source still asserted. This is `IRQ-8`'s opt-in acknowledge built a second time, per node,
for one device — and both flags start at zero, so a freshly enqueued driver acknowledges
nothing until something turns them on (group 2).

### CDI-6a: `A0(9Eh)` swaps one and returns the old value

```
psxSetCdIrqAutoAck(which, value):
    if (which < 0 || which > 1) return 0
    old = g_autoAck[which]; g_autoAck[which] = value; return old
```

The bound is ours. The reference indexes a two-word array with no check at all, which is
an out-of-range read and write — undefined behaviour, so `HEAP-0` stops there. `DEFI-4`'s
`psxSetIrqAutoAck` does check, and this is the same function one layer down.

## CDI-7: Enabling the drive's five causes

```
psxCdEnableIrqs():
    cd[Index] = 1
    cd[Reg2] = 0x1F
```

Index `1`'s `0x1F801802` is the interrupt enable register and `0x1F` is all five causes.
Group 2 calls it; it is specified here because it is a register access.

## CDI-8: The event class

`0xF0000003`, which `DEFI`'s table already calls the CD-ROM's. So the default interrupt
node's report and the driver's own delivery name the same class — the difference being that
the driver claims the interrupt, so `C0(0Ch)`'s node never sees it once `A0(A2h)` has run.

## CDI-9: The five causes are stubbed

`psxCdOnInterrupt(cause)` is one function with a five-way switch and nothing behind it.
Group 2 fills it. Until then the dispatch is observable — a test can see which cause a
given flag byte selects — and nothing acts on it.

This is the same shape `FILE-2b`'s stub and `PROTO-8`'s slots had, and `DIR-4a` is the
warning that goes with it: "nothing reads it" is a claim about code that does not exist
yet.

## CDI-10: Target-only surface

`src/boot/cdrom_rom_shim.cpp`, matching `card_dir_rom_shim.cpp`:

- the six register accessors,
- `settle()`,
- `psxRomSysEnqIntRP`/`psxRomSysDeqIntRP` (`C0(02h)`/`C0(03h)`) and
  `psxRomReturnFromException` (`B0(17h)`), which are kernel functions reached from ROM
  code through their vectors (`SYS-11b`).

`psxRomDeliverEvent` already exists for the memory card and is reused.

Everything else — the flag arithmetic, the dispatch, the countdown, the auto-acknowledge
pair — is portable and host-tested.

## CDI-11: What the self-test can add

Nothing *yet*, but not for the reason this requirement first gave. It said the emulator has
no CD-ROM; measured, it has one — `docs/emulator-harness.md` §5b records the register reads,
and `-iso` even attaches a CUE+BIN. The drive is emulated well enough to read as an idle
controller rather than as a hole in the address map.

What is missing is something to run: a verifier only fires on an interrupt, and nothing
raises one until a command is issued (group 2). So this group's self-test contribution is
still nothing, and group 2's is the first step in the project that can check a device's
register sequence against something other than `tests/`' own fake.

What `checkimage` gains here is seven more pinned slots.

## Requirements summary

| ID | Requirement |
| --- | --- |
| CDI-1 | Six A0 slots. |
| CDI-2 | Ten register addresses; the reference keeps them in a ROM pointer table. |
| CDI-3 | Two chain nodes on chain `0`, and enqueueing twice enqueues twice. |
| CDI-4 | The drive's verifier: mask, source, one read of two fields, two acknowledges, a five-way dispatch. |
| CDI-4a | The settle delay is four stores to address zero, and is target-only. |
| CDI-5 | The DMA's verifier acknowledges `DICR` and counts sectors down to one event. |
| CDI-6 | Both handler halves are conditional on an auto-acknowledge flag that starts clear. |
| CDI-6a | `A0(9Eh)` swaps one flag and returns the old; the bound is ours. |
| CDI-7 | Enabling the drive's interrupts is index `1` and `0x1F`. |
| CDI-8 | The class is `0xF0000003`, the same one `C0(0Ch)` reports. |
| CDI-9 | The five causes are a stub until group 2. |
| CDI-10 | The registers, the settle and three vector crossings are target-only. |
| CDI-11 | The self-test gains nothing until a command exists -- but the emulator *does* have a drive. |
