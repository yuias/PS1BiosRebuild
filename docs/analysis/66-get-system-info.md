# Analysis: `A0(B4h)`, and What the Identification Block Really Holds

`A0(B4h)` is the last real function in the A0 table this project had not read.
[`03`](03-syscall-tables.md) noted only that it is one of the slots `SCPH-1000` leaves
null and the v4.x ROMs fill; [`30`](30-serial-console.md) walked up to `0xBFC0D4F0` and
stopped, because it is the address immediately after `A0(98h)`.

Reading it turns out to answer a second question as well:
[`01`](01-rom-layout.md) called `0xBFC00100` an "ASCII identification block (vendor
string, board ID)" that hardware does not read. Half of that is right. Nothing in the
*hardware* reads it, but `A0(B4h)` does, so it is an interface and not a comment.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0d4f0 0xbfc0d570
tools/dumpvectors.py assets/SCPH-7000.bin --table a0        # the slot
```

The two tables it reads are data, so they come out with a reader rather than a
disassembler — `0xBFC0DCB0` as fifteen words, `0xBFC0E600` as fifteen halfwords, both at
ROM offset `address - 0xBFC00000`.

---

## 1. The function

```
getSystemInfo(index):
    if index >= 0x0F:
        return 0
    goto jumpTable[index]                     # 0xBFC0DCB0, fifteen words

  arm A:  return *(uint32_t*)(0xBFC00100 + index * 4)
  arm B:  return 0xBFC0012C
  arm C:  return *(uint32_t*)0x00000060 << 10
  arm D:  return *(int16_t*)(0xBFC0E600 + index * 2)
```

The bound is `sltiu $1, $2, 0xf`, so `0`-`0x0E` dispatch and everything else — including
every negative index, because the compare is unsigned — returns `0`. There is no other
failure mode: the function touches no state, takes no lock and cannot fail.

Arm D's load is `lh`, so the halfword is **sign-extended**. Every value in the table
happens to be positive, so nothing observes it.

## 2. The dispatch, and what each index answers

| Index | Arm | Value in `SCPH-7000` | Reading |
| --- | --- | --- | --- |
| `0` | A | `0x19970529` | `[0xBFC00100]` — the ROM's date |
| `1` | A | `0x00000003` | `[0xBFC00104]` |
| `2` | B | `0xBFC0012C` | pointer to the board identification string |
| `3` | D | `0` | |
| `4` | D | `0` | |
| `5` | C | `[0x60] << 10` | RAM size in **kilobytes**: `2 << 10` is 2048 |
| `6` | D | `0` | |
| `7` | D | `0x0400` | |
| `8` | D | `0` | |
| `9` | D | `0x0200` | |
| `0Ah` | D | `0` | |
| `0Bh` | D | `0` | |
| `0Ch` | D | `1` | |
| `0Dh` | D | `1` | |
| `0Eh` | D | `1` | |

Indices `0`, `1` and `2` are the identification block; `5` is the RAM size; the other
eleven are eleven constants in ROM. **What those eleven mean is not established.** They
are the same in every image that has the function, so nothing can be inferred by
comparison, and no caller exists to read the intent off.

## 3. The identification block is structured, and `01` under-read it

Reading `0xBFC00100` across all three images, as words then as strings:

| Image | `+0x00` | `+0x04` | `+0x08` | `+0x2C` |
| --- | --- | --- | --- | --- |
| `SCPH-1000` | `0x19940922` | `0x00000003` | `Sony Computer Entertainment Inc.` | `-1000 KT-3  by S.O.` |
| `SCPH-7000` | `0x19970529` | `0x00000003` | (same) | `CEX-7000/-7001 by K.S.` |
| `SCPH-7502` | `0x19951204` | `0x00000003` | (same) | `CEX-3000/1001/1002 by K.S.` |

So the block is **two words and then two strings**, not the flat ASCII run `01`
described:

| Offset | Address | Contents |
| --- | --- | --- |
| `+0x00` | `0xBFC00100` | date, packed decimal `YYYYMMDD` |
| `+0x04` | `0xBFC00104` | `3` in every image |
| `+0x08` | `0xBFC00108` | vendor string |
| `+0x2C` | `0xBFC0012C` | board identification string |

- **The date word is the ROM's, and it moves.** `1994-09-22`, `1995-12-04`, `1997-05-29`
  — in release order. It is packed decimal, not a timestamp: `0x19970529` is
  nineteen-ninety-seven, month `05`, day `29` read as digits.
- **`+0x04` is `3` in every image**, including the one that predates the slot. So it does
  not distinguish versions and it is not the "version" the name suggests. What it
  identifies is unestablished.
- **`+0x2C` is what `A0(B4h)` hands out**, not `+0x08`. The vendor string is not
  reachable through the function at all — a caller that wants it has to know the address.

`SCPH-1000` has the block and the strings but leaves `A0(B4h)` null, which fits `03`'s
record that `A0(AFh)`-`A0(B4h)` are the v4.x additions: the data came first and the
accessor was published later.

## 4. `[0x00000060]`, and the cold path that writes it

Index `5` is the only one that reads RAM. `[0x60]` is `TAIL-14`'s RAM size in megabytes,
and [`02`](02-boot-sequence.md) already recorded the write that puts it there:

```
addiu $8, $zero, 0x2   ; sw $8, 0x60($zero)   # RAM[0x60] = 2
addiu $2, $zero, 0x0   ; sw $2, 0x64($zero)   # RAM[0x64] = 0
addiu $8, $zero, 0xff  ; sw $8, 0x68($zero)   # RAM[0x68] = 0xFF
```

at `0xBFC003E0`, in the final peripheral quiet-down — and `SCPH-1000` does not have it,
which is the `0x10`-byte shift `02` refers to.

**This project never writes any of the three.** `SetMem` (`TAIL-14`) writes `[0x60]`, and
nothing else does, so on our image the word is whatever the boot left in RAM until
software calls `SetMem`. That was invisible while nothing read it. `A0(B4h)` reads it,
and `TAIL-14` already records that shipped software reads it directly, so it is a gap
independent of this slot.

The write is on the **cold** path. `A0(A0h)`'s warm boot re-enters at stage 5
(`TAIL-15`), well past `0xBFC003E0`, so a warm boot does not undo a `SetMem(8)`.

`[0x64]` and `[0x68]` are read by nothing analysed, here or in `02`.

## 5. What this changes

- **`A0(B4h)` is `getSystemInfo(index)`**, fifteen indices wide, of which four have
  established meanings and eleven are constants.
- **`0xBFC00100` is an interface**, not decoration: two words and two strings at fixed
  offsets, and `A0(B4h)` publishes two of the four.
- **`[0x60]`/`[0x64]`/`[0x68]` are written on the reference's cold path and on none of
  ours**, which is a gap in the boot rather than in this slot.

## 6. What this leaves

- **The eleven constants** at `0xBFC0E600`, and index `1`'s `3`. Same value in every
  image, no caller in any image.
- **`[0x64]` and `[0x68]`.** Written at `0xBFC003E0`, read by nothing found.
The table's extent is *not* left open: `0xBFC0E5F0` is the serial console descriptor's
`"CONSOLE"` string, the fifteen halfwords run to `0xBFC0E61D`, and `0xBFC0E620` is
[`43`](43-cdrom-survey.md) §"the register table"'s four CD-ROM register pointers. Fifteen
is all there is.
