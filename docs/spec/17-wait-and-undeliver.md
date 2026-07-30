# Specification: `WaitEvent` and `UnDeliverEvent`

Derived from `docs/analysis/19-wait-and-undeliver.md`. These complete the delivery state
machine `docs/spec/15-deliver-event.md` started: `DeliverEvent` moves a descriptor to
`0x4000`, `WaitEvent` blocks until that happens, `UnDeliverEvent` cancels it.

`docs/spec/11-event-descriptors.md` said `WaitEvent` would be specified with the thread
layer. It is not: like `DeliverEvent`, it never touches a TCB.

## WAIT-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `B0(0Ah)` | `WaitEvent` | `int32_t (int32_t handle)` |
| `B0(20h)` | `UnDeliverEvent` | `void (int32_t class_, int32_t spec)` |

`UnDeliverEvent` is `void` for the same reason `DeliverEvent` is (`DLV-1`): the reference
assigns `$v0` on no path.

## WAIT-2: `WaitEvent`'s state machine

Handle handling is `EVT-5` unchanged — `handle & 0xFFFF`, no validation, no bounds check.

| Entry status | Behaviour |
| --- | --- |
| `0x4000` delivered | consume (`0x2000`), return 1 — **no waiting** |
| `0x2000` enabled | spin until `0x4000`, consume, return 1 |
| `0x1000` disabled | return 0 immediately |
| `0x0000` free | return 0 immediately |

Exact equality throughout, as everywhere in this group.

The consume step is `TestEvent`'s, so `WaitEvent` is "`TestEvent`, but block instead of
reporting 0" — and the disabled and free cases return 0 rather than blocking, which is the
only thing stopping those from hanging. Do not "improve" that into a wait.

## WAIT-3: The spin must re-read memory

The reference re-loads `d->status` at every test site, and the tight loop reloads it on
each iteration. A version that read the status once and looped on the value would never
terminate.

This is not incidental. The status is `0x2000` when the loop is entered and only an
interrupt can change it, so the load is the entire correctness argument. The
implementation must read it through a `volatile` access; a plain field read is licensed to
be hoisted out of the loop and will be at any useful optimisation level.

### WAIT-3a: Checked by decoding the image

Nothing in `tests/` can change the status while the loop runs, so the host tests cannot
reach this. Same situation as `JMP-6` and `EXC-9`: `tools/checkimage.py` decodes the built
image instead and requires that every backward branch inside `psxWaitEvent` has a load
between its target and itself.

That is a weaker statement than "the spin re-reads the status", but it is the property
that actually fails. Confirmed by dropping the `volatile` and rebuilding: the compiler
does not merely hoist the load, it **deletes the loop entirely** — the enabled case
collapses into an immediate `return 0` — and the check catches it as "no loop at all".

## WAIT-4: Blocking is spinning, and it can hang

No TCB access, no `ChangeTh`, no critical section, no `Status` write. The only thing that
ends the spin is an exception taken on this same thread: an interrupt arrives, a verifier
calls `DeliverEvent`, and `ReturnFromException` resumes the loop, which then sees
`0x4000`.

So `WaitEvent` and the interrupt path are one mechanism. If nothing can raise an
interrupt, `WaitEvent` never returns — there is no timeout and no failure path once the
spin is entered. Reproduced: adding a bound would return where the console does not.

## WAIT-5: A callback-mode event is never waitable

`DeliverEvent` never moves a `0x1000`-mode descriptor to `0x4000` (`DLV-4`), and
`WaitEvent` does not look at `mode`. So `WaitEvent` on an enabled callback-mode event
spins forever.

Stated because the fix is tempting and wrong: checking `mode` here would return where the
console hangs, and callers that got this right on hardware are the ones that matter.

## WAIT-6: `UnDeliverEvent`

`DeliverEvent`'s walk (`DLV-2`, `DLV-5`) with the test and the store inverted:

```
for each descriptor:
    if (status != 0x4000) continue          # delivered only
    if (class != class_ || spec != spec_) continue
    if (mode != 0x2000) continue            # no-callback mode only
    status = 0x2000
```

Same table sizing, same stride, same broadcast with no early exit.

The `mode` test is redundant — a callback-mode descriptor can never be at `0x4000` — and
is kept because it is what the reference does, not because it can be observed. Any mode
other than `0x2000` is skipped, so this is not a second meaning for the field.

## WAIT-7: Host-testable, except the spin

Everything except the loop is portable and tested: the state machine's four cases, the
consume step, and `UnDeliverEvent` in full. The loop's re-read is covered by `WAIT-3a`
instead.

`WaitEvent`'s already-delivered case is reachable from `tests/` because it never enters
the loop, so the "no waiting when it is already there" path is covered normally.

## Requirements summary

| ID | Requirement |
| --- | --- |
| WAIT-1 | `B0(0Ah)` and `B0(20h)`; `UnDeliverEvent` returns nothing. |
| WAIT-2 | Four exact-equality cases; disabled and free return 0 rather than blocking. |
| WAIT-3 | The spin reads the status through `volatile`, every iteration. |
| WAIT-3a | `checkimage.py` requires a load inside every backward branch in `psxWaitEvent`. |
| WAIT-4 | Blocking is a spin; with no interrupt source it never returns, and that stays. |
| WAIT-5 | `mode` is not checked, so a callback-mode event is never waitable. |
| WAIT-6 | `UnDeliverEvent` cancels `0x4000`/`0x2000`-mode matches; the mode test is kept though redundant. |
| WAIT-7 | Everything but the loop is host-tested; the loop is checked statically. |
