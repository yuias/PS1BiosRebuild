# Specification: The Timer and VBLANK Interrupt Nodes

Derived from `docs/analysis/16-interrupt-nodes.md`.

## IRQ-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(00h)` | `EnqueueTimerAndVblankIrqs` | `void (int32_t priority)` |

The four verifiers and handlers are reached only through the chain nodes.

## IRQ-2: Registers

| Address | Register |
| --- | --- |
| `0x1F801070` | `I_STAT` |
| `0x1F801074` | `I_MASK` |
| `0x1F801100` + `i * 0x10` | root counter `i`, three of them |

## IRQ-3: The four sources

| Node | Bit | Source | Event class | Spec |
| --- | --- | --- | --- | --- |
| 0 | `0x10` | Timer 0 | `0xF2000000` | 2 |
| 1 | `0x20` | Timer 1 | `0xF2000001` | 2 |
| 2 | `0x40` | Timer 2 | `0xF2000002` | 2 |
| 3 | `0x01` | VBLANK | `0xF2000003` | 2 |

VBLANK is reported as class `0xF2000003` — the numbering treats it as a fourth root
counter rather than giving it a class of its own.

## IRQ-4: `C0(00h)`

In this order:

1. Clear I_MASK bits 0, 4, 5 and 6.
2. Set all four enable flags.
3. Register all four nodes in the given chain.
4. Zero the three root counters: mode and target first, then count.

**Masking comes before registration.** A pending interrupt must not be able to fire into a
half-built chain.

`C0(00h)` does not re-enable anything. Whatever wants a timer running sets its own I_MASK
bit afterwards, which is why a freshly booted machine takes no timer interrupts.

The reference spaces the root-counter writes with a delay routine because they are
peripheral registers. Our implementation writes them as `volatile`, which orders them but
does not insert delay; if an emulator or real hardware turns out to need the spacing, that
is where to add it.

## IRQ-5: Verifiers

```
if (!(I_MASK & bit)) return 0
if (!(I_STAT & bit)) return 0
DeliverEvent(class, 2)
return 1
```

**I_MASK is tested before I_STAT, and both must hold.** Testing only I_STAT would service a
masked source whenever some other source raised the interrupt line, which defeats the
point of the mask.

The event is delivered from the verifier, not the handler.

## IRQ-6: Handlers

```
if (enable_flag == 0) return
I_STAT = ~bit
ReturnFromException()          // does not return
```

### IRQ-6a: Acknowledge by writing the bit clear

`I_STAT` bits are cleared by writing `0` and preserved by writing `1`. So the acknowledge
is `I_STAT = ~bit`, which clears this source and leaves every other pending bit set.

Writing `bit` instead — the intuitive reading — clears every source **except** this one.
That is the single most damaging mistake available in this group, so it is stated
explicitly.

### IRQ-6b: The handler does not return to the chain walk

Like the syscall path (`SYSC-9`), a claimed interrupt resumes the thread directly, so
later nodes are not consulted even when their sources are also pending.

Correct because the acknowledged bit is cleared while the others remain set: the CPU-level
interrupt stays asserted and the next exception services the next source. Simultaneous
interrupts are handled one exception at a time, not one pass at a time.

### IRQ-6c: The enable flag gates only the handler

The flag is checked in the handler, not the verifier. A disabled source therefore still has
its event delivered and then goes **unacknowledged**, leaving the interrupt asserted.

Reproduced as observed. It reads as a hook for a caller that wants to acknowledge a source
itself rather than as an on/off switch.

That reading is now established: the flag has a public setter, `ChangeClearRCnt`
(`C0(0Ah)`), whose name says it controls whether the handler *clears* that counter. See
`docs/spec/16-root-counters.md`, `RCNT-9` — which is also where the flag array now lives.
The behaviour here is unchanged.

## IRQ-7: The delivery

`B0(07h)` is `docs/spec/15-deliver-event.md`. The verifier delivers before it returns 1,
and therefore before the handler acknowledges `I_STAT` — see `DLV-8`.

The two halves are independent and were built in that order on purpose: the acknowledge is
what stops an enabled interrupt from re-firing immediately, so these nodes bought interrupt
*survival* before `DeliverEvent` existed and interrupt *notification* once it did.

`IRQ-6c` is unaffected. A disabled source is gated in the handler, not the verifier, so it
still has its event delivered and then still goes unacknowledged.

## IRQ-7a: These are not the only sources

`C0(0Ch)` registers a second node covering all eleven `I_STAT` bits, including the four
here. A timer tick therefore produces two deliveries under two class families — see
`docs/spec/19-default-interrupts.md`, `DEFI-7`.

## IRQ-8: Host-testable core, target-only registers

Same split as `SYSC-12`. The decision — which source, is it masked, is it pending, what to
acknowledge — is portable and takes the register values as arguments. The shim reads and
writes the real registers.

## Requirements summary

| ID | Requirement |
| --- | --- |
| IRQ-1 | `C0(00h)` registers four nodes. |
| IRQ-2 | `I_STAT`/`I_MASK` at `0x1F801070`/`0x1F801074`; three root counters from `0x1F801100`. |
| IRQ-3 | Four sources with the listed bits, classes and spec 2; VBLANK is class `0xF2000003`. |
| IRQ-4 | Mask before registering; do not re-enable; zero the counters mode/target then count. |
| IRQ-5 | Verifier requires both I_MASK and I_STAT set, then delivers the event. |
| IRQ-6a | Acknowledge with `I_STAT = ~bit`, never `I_STAT = bit`. |
| IRQ-6b | A claimed interrupt resumes directly; later nodes are not consulted. |
| IRQ-6c | The enable flag gates the handler only, so a disabled source goes unacknowledged; `RCNT-9` is its setter. |
| IRQ-7 | The verifier delivers the event before returning 1, so before the acknowledge. |
| IRQ-7a | `C0(0Ch)`'s node covers these sources too, under a second class family. |
| IRQ-8 | Portable decision core; the shim touches the registers. |
