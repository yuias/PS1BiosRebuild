# Specification: `DeliverEvent`

Derived from `docs/analysis/17-deliver-event.md`. This is the function the syscall fault
path and all four interrupt nodes were built around, so landing it turns three "not
available yet" clauses into working notifications.

`docs/spec/11-event-descriptors.md` said this would be specified with the thread layer.
It is not: `DeliverEvent` never touches a TCB. Neither does `WaitEvent` — see
`docs/spec/17-wait-and-undeliver.md`.

## DLV-1: Slot

| Slot | Name | Signature |
| --- | --- | --- |
| `B0(07h)` | `DeliverEvent` | `void (int32_t class_, int32_t spec)` |

`void` is deliberate. The reference assigns `$v0` on no path — what it holds on return is
whatever the last table read left there — so there is no result to reproduce and none to
invent.

## DLV-2: Which descriptors match

The whole table is walked, using `EVT-2`'s sizing rules unchanged: the byte count at
`*(0x124)` is divided by `0x1C`, and a ragged size truncates.

A descriptor is a match when **all three** hold, each compared for exact equality:

```
d->status == 0x2000        # enabled
d->class  == class
d->spec   == spec
```

Status is tested first, which is what makes free (`0x0000`), disabled (`0x1000`) and
already-delivered (`0x4000`) descriptors invisible.

### DLV-2a: Deliveries do not queue

Because `0x4000` fails the status test, **delivering to an already-delivered descriptor
does nothing at all.** There is no counter and no queue; the second and subsequent
deliveries are lost until `TestEvent` returns the descriptor to `0x2000`.

Stating it because a pending-count is the obvious "improvement" here and it would be
wrong: software written for this platform cannot distinguish one tick from five, and code
that polls with `TestEvent` is built on that.

## DLV-3: `mode` is a two-way split

| `mode` | Effect |
| --- | --- |
| `0x1000` | call `d->func`; **`status` is not changed** |
| `0x2000` | `status = 0x4000`; nothing is called |
| any other value | the descriptor matched, and then nothing happens |

There is no third case. A callback / interrupt / exception three-way distinction does not
exist in this function; the exception-flavoured value in the kernel (`0xF0000010`) is a
*class*, not a mode.

The fall-through must stay silent — no default branch, no error, no status change. An
event opened with an unrecognised mode is simply undeliverable, and nothing reports it.

`0x1000` and `0x2000` are also the disabled and enabled *status* values (`EVT-4`). The
meanings are unrelated and the constants must not be shared in the implementation.

## DLV-4: Callback mode

```
if (d->func == 0) skip
d->func()
```

- **No arguments.** The reference sets none up. `$a0`/`$a1` still happen to hold class and
  spec at the first call, but a callback may clobber them, so that is not an interface and
  must not be relied on or documented as one.
- **A null `func` is skipped**, not jumped to.
- **The return value is discarded.**
- **`status` stays `0x2000`.** A callback-mode descriptor is therefore never visible to
  `TestEvent`: callback and polling are mutually exclusive per descriptor, fixed by `mode`
  at `OpenEvent` time.
- **The walk continues** at the next descriptor after the callback returns.

## DLV-5: Delivery is a broadcast, and it is not atomic

No early exit. Every matching descriptor fires, so two descriptors registered on the same
class and spec both receive the delivery and may differ in mode.

No critical section is entered and `Status` is not touched. The walk runs at the caller's
interrupt level; both kernel callers happen to be inside an exception with interrupts
already off, but that is the caller's doing.

## DLV-6: The reserved words stay reserved

`EVT-3` presumed `+0x14`/`+0x18` were `DeliverEvent`/`WaitEvent` state. They are not —
no function in the event group addresses them (`docs/analysis/17-deliver-event.md`).

`DeliverEvent` must leave both words alone. This requirement replaces the presumption in
`EVT-3`; the words remain unaccounted for rather than characterised.

## DLV-7: Host-testable, with the callback invocation factored out

`d->func` is a `PsxTargetAddr` — a bare `uint32_t` (`EVT-3`), so calling it means casting
an integer to a function pointer, which is meaningful on the target and not on a 64-bit
host.

Same split as `CHAIN-7` and `EVT-8`: the walk is portable and lives with the rest of the
descriptor logic; the call goes through one accessor that the target defines as the cast
and `tests/` defines as a recorder. Every interesting decision — the match conditions, the
mode split, the null-`func` check, the status writes — stays on the portable side.

## DLV-8: The three existing call sites are connected

The specs that select an event and drop it are now completed. No class or spec changes;
only the delivery.

| Site | Class | Spec | Was |
| --- | --- | --- | --- |
| `SYSC-8` — bad syscall number | `0xF0000010` | `0x4000` | selected, dropped |
| `SYSC-10` — fault | `0xF0000010` | `0x1000` | selected, dropped |
| `IRQ-5` — each of the four verifiers | `0xF2000000`-`0xF2000003` | `2` | selected, dropped |

Ordering is fixed by the reference in both places:

- The syscall handler delivers **before** the action — before `ReturnFromException` for a
  bad number, and before the system-error stop for a fault. The `0xFE` POST code of
  `SYSC-10` therefore comes after the delivery, so a callback still runs before the
  machine stops.
- Each interrupt verifier delivers **before returning 1**, and therefore before its
  handler acknowledges `I_STAT`. `IRQ-6c` is unchanged: a disabled source still gets its
  event delivered and still goes unacknowledged.

### DLV-8a: Spec `0` means "no event", not "spec zero"

`psxDispatchException` reports the selected spec through an out-parameter and writes `0`
on the paths that deliver nothing (`SYSC-4`'s interrupt case, and every recognised
syscall number). The reference has no such value — it simply does not reach a
`DeliverEvent` call on those paths — so the shim must treat `0` as "do not deliver"
rather than passing it through.

Passing it through would walk the table and match any descriptor opened on class
`0xF0000010` with spec `0`, on every single syscall. That is a behaviour the console does
not have.

## Requirements summary

| ID | Requirement |
| --- | --- |
| DLV-1 | `B0(07h)`, `void (int32_t, int32_t)`; no return value to reproduce. |
| DLV-2 | Match on status `0x2000`, then class, then spec — all exact equality. |
| DLV-2a | A delivered descriptor is skipped; deliveries do not queue or count. |
| DLV-3 | `mode` `0x1000` calls, `0x2000` marks, anything else is silently ignored. |
| DLV-4 | Callback takes no arguments, null is skipped, `status` is left enabled. |
| DLV-5 | Every match fires; no early exit, no critical section. |
| DLV-6 | `+0x14`/`+0x18` untouched; supersedes `EVT-3`'s presumption about them. |
| DLV-7 | Portable walk; the callback call goes through a per-configuration accessor. |
| DLV-8 | `SYSC-8`, `SYSC-10` and `IRQ-5` deliver for real, in the reference's order. |
| DLV-8a | Spec `0` from the syscall core means "no event"; do not deliver it. |
