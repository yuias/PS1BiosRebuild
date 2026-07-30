# Specification: The Device Table

Derived from `docs/analysis/21-device-table.md`. The registry `open` resolves a filename's
device prefix against, and the first self-contained piece of the file abstraction — the
file descriptor table, `errno` and `open`/`read`/`write` all build on it.

## DEV-1: Slots

| Slot | Name | Signature |
| --- | --- | --- |
| `B0(47h)` | `AddDevice` | `int32_t (const PsxDevice* device)` |
| `B0(48h)` | `RemoveDevice` | `int32_t (const char* name)` |

`B0(49h)` `PrintInstalledDevices` is **not** in this group: it formats the table, which
needs `printf`. It stays on the unimplemented stub, as `strtok` does (`STR-9`).

## DEV-2: The table

Base and count are ordinary kernel variables. The address is not forced on us — but see
`DEV-2a`, which corrects the reason this paragraph originally gave.

The reference sizes it at **10** entries of `0x50` bytes. The count is a stored word, so
it is derived rather than assumed — the same shape as `EVT-2`, minus the byte/entry
division.

A slot is free when its `name` pointer is `0`, and the table starts zeroed.

### DEV-2a: The base and size are published at `0x150`/`0x154`

`DEV-2` originally said this table was unlike the event and thread tables in having no
low-memory pointer. That is wrong: `C0(12h)` publishes the base at `0x00000150` and the
size **in bytes** at `0x00000154`, in exactly the convention `0x110`/`0x114` and
`0x120`/`0x124` use (`docs/analysis/24-table-publication.md`). Software walks this table
the same way it walks the other two.

The conclusion `DEV-2` drew survives — the address is still ours, because software reads
the published pointer rather than a literal. What has to change is that the pointer must
actually be published.

The kernel itself never reads either word back; `findDevice` uses its own base and count.
So this is a write at init and nothing more.

## DEV-3: The descriptor

`0x50` bytes. Three fields are established:

| Offset | Field |
| --- | --- |
| `0x00` | `name` — free when `0` |
| `0x10` | `init`, called after the descriptor is copied in |
| `0x48` | `deinit`, called before the slot is released |

The rest are the per-operation entry points that `open`/`read`/`write` dispatch through.
The analysis did not enumerate them, so they were **reserved**: the struct must be `0x50`
bytes and the three known offsets must land where they do.

> **Widened by `FILE-2`.** `docs/analysis/25-file-functions.md` maps the whole descriptor
> from four real devices in the reference ROM: four data words, then sixteen entry points
> from `+0x10` to `+0x4C`. Every offset above stays where it was, so this adds fields
> rather than moving any. Seven of the sixteen are still reserved — the directory API.

The size and offsets are observable — a device is supplied by the caller, so its layout is
an interface — which is why the struct is fixed even though the table's address is not.

## DEV-4: `AddDevice`

```
if (count == 0) return 0
for each slot:
    if (slot->name == 0):
        copy 0x50 bytes from device into slot
        flushCache()
        slot->init()
        return 1
return 0
```

**The descriptor is copied, not linked.** A caller's struct may go out of scope
afterwards, and later edits to it do not reach the table. Storing the pointer instead
would be a smaller implementation and a different interface.

`init` runs after the copy, so it sees the table's copy as the live one.

### DEV-4a: The `flushCache` is kept

`A0(44h)` invalidates the instruction cache and what was written is data, so it does
nothing useful here. No reason for it is visible in the reference.

Kept anyway. It is observable — it costs time and it invalidates a cache a caller may have
warmed — and `HEAP-0` reserves removal for undefined behaviour, which this is not.

`SYS-11b`: it must be reached through `A0(44h)`, not by name. `flushCache` is ROM-resident
and this is kernel code, so a direct call cannot be encoded.

## DEV-5: `RemoveDevice`

```
for each slot:
    if (slot->name != 0 && strcmp(name, slot->name) == 0):
        slot->deinit()
        slot->name = 0
        return 1
return 0
```

Matched by **string comparison**, not pointer identity, so a caller may pass a different
buffer holding the same text.

Only `name` is cleared; the rest of the slot, both function pointers included, is left for
the next `AddDevice` to overwrite. Same convention as `CloseEvent` (`EVT-6`), and the
reason a stale slot must never be treated as meaningful.

## DEV-6: Both return 1 or 0, and 0 is the only failure

`1` on success, `0` when the table is full (`AddDevice`) or the name is not registered
(`RemoveDevice`). There is no other error signal and no `errno` write.

## DEV-7: Host-testable apart from three calls

The table itself touches no hardware register and no low-memory address: it is an array of
structs, a search and a string compare, all portable and host-tested. Three calls are not:
the cache flush, and the descriptor's two hooks.

### DEV-7a: `memcpy` and `strcmp` are done locally

The reference reaches both through the A0 vector (`DEV-8`). Ours does not: for a fixed
`0x50`-byte aligned copy and an equality test the results are identical, and a local
version costs no vector round trip. Nothing observable differs.

`flushCache` cannot be treated the same way — it must run uncached from ROM (`SYS-10`), so
it keeps its accessor and its vector route.

The two indirect calls are the exception. A device's `init` and `deinit` are target
addresses in the same sense as an event's callback (`DLV-7`), so they go through the same
kind of accessor, and `tests/` records the calls instead of making them.

## DEV-8: The reference confirms `SYS-11`

`AddDevice` and `RemoveDevice` reach `memcpy`, `flushCache` and `strcmp` through
cross-vector thunks (`SYS-8`) rather than calling them by name. They are kernel functions
calling ROM functions, and `j`/`jal` cannot cross that boundary.

Worth stating because `SYS-11` was derived from our own first-boot failure rather than
from the reference. This is the reference doing the same thing for the same reason, and it
is why `SYS-11b`'s vector route is the faithful fix rather than a workaround.

## Requirements summary

| ID | Requirement |
| --- | --- |
| DEV-1 | `B0(47h)` and `B0(48h)`; `B0(49h)` stays unimplemented pending `printf`. |
| DEV-2 | Table of `0x50`-byte slots with a stored count; free means `name == 0`. |
| DEV-2a | The base and byte size are published at `0x150`/`0x154`, write-only. |
| DEV-3 | `0x50`-byte descriptor; `name` at `0`, `init` at `0x10`, `deinit` at `0x48`. Widened by `FILE-2`. |
| DEV-4 | `AddDevice` copies the descriptor, flushes, then calls `init`. |
| DEV-4a | The pointless `flushCache` is kept — it is observable, not undefined. |
| DEV-5 | `RemoveDevice` matches by `strcmp`, calls `deinit`, clears only `name`. |
| DEV-6 | `1` on success, `0` on failure; no other signal. |
| DEV-7 | Portable apart from the cache flush and the two indirect calls. |
| DEV-7a | `memcpy`/`strcmp` are local; only `flushCache` keeps the vector route. |
| DEV-8 | ROM helpers are reached through the A0 vector, as `SYS-11b` requires. |
