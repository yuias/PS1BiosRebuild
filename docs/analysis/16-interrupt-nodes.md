# Analysis: The Timer and VBLANK Interrupt Nodes

Covers `C0(00h)` and the four chain nodes it registers — the only interrupt handling the
reference installs by default.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1508 0x15d8   # C0(00h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1794 0x1920   # the four verifiers
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1920 0x1a00   # the four handlers
```

## Identification

| Slot | Kernel address | Function |
| --- | --- | --- |
| `C0(00h)` | `0x1508` | `EnqueueTimerAndVblankIrqs(priority)` |
| — | `0x6D58` | the four chain nodes, `0x10` apart |
| — | `0x6D40` | pointer to the interrupt registers, `0x1F801070` |
| — | `0x6D44` | pointer to the root counters, `0x1F801100` |
| — | `0x8600` | four per-source enable flags, one word each |

## The nodes are 16 bytes apart, not 12

`C0(00h)` walks the array from `0x6D58` to `0x6D98` in steps of `0x10`, so four nodes.
A node is `{next, handler, verifier}` — twelve bytes — and the fourth word is padding:

```
node 0 @ 0x6D58: next=0 handler=0x1920 verifier=0x1794 pad=0
node 1 @ 0x6D68: next=0 handler=0x1958 verifier=0x17F4 pad=0
node 2 @ 0x6D78: next=0 handler=0x1990 verifier=0x1858 pad=0
node 3 @ 0x6D88: next=0 handler=0x19C8 verifier=0x18BC pad=0
```

Unlike the syscall node, these have **both** a verifier and a handler. So the chain
format's two-function split is used properly here: the verifier decides, the handler
acts.

## `C0(00h)`

```
regs = *(0x6D40)                        # 0x1F801070
*(regs + 4) &= ~0x71                    # I_MASK: clear bits 0, 4, 5 and 6
delay()                                 # 0x27A0
for (i = 0; i < 4; ++i) {
    *(0x8600 + i * 4) = 1               # enable this source
    SysEnqIntRP(priority, &node[i])
}
counters = *(0x6D44)                    # 0x1F801100
for (i = 0; i < 3; ++i) {               # three root counters, 0x10 apart
    delay(); counters[i].mode   = 0
             counters[i].target = 0
    delay(); counters[i].count  = 0
}
```

`~0x71` clears I_MASK bits 0, 4, 5 and 6 — VBLANK and the three timers. So the sources
are **masked off before their handlers are registered**, which is the right order: a
pending interrupt cannot fire into a half-built chain.

Nothing here re-enables them. Whatever wants a timer running has to set its own I_MASK
bit afterwards.

The three root counters are cleared mode-and-target first, then count, with a delay
routine (`0x27A0`) between the writes — these are peripheral registers whose accesses
need spacing.

## The four sources

Extracted from each verifier's `andi` mask and each handler's acknowledge word:

| Node | I_STAT / I_MASK bit | Source | Event class | Spec | Enable flag |
| --- | --- | --- | --- | --- | --- |
| 0 | `0x10` (bit 4) | Timer 0 | `0xF2000000` | 2 | `0x8600` |
| 1 | `0x20` (bit 5) | Timer 1 | `0xF2000001` | 2 | `0x8604` |
| 2 | `0x40` (bit 6) | Timer 2 | `0xF2000002` | 2 | `0x8608` |
| 3 | `0x01` (bit 0) | VBLANK | `0xF2000003` | 2 | `0x860C` |

**VBLANK is reported as root counter 3.** The class numbering treats it as a fourth
counter rather than giving it a class of its own, which matches the platform's habit of
calling it `RCnt3`.

All four use spec `2`.

## The verifiers

```
regs = *(0x6D40)
if (!(regs[I_MASK] & bit)) return 0     # masked -> not mine
if (!(regs[I_STAT] & bit)) return 0     # not pending -> not mine
DeliverEvent(class, 2)
return 1
```

**I_MASK is checked before I_STAT.** A source that is pending but masked is not claimed,
so masking really suppresses handling rather than merely suppressing the CPU-level
interrupt. Checking only I_STAT would let a masked source be serviced whenever some other
source raised the line.

The verifier is where the event is delivered, not the handler.

## The handlers

```
if (*(0x8600 + i * 4) == 0) return      # this source disabled -> leave it alone
regs = *(0x6D40)
regs[I_STAT] = ~bit                     # acknowledge
ReturnFromException()                   # does not return
```

### Acknowledging writes a word with the bit *clear*

`I_STAT` bits are cleared by writing `0` to them; writing `1` preserves. So
`I_STAT = ~bit` clears exactly this source's bit and leaves every other pending bit
alone. Writing `bit` instead — the intuitive thing — would clear everything *except* this
source.

### The handler also ends in `ReturnFromException`

Like the syscall verifier, it does not return to the chain walk. So when a handler claims
an interrupt, the remaining nodes are not consulted **even if their sources are also
pending**.

That is not a bug. The acknowledged source's bit is cleared while the others stay set, so
the CPU-level interrupt is still asserted and the next exception picks up the next
source. Simultaneous interrupts are serviced one exception at a time.

### The enable flag gates the handler, not the verifier

The flag at `0x8600 + i * 4` is checked only in the handler. So a disabled source still
has its event delivered by the verifier, and then the handler returns without
acknowledging — which leaves the interrupt asserted.

Recorded as observed. It reads like the flag is intended for a caller that wants to take
over acknowledging a source itself, rather than as an on/off switch.

> Confirmed in `docs/analysis/18-root-counters.md`: `C0(0Ah)` `ChangeClearRCnt` is the
> public setter for this table, and its name says the flag controls whether the handler
> *clears* that counter.

## What this leaves

`DeliverEvent` is `B0(07h)` and is not analysed, so the delivery step cannot be
implemented yet. Registering the nodes is still worth doing without it: the acknowledge is
what stops an enabled interrupt from re-firing forever, so with these nodes a machine with
a timer running keeps executing, where without them it would wedge on the first tick.
