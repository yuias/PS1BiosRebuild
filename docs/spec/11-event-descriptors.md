# Specification: Event Descriptors

Derived from `docs/analysis/13-event-descriptors.md`. Covers allocating, releasing and
changing the state of a descriptor. `DeliverEvent` is `docs/spec/15-deliver-event.md`;
`WaitEvent` and `UnDeliverEvent` are `docs/spec/17-wait-and-undeliver.md`.

## EVT-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `C0(04h)` | find a free descriptor | `int32_t ()` |
| `B0(08h)` | `OpenEvent` | `int32_t (int32_t class_, int32_t spec, int32_t mode, void (*func)())` |
| `B0(09h)` | `CloseEvent` | `int32_t (int32_t handle)` |
| `B0(0Bh)` | `TestEvent` | `int32_t (int32_t handle)` |
| `B0(0Ch)` | `EnableEvent` | `int32_t (int32_t handle)` |
| `B0(0Dh)` | `DisableEvent` | `int32_t (int32_t handle)` |

## EVT-2: Table location

| Address | Contents |
| --- | --- |
| `0x00000120` | descriptor table base |
| `0x00000124` | table size **in bytes**, not in descriptors |

Both are ABI: software reads them to walk the table itself.

The byte count is what the reference stores, so the descriptor count is derived by
dividing. A size that is not a whole multiple of the descriptor size truncates — the
trailing partial descriptor is unreachable, not rounded up into existence.

## EVT-3: Descriptor layout

`0x1C` bytes, seven words:

| Offset | Field |
| --- | --- |
| `0x00` | class |
| `0x04` | status |
| `0x08` | spec |
| `0x0C` | mode |
| `0x10` | func |
| `0x14` | reserved — unaccounted for, see `DLV-6` |
| `0x18` | reserved — unaccounted for, see `DLV-6` |

Observable — software indexes the table directly — so both the size and the offsets are
fixed. The two reserved words must be left alone by everything in this group; they are
not cleared on open or close, and a reused descriptor inherits them.

These were presumed to be `DeliverEvent`/`WaitEvent` state. They are not: no function in
the event group addresses either word (`docs/analysis/17-deliver-event.md`). Why the
descriptor is `0x1C` bytes rather than `0x14` is still unestablished.

## EVT-4: Status encoding

| Status | Meaning |
| --- | --- |
| `0x0000` | free |
| `0x1000` | allocated, disabled |
| `0x2000` | enabled |
| `0x4000` | delivered, not yet consumed |

Tested for equality throughout, never as a bit mask, so no other value is meaningful.

**`OpenEvent` leaves the descriptor disabled** (`0x1000`). Nothing fires until
`EnableEvent` is called. This is the single most surprising thing in the group and must
be preserved: opening and enabling in one step would make events fire for code that
opened them expecting to arm them later.

## EVT-5: Handles

`OpenEvent` returns `index | 0xF1000000`. Every other function recovers the index as
`handle & 0xFFFF`.

The tag is not validated. `TestEvent(5)` and `TestEvent(0xF1000005)` behave identically,
and a handle whose low 16 bits exceed the table length indexes past the end. Both are
reproduced: adding validation would reject handles the console accepted.

## EVT-6: Behaviour

```
findFree():     first index whose status is 0x0000, or -1 if none
OpenEvent:      i = findFree(); if (i < 0) return -1
                write class, spec, mode, func; status = 0x1000
                return i | 0xF1000000
CloseEvent:     status = 0x0000; return 1
TestEvent:      if (status != 0x4000) return 0; status = 0x2000; return 1
EnableEvent:    if (status != 0) status = 0x2000; return 1
DisableEvent:   if (status != 0) status = 0x1000; return 1
```

Three consequences worth stating because they are easy to "fix" by accident:

- `CloseEvent`, `EnableEvent` and `DisableEvent` **always return 1**, including when the
  descriptor was free and nothing changed. There is no failure signal to add.
- `EnableEvent` and `DisableEvent` guard on "not free", so they cannot resurrect a
  closed descriptor — but they do not check for anything else.
- `EnableEvent` on a delivered descriptor overwrites `0x4000` with `0x2000`, **discarding
  an unconsumed delivery.** That falls out of the unconditional assignment rather than
  being deliberate, but it is observable and stays.

`OpenEvent` does not clear the two reserved words, so a descriptor reused after
`CloseEvent` starts with the previous owner's values in them.

## EVT-7: Table sizing is ours to choose

The reference's table base and size are established at runtime by an init call, so the
image does not fix a descriptor count. We allocate **16 descriptors**, which is enough
for the driver set and small enough not to matter. This is a policy choice, not a
derived requirement; nothing observable depends on it beyond how many `OpenEvent` calls
succeed.

## EVT-8: Host-testable, with the address read factored out

Same split as `CHAIN-7`: the descriptor logic is portable C++ and the low-memory reads
live in their own translation unit, so `tests/` substitutes its own table.

## Requirements summary

| ID | Requirement |
| --- | --- |
| EVT-1 | Six functions at the listed slots. |
| EVT-2 | Base at `*(0x120)`, size in **bytes** at `*(0x124)`; ragged sizes truncate. |
| EVT-3 | `0x1C`-byte descriptor with the listed offsets; reserved words untouched. |
| EVT-4 | Status is one of four exact values; `OpenEvent` leaves the event disabled. |
| EVT-5 | Handle is `index \| 0xF1000000`; only the low 16 bits are used; no validation. |
| EVT-6 | Behaviour as listed, including the unconditional `1` returns. |
| EVT-7 | 16 descriptors — our choice, not a derived requirement. |
| EVT-8 | Logic in portable C++; low-memory reads in their own unit. |
