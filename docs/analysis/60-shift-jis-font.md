# Analysis: The Shift-JIS Font

`docs/analysis/57-loader-and-the-last-slots.md` §6's third and last group. Two slots, one
lookup table, and **104 KB of bitmap glyphs — a fifth of the whole ROM**.

```sh
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $K --range 0x65e0 0x6670   # B0(51h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6670 0x69e0   # B0(53h), the non-kanji half
tools/romdis.py assets/SCPH-7000.bin $K --range 0x69e0 0x6a50   # B0(53h), the kanji half
```

```py
# the jump table and the bucket table, from the kernel slice
import struct
d = open('assets/SCPH-7000.bin','rb').read()
kh = lambda v: struct.unpack_from('<H', d, 0x10000 + (v - 0x500))[0]
kw = lambda v: struct.unpack_from('<I', d, 0x10000 + (v - 0x500))[0]
[hex(kw(0x6CE0 + 4*i)) for i in range(4)]                       # the four lead-byte cases
[(hex(kh(0x7300 + 4*i)), kh(0x7300 + 4*i + 2)) for i in range(51)]   # the buckets
```

---

## 1. The glyphs

| | |
| --- | --- |
| Cell | **16 wide × 15 tall, one bit per pixel, 30 bytes** — fifteen rows of two bytes, MSB left |
| Block 1 | `0xBFC66000`, **524 glyphs** — JIS X 0208 rows 1-8, the non-kanji |
| Block 2 | `0xBFC69D68`, **2965 glyphs** — JIS level 1 kanji, `0x889F`-`0x9872` |
| Total | 3489 glyphs, `0x66000`-`0x7F8DE` = **104 KB, 20% of the ROM** |

Block 2's index 0 renders as 亜 and index 2964 as 腕, which are the first and last of JIS
level 1. Block 1's index 523 is the last of row 8's box-drawing set. **There is no level 2
kanji**, and there is no half-width font reachable from this group (§6).

Block 1's span in the ROM is `(0x69D68 - 0x66000) / 30 = 524`, exactly the number of codes
§4 maps into it. Block 2's span to the end of the ROM is 3025, of which 2965 are used.

## 2. `B0(51h)` — code to address

```
B0(51h)(sjis):
    sjis &= 0xFFFF
    if      (0x8140 <= sjis < 0x84BF):  base = 0xBFC66000
    else if (0x889F <= sjis < 0x9873):  base = 0xBFC69D68
    else:                               return -1
    return base + B0(53h)(sjis) * 30
```

- `* 30` is written as `(i << 4) - i` then `<< 1`, which is `i * 15 * 2`.
- **The gap between the two ranges answers `-1`**, which is `0x84BF`-`0x889E` — JIS rows 9
  to 15, unassigned in JIS X 0208 apart from row 13's vendor extensions.
- **The trail byte is never validated.** Only the sixteen-bit code is range-checked, so
  `0x8100` is inside the first range and is passed to `B0(53h)` (§5).

## 3. `B0(53h)` — code to index

It copies the two bytes of the code to the stack, reads the **lead** byte back, and splits:

```
if (0x81 <= lead <= 0x84):  <the non-kanji path, §3a>
else:                       <the kanji path, §3b>
```

The split is a `sltiu` against 4 after subtracting `0x81`, and the four cases go through a
jump table at `0x6CE0` holding `0x66C4`, `0x67B8`, `0x6870`, `0x6928` — one branch tree per
lead byte.

Both paths end in the same three instructions: look up a `(firstCode, firstIndex)` pair and
compute

```
index = code - firstCode + firstIndex
```

### 3a. The non-kanji path is a branch tree per lead byte

Each of the four trees classifies the **trail** byte into a bucket number by a chain of
range comparisons, and the bucket indexes the table at `0x7300` (§4). Lead `0x81`'s tree,
for instance, produces bucket `0` for `0x40`-`0x7E`, `1` for `0x80`-`0xAC`, `2` for
`0xB8`-`0xBF`, and so on.

**The bucket boundaries do not have to be read out of the trees.** Each bucket's length is
`firstIndex[k+1] - firstIndex[k]`, so the table alone determines which codes belong to it —
which is how §4's verification was done without decoding four branch trees by hand.

### 3b. The kanji path is arithmetic, and it uses two anchors per row

```
half   = (trail < 0x7F) ? 0 : 1
bucket = ((lead * 2 + half) - 0x111) & 0xFF
(firstCode, firstIndex) = table[19 + bucket]        # 0x734C = 0x7300 + 19*4
index  = code - firstCode + firstIndex
```

- `0x111` is `0x88 * 2 + 1`, so lead `0x88` with a high trail is bucket `0`.
- **Two buckets per lead byte**, one for each half of a Shift-JIS row, and that is what
  makes the subtraction come out right. The second half's anchor is `0x..9F` while its
  codes start at `0x..80`, so `code - firstCode` is **negative** for `0x80`-`0x9E` and the
  addition lands them correctly below the anchor's index.

  A reimplementation that expanded each bucket forward from its anchor would be off by one
  for every code above `0x7F` in every kanji row — 31 of every 94.

## 4. The table at `0x7300`, and the whole map verified

Fifty-one entries of two half-words each: **19 for the non-kanji block** and **32 for the
kanji block**, the two index spaces being independent because `B0(51h)` picks a different
base for each.

| Entries | Anchors | Indices |
| --- | --- | --- |
| 0-18 | `0x8140`, `0x8180`, `0x81B8`, … `0x849F` | `0`, `63`, `108`, … `492` |
| 19-50 | `0x889F`, `0x8940`, `0x899F`, … `0x9840` | `0`, `94`, `188`, … `2914` |

Entry 51 is zero, which is where the table ends.

The kanji half is a plain JIS X 0208 linear index — 94 per row from 亜 — written out as
thirty-two anchors rather than computed.

**Verified over every code in both ranges:**

| | codes | indices | contiguous | unique |
| --- | --- | --- | --- | --- |
| non-kanji | 524 | `0`-`523` | yes | yes |
| kanji | 2965 | `0`-`2964` | yes | yes |

Both totals match the block sizes in §1 exactly, so the map is complete and there is no
slack in it.

## 5. Three ways to get an index that is not one

### 5a. A trail byte in a gap reads uninitialised stack

The four branch trees do not cover every trail byte — `0x81`'s leaves `0xAD`-`0xB7`,
`0xC0`-`0xC7` and others unclassified. Those paths reach

```
lbu $3, 0x1c($sp)
```

and use it as the bucket number. **`0x1C($sp)` is never written by this function**: the
only stores into the frame are the code at `0x28` and `$ra` at `0x14`, and the two-byte
copy writes `0x20`-`0x21`.

It appears **seven times** — at `0x6780`, `0x6820`, `0x6838`, `0x68D8`, `0x68F0`, `0x6990`
and `0x69A8`, one or two per lead byte. So a code like `0x81AD`, which `B0(51h)` happily
accepts because it only range-checks the whole word, indexes the bucket table with whatever
the caller left on the stack, and `B0(51h)` then multiplies the result by 30 and adds it to
a ROM address.

### 5b. `B0(53h)` is published, so nothing range-checks it at all

It is a `B0` slot in its own right, and the range checks live in `B0(51h)`. Called directly
with a lead byte above `0x98`, the kanji path's `& 0xFF` wraps the bucket number and the
lookup runs off the end of a fifty-one-entry table.

### 5c. A trail byte of `0x7F`

The kanji path's test is `trail < 0x7F`, so `0x7F` itself is treated as the *second* half of
the row. `0x7F` is not a valid Shift-JIS trail byte, and the resulting index is one below
the row's `0x80`.

None of the three is reachable from a well-formed Shift-JIS string; all three are reachable
from a caller, and `B0(51h)`'s own range check does not stop any of them.

## 6. What is after the font

The kanji block's last glyph ends at `0xBFC7F8DE`, and the ROM's identification block
starts at `0xBFC7FF32` (`docs/analysis/01`), leaving 1620 bytes between them. They are not
zero: the first of them look like one-byte-per-row glyph data, which would be a half-width
font.

**Nothing in this group reaches it.** `B0(52h)`, the slot between the two font functions, is
one of `docs/analysis/51`'s self-calling stubs. Recorded, unread.

## 6a. Nothing in the image calls either slot

No `jal` in the relocated kernel targets `B0(51h)` at `0x65E0`, and `B0(53h)`'s only caller
is `B0(51h)` itself. So the pair exists for software, the same way the kernel allocator
does (`docs/analysis/59` §7) — **the BIOS ships 104 KB of font and never draws with it.**
Whatever renders it is the shell, which this project does not reimplement.

The claim covers `tools/romdis.py` over the kernel slice at its own VMA (`CDF-17`'s rule).

## 7. What this leaves

Settled: the geometry, both blocks and their sizes, both entry points, the bucket table, the
whole code-to-index map verified as contiguous and unique, and the three unguarded paths.

Not settled:

- **The 1620 bytes after the kanji block** (§6), and whether anything anywhere reaches them.
- What `0x2114` is — the two-byte copy `B0(53h)` opens with. Assumed to be a `memcpy`-shaped
  routine from its arguments; not disassembled.
