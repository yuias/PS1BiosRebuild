# Analysis: Event Descriptors

Covers the event descriptor table and the functions that allocate, release and change
the state of a descriptor. `DeliverEvent` and `WaitEvent` are a separate pass — they
interact with the thread layer, which is not analysed yet.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1d00 0x1e44   # finder, Open, Close
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1ec8 0x1f88   # Test, Enable, Disable
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `C0(04h)` | `0x1D00` | `0x8C` | find a free descriptor |
| `B0(08h)` | `0x1D8C` | `0x90` | `OpenEvent(class, spec, mode, func)` |
| `B0(09h)` | `0x1E1C` | `0x28` | `CloseEvent(handle)` |
| `B0(0Bh)` | `0x1EC8` | `0x48` | `TestEvent(handle)` |
| `B0(0Ch)` | `0x1F10` | `0x3C` | `EnableEvent(handle)` |
| `B0(0Dh)` | `0x1F4C` | `0x3C` | `DisableEvent(handle)` |

## Low-memory pointers

| Address | Contents |
| --- | --- |
| `0x00000120` | event descriptor table base |
| `0x00000124` | event descriptor table size, **in bytes** |

Every one of these functions reads them through the kseg1 alias (`0xA0000120`), as the
chain registration pair does — see `docs/analysis/12-exception-chains.md` for why that
is immaterial on this machine.

Storing a byte count rather than a descriptor count means the table length is derived
by division; see the finder below.

## Descriptor layout

`0x1C` bytes — 28, seven words. Computed everywhere as `(index << 3) - index` then
`<< 2`, i.e. `index * 7 * 4`, since the R3000A has no fast general multiply path the
compiler wanted to use here.

| Offset | Field |
| --- | --- |
| `0x00` | class |
| `0x04` | status |
| `0x08` | spec |
| `0x0C` | mode |
| `0x10` | func — the callback |
| `0x14` | not touched by any function in this group |
| `0x18` | not touched by any function in this group |

The last two words are presumably where `DeliverEvent`/`WaitEvent` keep their state.
Left uncharacterised rather than guessed.

> Followed up in `docs/analysis/17-deliver-event.md`: the presumption is wrong. Neither
> `DeliverEvent` nor `WaitEvent` addresses them, and no other function in the group does
> either, so the two words are unaccounted for.

## Handles

`OpenEvent` returns `index | 0xF1000000`. Every consumer recovers the index with
`handle & 0xFFFF`.

So the tag is decorative as far as the kernel is concerned: nothing validates it, and
`TestEvent(5)` behaves exactly like `TestEvent(0xF1000005)`. The `0xFFFF` mask also
means the index is never bounds-checked against the table, so a large handle indexes
past the end.

## The status encoding

Determined from all five functions together rather than from any one of them:

| Status | Meaning | Set by |
| --- | --- | --- |
| `0x0000` | free | `CloseEvent` |
| `0x1000` | allocated, **disabled** | `OpenEvent`, `DisableEvent` |
| `0x2000` | enabled | `EnableEvent`, `TestEvent` |
| `0x4000` | delivered, not yet consumed | `DeliverEvent` — `docs/analysis/17-deliver-event.md` |

The important consequence: **a freshly opened event is disabled.** `OpenEvent` writes
`0x1000`, so nothing fires until `EnableEvent` is called. Code that opens an event and
expects it to work is broken on this platform.

## `C0(04h)` — find a free descriptor

```
size  = *(0x124)
count = size / 0x1C                      # divu
base  = *(0x120)
end   = base + count * 0x1C              # re-multiplied, so a ragged size is truncated
if (!(base < end)) return -1
for (cur = base; cur < end; cur += 0x1C)
    if (*(cur + 4) == 0)                 # status == free
        return (cur - base) / 0x1C
return -1
```

The count is divided out and multiplied back, so a size that is not a multiple of `0x1C`
simply ignores the trailing partial descriptor. `divu` for the count, signed `div` for
the index — both operands are non-negative, so equivalent.

## `B0(08h)` `OpenEvent`

```
index = findFreeDescriptor()
if (index == -1) return -1
d = &table[index]
d->class  = class
d->status = 0x1000                       # disabled
d->spec   = spec
d->mode   = mode
d->func   = func
return index | 0xF1000000
```

Fields are written in the order class, spec, mode, status, func in the instruction
stream; the order is irrelevant since nothing can observe the descriptor mid-call.

`0x14` and `0x18` are **left as they were** — not cleared. So a descriptor reused after
`CloseEvent` inherits whatever those words held from its previous owner.

## `B0(09h)` `CloseEvent`

```
d = &table[handle & 0xFFFF]
d->status = 0
return 1
```

Five effective instructions. No validation, no clearing of the other fields, and the
return value is always 1 — there is no failure to report.

## `B0(0Bh)` `TestEvent`

```
d = &table[handle & 0xFFFF]
if (d->status != 0x4000) return 0
d->status = 0x2000
return 1
```

Consumes a delivered event and re-arms it. Note the test is for equality with `0x4000`,
not a bit test, so a descriptor in any other state — including free — returns 0 and is
left alone.

## `B0(0Ch)` `EnableEvent` and `B0(0Dh)` `DisableEvent`

```
EnableEvent:   d = &table[handle & 0xFFFF]; if (d->status != 0) d->status = 0x2000; return 1
DisableEvent:  d = &table[handle & 0xFFFF]; if (d->status != 0) d->status = 0x1000; return 1
```

Both guard on "not free" so they cannot resurrect a closed descriptor, and both return
1 unconditionally — including when the descriptor was free and nothing happened. A
caller cannot tell the difference.

`EnableEvent` on a descriptor in state `0x4000` overwrites it with `0x2000`, so **an
undelivered event is discarded by re-enabling it.** That is a consequence of the
unconditional assignment rather than an explicit choice in the code, but it is
observable.
