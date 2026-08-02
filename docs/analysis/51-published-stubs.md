# Analysis: Twenty-Three Slots That Call Themselves

`HEAP-9` found one. `docs/analysis/48` §1 found four and left the reading open — "slots the
kernel publishes for software to replace", or "the same defect four times". This settles it
by looking for the shape everywhere instead of noticing it where a group happened to walk
past.

The scan is mechanical: a table entry pointing at four instructions of the form

```
addiu $t2, $zero, <table>
jr    $t2
addiu $t1, $zero, <this slot's own number>
```

is a slot whose implementation is the thunk that calls it. Reproducing the scan:

```sh
# tools/checkimage.py's SELF_CALLING_SLOTS holds the result; this is how it was found.
tools/dumpvectors.py assets/SCPH-7000.bin --table a0
tools/dumpvectors.py assets/SCPH-7000.bin --table b0
tools/dumpvectors.py assets/SCPH-7000.bin --table c0
```

---

## 1. Twenty-three, in three runs

| Table | Slots | Count |
| --- | --- | --- |
| A0 | `3Ah`, `40h`, `4Fh`, `50h`, `52h`, `53h`, `9Ah`, `9Bh`, `A1h` | 9 |
| B0 | `1Ah`-`1Fh`, `21h`-`23h`, `2Ah`, `2Bh`, `52h`, `5Ah` | 13 |
| C0 | `0Bh` | 1 |

**`48` §1's "either way" is answered.** Nine independent defects would not land on
`B0(1Ah)`-`B0(1Fh)` and `B0(21h)`-`B0(23h)`, two contiguous runs, nor on `A0(4Fh)`-`A0(53h)`
with only `A0(51h)` missing from it. These are **reserved slots**: numbers the table
publishes so that software can patch them, filled with the one thing a table entry can hold
and still be reachable.

That also explains the shape rather than merely describing it. A reserved entry cannot be
null — the dispatcher does not check — and cannot be a `jr $ra`, because a slot whose
contract is unknown has no return value to invent. A thunk to itself is what is left.

## 2. Six of them are reachable from the image, and two are reached

Reserved does not mean unused. Grepping both regions — the ROM **and** the relocated
kernel, which `STD-5` is the lesson about — for thunks that load one of these numbers:

| Slot | Thunk | Called from |
| --- | --- | --- |
| `A0(A1h)` | `0xBFC0D950` | **thirteen** sites in ROM |
| `A0(3Ah)` | `0x6B00` (kernel), `0xBFC0D8D0` (ROM) | `B0(38h)` `exit` at `0x3044`; a ROM routine at `0xBFC0C86C` |
| `A0(40h)` | `0x6A80` (kernel) | one site, `0x1B08` |

The other twenty are published and never named by anything in the image.

### 2a. `A0(A1h)`'s thirteen

Nine are the CD-ROM file system's diagnostics (`CDF-3`), at `0xBFC07C68` through
`0xBFC0867C`. The other four are `0xBFC06FBC`, `0xBFC0D5B0` and `0xBFC0D5CC` — outside this
project's read so far, and each one a place the shipped BIOS stops.

### 2b. `A0(3Ah)` has two callers and they are the same routine twice

`B0(38h)` `exit` (`STD-3`) is one. The other is at `0xBFC0C86C`, in ROM, and has the same
three-step shape: a loop, then `C0(1Bh)(0)` through the thunk at `0xBFC0DBA0`, then
`A0(3Ah)` with an argument saved on entry.

So the image carries **two `exit`s**, one in each region, and both end in the same hang.
Which slot the ROM one is published under is not established — it is not in the A0 table,
so it is reached some other way — and it sits just before `A0(5Bh)` at `0xBFC0C890`, in the
memory card's neighbourhood. Left for the group that reads that region.

### 2c. `A0(40h)`'s one caller delivers on `0xF0000010` first

`0x1AF8`:

```
DeliverEvent(0xF0000010, 0x1000)
A0(40h)                              # never returns
```

The enclosing routine ends at `0x1B1C`, immediately before `C0(01h)` at `0x1B20`.

**`project-state` carries "event class `0xF0000010`'s name" as an open question.** This does
not name it, but it does say what produces it: the one routine in the image that reports
something and then stops. Whatever the class means, its only producer treats it as
terminal.

## 3. What this changes

- **`48` §1's four become twenty-three**, and its "either way" reading resolves to
  "reserved". The behaviour as shipped is unchanged: calling any of them hangs.
- **Thirteen of the sixteen `B0` slots this project has not implemented are these.** The
  real functions left in that table are `B0(00h)`/`B0(01h)` (kernel `malloc`/`free`),
  `B0(12h)`-`B0(16h)` (the controller pad) and `B0(51h)`/`B0(53h)` (Shift-JIS font address
  helpers — `B0(51h)` compares against `0x8140` and `0x84BF`, which are Shift-JIS
  boundaries). None of them is DMA, GPU or SPU.
- **`HEAP-9`'s decision stands for all of them.** They stay on the unimplemented stub, which
  returns rather than hanging, and `tools/checkimage.py` now pins that so a later group
  cannot fill one without deciding to.

## 4. What this leaves

- **What the twenty reserved-and-unused slots are for.** Nothing in the image names them,
  so nothing here can. A second reference image that filled any of them would answer it.
- **The ROM `exit` at `0xBFC0C7xx`**, and which number publishes it.
- **`0xBFC06FBC`, `0xBFC0D5B0` and `0xBFC0D5CC`**, the three `A0(A1h)` sites outside the
  CD-ROM's file system.
- `0xF0000010`'s name. Narrowed by §2c, not closed.
