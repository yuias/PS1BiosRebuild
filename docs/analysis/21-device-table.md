# Analysis: The Device Table

The registry `open` searches to resolve a filename's device prefix, and the first piece of
the file abstraction that stands on its own. Everything else in that subsystem — the file
descriptor table, `errno`, `open`/`read`/`write` — depends on it, not the other way round.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3c2c 0x3ce0   # AddDevice
tools/romdis.py assets/SCPH-7000.bin $K --range 0x3ce0 0x3dac   # RemoveDevice
```

## Identification

| Slot | Kernel address | Size | Function |
| --- | --- | --- | --- |
| `B0(47h)` | `0x3C2C` | `0xB4` | `AddDevice(device)` |
| `B0(48h)` | `0x3CE0` | `0xCC` | `RemoveDevice(name)` |
| `B0(49h)` | `0x3DAC` | `0xB0` | `PrintInstalledDevices()` — **not read**, see below |

### Across the reference images

`SCPH-1000` places `AddDevice` at `0x3BC4`, `SCPH-7000` and `SCPH-7502` at `0x3C2C` — a
shift of `0x68`, not the `0x40` that holds elsewhere, so read the slot out of the table
rather than assuming an offset:

```sh
python3 -c "
import struct
for n in ('SCPH-1000','SCPH-7000','SCPH-7502'):
    k=open(f'assets/{n}.bin','rb').read()[0x10000:]
    w=lambda v: struct.unpack_from('<I',k,v-0x500)[0]
    print(n, hex(w(0x874+0x47*4)), hex(w(0x874+0x48*4)))"
```

Over `AddDevice`'s `0xB4` bytes exactly **five** words differ between `SCPH-1000` and
`SCPH-7000`, and every one is an address: the table base (`0x6ED0` vs `0x6EE0`), the count
word (`0x71F0` vs `0x7200`), the base+1 guard, and two `jal` targets whose thunks moved.
The logic is identical, and `SCPH-7000` and `SCPH-7502` are byte-identical.

## The table

| Address | Contents |
| --- | --- |
| `0x6EE0` | device table base |
| `0x7200` | device count — holds `0xA` |

Stride `0x50`, so the table is `10 * 0x50 = 0x320` bytes and ends exactly where the count
word begins. Both are ordinary kernel variables, not the ABI-fixed low-memory pointers the
event and thread tables use — nothing outside the kernel is expected to walk this.

The table is zeroed in the image, so every slot starts free.

## The device descriptor

`0x50` bytes. Only three fields are established by this pair:

| Offset | Field |
| --- | --- |
| `0x00` | name — a pointer, and **`0` means the slot is free** |
| `0x10` | init, called after the descriptor is copied in |
| `0x48` | deinit, called before the slot is released |

The other `0x50` bytes' worth of fields are the per-operation entry points `open`, `read`,
`write` and the rest — `read` reaches one at device`+0x24`
(`docs/analysis/20-default-interrupts.md` is unrelated; see the `read` disassembly at
`0x2B98`) — but this pass did not enumerate them. Recorded as unestablished rather than
guessed.

## `B0(47h)` `AddDevice(device)`

```
end = 0x6EE0 + *(0x7200) * 0x50
if (end < 0x6EE0 + 1) return 0                  # the empty-table guard, see below
for (d = 0x6EE0; d < end; d += 0x50):
    if (d->name == 0):                          # free slot
        memcpy(d, device, 0x50)
        flushCache()
        d->init()
        return 1
return 0
```

**The descriptor is copied, not linked.** A caller's struct can go out of scope
afterwards, and patching the caller's copy later changes nothing.

`init` is called *after* the copy, so it sees the table's copy as the live one.

### The empty-table guard is written backwards

`sltu $1, $2, $24` with `$2 = base + count * 0x50` and `$24 = base + 1`. So the test is
`end < base + 1`, which is `end <= base`, which is `count == 0`. The same `!(base < end)`
guard the event and thread walks use (`EVT-2`), expressed with the constant folded into
the comparison instead.

### `flushCache` after a data copy

`A0(44h)` invalidates the instruction cache, and what was just written is a data
structure. The descriptor holds function pointers but copying them does not make their
targets stale.

No reason for it is visible. Recorded as observed; it is harmless.

## `B0(48h)` `RemoveDevice(name)`

```
for (d = table; d < end; d += 0x50):
    if (d->name != 0 && strcmp(name, d->name) == 0):
        d->deinit()
        d->name = 0
        return 1
return 0
```

Matched by **string comparison of the name**, not by pointer identity, so a caller may
pass a different buffer holding the same text.

Only `name` is cleared. The other `0x4C` bytes, including both function pointers, are left
for the next `AddDevice` to overwrite — the same convention as `CloseEvent` (`EVT-6`).

The count word is re-read from `0x7200` on every iteration rather than hoisted, so a
device whose `deinit` shrank the table would be noticed. Almost certainly a compiler
artifact rather than intent.

## All three helpers are called through cross-vector thunks

| Call site | Thunk | Reaches |
| --- | --- | --- |
| `AddDevice+0x5C` | `0x6B20` | `A0(2Ah)` `memcpy` |
| `AddDevice+0x68` | `0x6A70` | `A0(44h)` `flushCache` |
| `RemoveDevice` | `0x6B10` | `A0(17h)` `strcmp` |

Each thunk is the `SYS-8` shape — `addiu $t2, $zero, 0xa0` / `jr $t2` /
`addiu $t1, $zero, <n>`.

This is direct confirmation of `SYS-11`: these are kernel functions calling ROM
functions, and the reference does **not** `jal` at them, because it cannot. It goes
through the A0 vector exactly as `SYS-11b` requires — the rule we derived from a
first-boot failure is the rule the reference was already following.

## `B0(49h)` `PrintInstalledDevices` is deferred

It formats the table, which means `printf`, which is not implemented and is a group of its
own. Left on the unimplemented stub, like `strtok` (`STR-9`).
