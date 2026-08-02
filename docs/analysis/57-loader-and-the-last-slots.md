# Survey: The Program Loader, the Kernel Allocator, and the Font

What is left in the three tables once the GPU has landed. Measured rather than assumed,
because the last time this list was written from memory it was wrong twice — see §1.

```sh
R="--slice 0 0x80000 --vma 0xBFC00000"
K="--slice 0x10000 0x8BF0 --vma 0x500"
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc039b0 0xbfc03a18   # A0(41h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03a18 0xbfc03aa4   # A0(42h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03c90 0xbfc03cf0   # the header read
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03cf0 0xbfc03d80   # A0(43h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc03aa4 0xbfc03c90   # A0(51h)
tools/romdis.py assets/SCPH-7000.bin $R --range 0xbfc0d880 0xbfc0d8d0   # the B0 thunks
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1174 0x1408           # B0(00h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x1408 0x15d8           # B0(01h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x65e0 0x6670           # B0(51h)
tools/romdis.py assets/SCPH-7000.bin $K --range 0x6670 0x69f0           # B0(53h)
```

---

## 1. `55` §2a was wrong about three slots

`docs/analysis/55-gpu-survey.md` §2a listed `A0(41h)` and `A0(42h)` as "the critical
sections" and `A0(43h)` as unread. **All three are the program loader**, and the critical
sections are not A-functions at all — they are the `syscall` the project already
implements (`SYSC-*`), reached through `0xBFC0D8C0`'s four-instruction thunk.

The mistake was made the way `DEV-2a`'s family always is: from a name recalled rather than
from the code. `55` §2a said "unread, on our stub" for all three, which was true and was
the only part worth keeping.

## 2. What is actually left

| Slots | What | Size |
| --- | --- | --- |
| `A0(41h)`, `A0(42h)`, `A0(43h)`, `A0(51h)` | **the program loader** | ~660 bytes of ROM |
| `B0(00h)`, `B0(01h)` | **a second allocator**, the kernel's own | ~1100 bytes of kernel |
| `B0(51h)`, `B0(53h)` | **the Shift-JIS font lookup** | ~900 bytes of kernel |

Nothing else in any table is a real function: everything remaining is
`docs/analysis/51`'s reserved stubs.

## 3. The program loader

Four slots and one helper, all built on the file functions this project already has. The
ROM reaches them through the sixteen-byte `B0` thunks at `0xBFC0D880`:

| Thunk | `B0` slot |
| --- | --- |
| `0xBFC0D880` | `B0(3Dh)` |
| `0xBFC0D890` | `B0(32h)` `open` |
| `0xBFC0D8A0` | `B0(36h)` `close` |
| `0xBFC0D8B0` | `B0(34h)` `read` |

### 3a. `A0(41h)` — read the header only

```
A0(41h)(filename, exec):
    fd = open(filename, 1)
    if (fd < 0) return 0
    ok = readHeader(fd, exec)                 # 0xBFC03C90
    close(fd)
    return ok != 0 ? 1 : 0
```

`readHeader` at `0xBFC03C90`:

```
readHeader(fd, exec):
    n = read(fd, 0xA000B070, 0x800)
    if (n < 0x800) return 0
    memcpy(exec, 0xA000B080, 0x3C)            # A0(2Ah)
    return 1
```

- **One `0x800`-byte sector into a fixed kernel buffer**, of which `0x3C` bytes starting
  `0x10` in are copied out. That is a PS-EXE header: an eight-byte signature, padding, and
  a sixty-byte structure at offset `0x10`.
- **A short read is a failure and a long one is not checked** — anything `>= 0x800`
  passes, and `read` cannot report more than it moved.
- The buffer at `0xA000B070` is fixed and shared. Two loads cannot overlap.

### 3b. `A0(42h)` — the header and the program

The same open/read/close, plus, between the header read and the close:

```
    read(fd, exec[0x08], exec[0x0C])          # t_addr, t_size -- straight out of the header
    close(fd)
    A0(44h)()                                 # flushCache
    return 1
```

- **The destination and the length come out of the file.** Nothing validates either: a
  header claiming any address and any size is obeyed.
- **It returns `1` whether or not the program read worked**; only the *header* read's
  failure is reported. The second `read`'s result is discarded.
- **`flushCache` is called after the read and before returning**, which is what makes the
  loaded code executable at all.

### 3c. `A0(43h)` — `Exec`, and the header's whole layout

`A0(43h)(exec, arg1, arg2)` is the only one of the four with no file in it, and reading it
gives the structure the other three fill in:

```
exec[0x38] = $s0;  exec[0x34] = $ra;  exec[0x28] = $sp
exec[0x2C] = $fp;  exec[0x30] = $gp
if (exec[0x1C] != 0):                          # b_size
    zero exec[0x1C] bytes at exec[0x18]        # b_addr -- the BSS
if (exec[0x20] != 0):                          # s_addr
    $sp = $fp = exec[0x20] + exec[0x24]        # + s_size
$gp = exec[0x04]
call exec[0x00]($a0 = arg1, $a1 = arg2)        # pc0
restore $ra, $sp, $fp, $gp, $s0 from exec
return 1
```

| Offset | Field |
| --- | --- |
| `0x00` | `pc0` — entry point |
| `0x04` | `gp0` |
| `0x08`, `0x0C` | `t_addr`, `t_size` — the text segment `A0(42h)` reads |
| `0x10`, `0x14` | `d_addr`, `d_size` — **read by nothing here** |
| `0x18`, `0x1C` | `b_addr`, `b_size` — the BSS, zeroed here |
| `0x20`, `0x24` | `s_addr`, `s_size` — the stack |
| `0x28`-`0x38` | `$sp`, `$fp`, `$gp`, `$ra`, `$s0`, saved across the call |

- **`Exec` returns.** It is a call, not a jump: the five saved registers are restored and
  it answers `1`. A program that returns from its entry point comes back here.
- **The BSS zeroing loop runs `b_size / 4` words and does not check alignment** — the
  counter is decremented by four and the pointer advanced by four, so a `b_size` that is
  not a multiple of four zeroes past the end.
- **`d_addr`/`d_size` are never used**, by any of the four. The data segment is part of the
  text as far as this loader is concerned.

### 3d. `A0(51h)` — `LoadExec`

`0xBFC03AA4`, and the largest of the four. It begins by copying the filename up to the
first `':'` into a stack buffer, which is the device-prefix split `FILE-4` already
establishes for `open`. Not read past that.

## 4. `B0(00h)`/`B0(01h)` — a second allocator, and it is not the one we have

The kernel has its own heap, entirely separate from `A0(33h)`'s:

| | `A0(33h)`-`A0(39h)` | `B0(00h)`/`B0(01h)` |
| --- | --- | --- |
| Lives in | ROM (`0xBFC01E24`+) | the relocated kernel (`0x1174`+) |
| State | `HEAP-*`'s block list | `0x7460`, `0x7464`, `0x7468`, and an init flag at `0x6D30` |
| Implemented here | yes (`docs/spec/06-heap-and-random.md`) | no |

`B0(00h)` is a boundary-tag allocator: it rounds the request up to a multiple of four
(`(n + 3) & ~3`, written as three separate `addiu`s), lazily initialises the heap on first
call, and walks a block list whose tags carry a low bit as the in-use flag.

**It initialises itself from `[0x7460]` and `[0x7468]`** — a cursor and a limit — and
refuses when the cursor has reached the limit, so the kernel heap is carved out of a region
someone else sized. Who sizes it is not established here.

`B0(01h)` at `0x1408` is the matching free.

## 5. `B0(51h)`/`B0(53h)` — the font, and the problem with it

```
B0(51h)(sjis):
    sjis &= 0xFFFF
    if (0x8140 <= sjis < 0x84BF):  base = 0xBFC66000
    elif (0x889F <= sjis < 0x9873): base = 0xBFC69D68
    else: return -1
    return base + B0(53h)(sjis) * 30
```

- **Thirty bytes per glyph** — `(i << 4) - i` then `<< 1`, which is `i * 15 * 2`: a 15-byte
  row structure, doubled. A 16×15 one-bit glyph is thirty bytes.
- **Two ranges and a hole between them.** `0x84BF`-`0x889E` answers `-1`, which is the
  range of Shift-JIS that holds nothing this font has.
- `B0(53h)` at `0x6670` turns the code into an index: it byte-swaps through `A0(2Ah)`'s
  neighbourhood at `0x2114`, then dispatches on the lead byte, `0x81` first.

### 5a. The glyphs are ROM artwork, and this project cannot copy them

Both bases are addresses **inside the reference ROM's data**, and what lives there is a
bitmap font. `docs/clean-room-policy.md` rule 3 forbids reproducing artwork.

So this pair is the first group where the *return value itself* points at something we are
not allowed to reproduce, which is a harder problem than `PAD-4a`'s banner: a banner's text
is not read by the caller, and a glyph address is the whole result. The group's spec has a
decision to make before any code is written, and it is not obviously "substitute our own
text".

Recorded here rather than solved. It is the reason this pair should be its own group and
the last one.

## 6. Group boundaries and reading order

Three groups, not one:

1. **The program loader** — `A0(41h)`, `A0(42h)`, `A0(43h)`, `A0(51h)`. Coherent, built on
   file functions that already exist, and the only one of the three that needs nothing new.
   Read `A0(51h)` properly first; the other three are done above.
2. **The kernel allocator** — `B0(00h)`, `B0(01h)`. Self-contained, and comparable against
   `docs/spec/06-heap-and-random.md`'s allocator, which is a different algorithm on a
   different heap.
3. **The font** — `B0(51h)`, `B0(53h)`. Last, because §5a is a policy question and not a
   reading one.

## 7. What this leaves

Settled: what the seven remaining real functions are, the PS-EXE header's whole layout,
that the kernel has a second allocator, and that the font's result is an address into
artwork.

**Correction (`docs/analysis/61-boot-tail.md` §8): the seven were eleven.** `A0(9Ch)`
SetConf, `A0(9Dh)` GetConf, `A0(9Fh)` SetMem and `A0(A0h)` warm boot are real functions
this survey never visited — they are absent from `51`'s self-calling list and from every
implemented group.

Not settled:

- **`A0(51h)` past its filename split.** (Read since: `docs/analysis/58`.)
- ~~**Who sizes the kernel heap** that `B0(00h)` carves from~~ — closed by `61` §7: the
  ROM boot, `C0(08h)(0xA000E000, 0x2000)`, on every boot. `[0x7464]` is closed by `59`
  (the heap's total size).
- **`B0(53h)`'s index computation** past its first dispatch. (Read since: `60`.)
- ~~**`B0(3Dh)`**, whose thunk sits with `open`, `close` and `read` at `0xBFC0D880` and
  which none of the four loader functions calls.~~ Closed by `61` §10: it is ROM
  `printf`'s character sink.
- ~~Whether anything in the image calls the loader. Not checked.~~ Closed by `61` §3: the
  boot tail calls `A0(42h)` and `A0(43h)` on every boot; `A0(41h)` and `A0(51h)` are for
  software.
