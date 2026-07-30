# Analysis: `DeliverEvent`

Covers `B0(07h)`, the function every notification path in the kernel has been waiting on.
`docs/analysis/13-event-descriptors.md` deferred it on the grounds that it interacts with
the thread layer. It does not — see "What it does not do" below.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1b44 0x1c5c   # DeliverEvent
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1c5c 0x1d00   # the neighbour, see below
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `B0(07h)` | `0x1B44` | `0x118` | `DeliverEvent(class, spec)` |

The slot comes from the B0 table itself, which is part of the kernel image at `0x874`
(`docs/analysis/03-syscall-tables.md`). The word at `0x874 + 7 * 4 = 0x890` is `0x00001B44`:

```sh
python3 -c "import struct;k=open('assets/SCPH-7000.bin','rb').read()[0x10000:];\
print(hex(struct.unpack_from('<I',k,0x890-0x500)[0]))"
```

The routine immediately after, at `0x1C5C`, is the same walk with the status test and the
store inverted — `0x4000` back to `0x2000`. The table puts it at `0x874 + 0x20 * 4 = 0x8F4`,
so it is `B0(20h)` `UnDeliverEvent`. Not analysed here; recorded so the next pass knows
where it is.

### Across the reference images

`SCPH-1000` places it at `0x1B04`, `SCPH-7000` and `SCPH-7502` at `0x1B44` — the whole
region is shifted by `0x40` in the older image, as elsewhere. The `0x118` bytes are
byte-identical in all three, so nothing here is version-specific:

```sh
python3 -c "
d=lambda n,a: open(f'assets/{n}.bin','rb').read()[0x10000:][a-0x500:a-0x500+0x118]
print(d('SCPH-1000',0x1b04)==d('SCPH-7000',0x1b44)==d('SCPH-7502',0x1b44))"
```

## The walk

```
DeliverEvent(class, spec):
    count = *(0xA0000124) / 0x1C            # divu, as everywhere in this group
    base  = *(0xA0000120)
    end   = base + count * 0x1C             # re-multiplied, so a ragged size truncates
    if (!(base < end)) return                # sltu

    for (d = base; d < end; d += 0x1C):
        if (d->status != 0x2000) continue    # enabled only
        if (d->class  != class)  continue
        if (d->spec   != spec)   continue
        mode = d->mode
        if (mode == 0x2000) { d->status = 0x4000; continue }
        if (mode != 0x1000) continue
        if (d->func == 0) continue
        d->func()
```

Table sizing, the `0x1C` stride and the truncating division are identical to
`C0(04h)`'s finder, down to the `(index << 3) - index` idiom. Nothing new there.

Four conditions, all tested for **equality**, in the order status, class, spec, mode.
Testing status first is what makes disabled and free descriptors invisible: a descriptor
in `0x1000` (disabled), `0x4000` (already delivered) or `0x0000` (free) is skipped before
its class is even loaded.

That `0x4000` is skipped is worth stating on its own: **a second delivery to an
already-delivered descriptor does nothing.** The event does not queue and there is no
count. `TestEvent` is what returns the descriptor to `0x2000` and makes it deliverable
again.

## The `mode` field: two values, not three

This is the question `docs/spec/11-event-descriptors.md` left open, and the answer is
smaller than expected. The code compares `mode` against exactly two constants:

| `mode` | Effect |
| --- | --- |
| `0x1000` | call `func`, leave `status` at `0x2000` |
| `0x2000` | set `status` to `0x4000`, do not call anything |
| anything else | matched, then **silently ignored** |

There is no third branch. A callback/interrupt/exception three-way distinction does not
exist in this function — the split is only "call something" versus "mark it for polling".
The exception-flavoured value in the kernel is a *class*, `0xF0000010`, not a mode; the
syscall handler's fault path passes it as `$a0` while leaving the descriptor's `mode` to
whoever opened the event.

The `else` case is not an error path. The descriptor matched on all three of status,
class and spec, and then nothing happens to it — no status change, no call, no return
value to notice. An event opened with a mode of, say, `0`, is silently undeliverable.

Note also that `0x1000` and `0x2000` are the same two constants the *status* field uses
for disabled and enabled. They are unrelated meanings sharing values; the routine loads
both from the same descriptor four instructions apart, so it is easy to misread the
disassembly here.

## The callback

`jalr $2` at `0x1C18`, where `$2` was loaded from `d->func`.

- **No arguments are set up.** `$a0` and `$a1` do still hold `class` and `spec` at that
  point, because the prologue copied them to `$s5`/`$s6` and nothing in the loop writes
  the argument registers. That is incidental, not an interface: a callback is free to
  clobber `$a0`-`$a3`, so the second callback in a walk may see anything. Recorded as an
  observation about the register state, not as a calling convention.
- **The return value is discarded.** `$v0` is reloaded on the next iteration.
- **The walk continues afterwards.** The cursor lives in `$s0`, so it survives an
  ABI-conforming callee; `DeliverEvent` does not re-read it from memory.
- **A null `func` is checked** (`beqz` at `0x1C10`) and skipped, so a `0x1000`-mode
  descriptor with no callback is inert rather than a jump to address zero.
- **`status` is not changed.** A callback-mode descriptor stays at `0x2000`, so
  `TestEvent` never reports it. Callback and polling are mutually exclusive per
  descriptor, decided by `mode` at `OpenEvent` time.

## Delivery is a broadcast, and it is not atomic

There is no early exit: every descriptor in the table is examined, and every one matching
class and spec fires. Two descriptors on the same class/spec both get it, and one may be
a callback while the other is polled.

The routine does not enter a critical section, does not touch `Status`, and does not save
or restore anything beyond the callee-saved registers it uses. So the walk runs at
whatever interrupt level the caller was at — which for the two kernel callers analysed so
far is inside an exception, with interrupts already off.

## No usable return value

`$v0` is never assigned deliberately. On the empty-table path it happens to hold `end`;
on the normal path it holds whatever the last iteration's `lw` of `mode` or `func` left
in it. Callers ignore it. The signature is `void (int32_t, int32_t)`.

## The callers

Every caller reaches `0x1B44` with a direct `jal` rather than through the `B0` vector, so
the table entry exists for software's benefit, not the kernel's:

```sh
tools/romdis.py assets/SCPH-7000.bin $K | grep -B3 'jal.*0x1b44'
```

Of those, the sites inside groups already analysed are:

| Site | Class | Spec | Already specified as |
| --- | --- | --- | --- |
| `0x17D8`, `0x183C`, `0x18A0`, `0x1904` | `0xF2000000`-`0xF2000003` | `2` | `IRQ-5` |
| `0x1AC8` | `0xF0000010` | `0x4000` | `SYSC-8` |
| `0x1B00` | `0xF0000010` | `0x1000` | `SYSC-10` |

The first four are the timer and VBLANK verifiers at `0x1794`/`0x17F4`/`0x1858`/`0x18BC`
(`docs/analysis/16-interrupt-nodes.md`). The class/spec pairs match what
`docs/spec/13-syscall-handler.md` and `docs/spec/14-interrupt-nodes.md` already recorded,
so nothing in those specs needs revising — only the "not available yet" clauses.

The remaining sites, from `0x21B8` onwards, deliver `0xF0000001`-`0xF000000B` with spec
`0x1000` and belong to code that has not been analysed. Not read here.

## What it does not do

### It does not touch the thread layer

No read of `0x108`, no TCB access, no `ChangeTh`. `docs/analysis/13-event-descriptors.md`
deferred this function on the assumption that it did; the assumption was wrong.
`WaitEvent` (`B0(0Ah)`, `0x1E44`) is the one with the blocking behaviour, and even that
is a spin on `d->status` rather than a scheduler interaction.

### It does not touch the reserved words at `+0x14` / `+0x18`

`EVT-3` presumed those two words were `DeliverEvent`/`WaitEvent` state. They are not.
Every kernel function that reaches the descriptor table loads the base from `0x120`, and
there are exactly ten such loads, all inside `0x1B44`-`0x1F88`:

```sh
tools/romdis.py assets/SCPH-7000.bin $K | grep -F '0x120('
```

That is the whole event group — `DeliverEvent`, `UnDeliverEvent`, the finder (twice),
`OpenEvent`, `CloseEvent`, `WaitEvent`, `TestEvent`, `EnableEvent`, `DisableEvent`.
Disassembling that range shows no descriptor-relative `0x14` or `0x18` access at all; the
only matches are stack slots:

```sh
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1b44 0x1f88 | grep -E '0x1[48]\('
```

So the two words are **unaccounted for**, not merely uncharacterised. They stay reserved
and untouched, and the open question in `docs/project-state.md` is narrowed rather than
closed: nothing in the kernel reads them, and why the descriptor is `0x1C` bytes instead
of `0x14` is not established here.
