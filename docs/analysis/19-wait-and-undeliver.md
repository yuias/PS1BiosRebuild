# Analysis: `WaitEvent` and `UnDeliverEvent`

The two functions left over from `docs/analysis/17-deliver-event.md`. They are grouped
because they are the other two halves of the delivery state machine: `DeliverEvent` moves
a descriptor to `0x4000`, `WaitEvent` blocks until that happens, and `UnDeliverEvent`
undoes it.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1e44 0x1ec8   # WaitEvent
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1c5c 0x1d00   # UnDeliverEvent
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `B0(0Ah)` | `0x1E44` | `0x84` | `WaitEvent(handle)` |
| `B0(20h)` | `0x1C5C` | `0xA4` | `UnDeliverEvent(class, spec)` |

Both are byte-identical across all three reference images (`SCPH-1000` at `0x1E04` and
`0x1C1C`, the usual `-0x40`):

```sh
python3 -c "
b=lambda n,a,l: open(f'assets/{n}.bin','rb').read()[0x10000:][a-0x500:a-0x500+l]
for nm,a,l in (('WaitEvent',0x1e44,0x84),('UnDeliverEvent',0x1c5c,0xa4)):
    print(nm, b('SCPH-1000',a-0x40,l)==b('SCPH-7000',a,l)==b('SCPH-7502',a,l))"
```

## `B0(0Ah)` `WaitEvent`

```
WaitEvent(handle):
    d = &table[handle & 0xFFFF]
    if (d->status == 0x4000) { d->status = 0x2000; return 1 }   # already delivered
    if (d->status != 0x2000) return 0                           # not enabled
    while (d->status != 0x4000) ;                               # spin
    d->status = 0x2000
    return 1
```

Handle handling is `EVT-5` unchanged: `andi $4, $4, 0xffff`, no validation, the same
`(i << 3) - i` times four index arithmetic.

### It does not touch the thread layer

No `0x108`, no TCB, no `ChangeTh`, no critical section, no `Status` write. "Blocking" here
means **spinning on a memory word**, nothing more. This is what
`docs/analysis/13-event-descriptors.md` deferred it for, and the deferral was wrong for
the same reason `DeliverEvent`'s was.

The only thing that can end the spin is an exception taken on this very thread: an
interrupt arrives, the entry code saves state, a verifier calls `DeliverEvent`, the
descriptor's status becomes `0x4000`, and `ReturnFromException` resumes the spin, which
now sees it. So `WaitEvent` and the interrupt path are one mechanism, not two.

A consequence worth stating: **if nothing can raise an interrupt, `WaitEvent` hangs
forever.** There is no timeout and no failure return once the spin is entered.

### The status word is re-read on every test

Three separate `lw`s of `d->status`, one per test site, and the tight loop at
`0x1EA8`-`0x1EB0` reloads it every iteration:

```
1ea8:  lw   $9, 0x4($2)
1eac:  nop
1eb0:  bne  $5, $9, 0x1ea8
```

That is the whole function. A version that loaded the status once and looped on a register
would never terminate.

### The state machine is exact, not a bit test

| Entry status | Behaviour |
| --- | --- |
| `0x4000` delivered | consume (`0x2000`), return 1 — **no waiting at all** |
| `0x2000` enabled | spin, then consume, return 1 |
| `0x1000` disabled | return 0 immediately |
| `0x0000` free | return 0 immediately |

The consume step is `TestEvent`'s (`0x4000` → `0x2000`), so `WaitEvent` is
"`TestEvent`, but block instead of reporting 0". The difference is that `TestEvent`
returns 0 for a disabled descriptor and so does `WaitEvent` — neither waits on something
that can never be delivered to, which is the one thing that stops the disabled case from
hanging.

Note the asymmetry with a callback-mode descriptor: `DeliverEvent` never moves one to
`0x4000` (`DLV-4`), so `WaitEvent` on a callback event that is enabled spins forever. The
mode is not checked here.

## `B0(20h)` `UnDeliverEvent`

`DeliverEvent`'s walk with the test and the store inverted:

```
UnDeliverEvent(class, spec):
    count = *(0xA0000124) / 0x1C
    base  = *(0xA0000120)
    end   = base + count * 0x1C
    if (!(base < end)) return

    for (d = base; d < end; d += 0x1C):
        if (d->status != 0x4000) continue      # delivered only
        if (d->class  != class)  continue
        if (d->spec   != spec)   continue
        if (d->mode   != 0x2000) continue      # no-callback mode only
        d->status = 0x2000
```

Table sizing, the stride, the truncating division and the `sltu` guard are identical to
`DeliverEvent`; the two differ in four instructions.

Three things are worth separating out:

- **The status test is `0x4000`, not `0x2000`.** It only sees descriptors that have an
  unconsumed delivery, which is exactly what it is there to cancel.
- **The `mode` test is `!= 0x2000` → skip**, with no callback branch. So a mode of
  `0x1000` is skipped, which is redundant — `DeliverEvent` never puts a callback-mode
  descriptor into `0x4000` in the first place — and any other mode is skipped too. It is
  belt-and-braces rather than a second meaning for `mode`.
- **No return value.** As with `DeliverEvent`, `$v0` is never assigned: on the empty-table
  path it holds `base` (`move $2, $3` at `0x1C78`), otherwise the cursor. Callers ignore
  it.

Like `DeliverEvent` it is a broadcast with no early exit, so every matching descriptor is
cancelled.

## What this leaves open

`WaitEvent`'s spin is the only thing in the group that cannot be exercised from a host
test: nothing can change the status while the loop is running. The re-read is the entire
correctness argument, and it is a property of the *emitted code*, not of the logic — which
puts it in the same category as `JMP-6` and `EXC-9`, where `checkimage.py` decodes the
built image instead.

The event descriptor's reserved words at `+0x14`/`+0x18` are still not touched by anything
— `WaitEvent` was the last candidate, and it addresses only `+0x04`. See `DLV-6`.
