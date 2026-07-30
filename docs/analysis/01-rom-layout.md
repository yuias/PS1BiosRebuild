# ROM Layout of the Reference Images

All observations in this document were produced with `tools/romdis.py` and
`strings`/`xxd` against the images in `assets/`. Every address is stated both as
a ROM file offset and as the CPU address it appears at, since the ROM is mapped
at `0xBFC00000`.

## Reference images

| File | Size | SHA-1 | Board ID string (`0x12C`) | Version banner (`0x7FF32`) |
| --- | --- | --- | --- | --- |
| `SCPH-1000.bin` | 524288 | `343883a7b555646da8cee54aadd2795b6e7dd070` | `CEX-1000 KT-3  by S.O.` (at `0x129`) | *(absent)* |
| `SCPH-7000.bin` | 524288 | `77b10118d21ac7ffa9b35f9c4fd814da240eb3e9` | `CEX-7000/-7001 by K.S.` | `System ROM Version 4.0 08/18/97 J` |
| `SCPH-7502.bin` | 524288 | `8d5de56a79954f29e9006929ba3fed9b6a418c1d` | `CEX-3000/1001/1002 by K.S.` | `System ROM Version 4.1 12/16/97 E` |

`SCPH-1000` predates the version-banner convention, which is why it has no
string at `0x7FF32`. It is the earliest of the three and is useful as a
"minimal" reference: several later initialisation steps are simply absent, which
makes the mandatory parts easy to separate from the optional ones.

## Top-level map

Offsets are for `SCPH-7000` / `SCPH-7502`, which agree with each other
throughout the boot path. `SCPH-1000` differences are called out inline.

| ROM offset | CPU address | Size | Contents |
| --- | --- | --- | --- |
| `0x00000` | `0xBFC00000` | `0x70` | Reset stub. Sets ROM access timing and RAM size, then jumps past the ID block. |
| `0x00100` | `0xBFC00100` | `0x50` | ASCII identification block (vendor string, board ID). Not read by hardware. |
| `0x00150` | `0xBFC00150` | `~0x310` | Memory controller init, register clear, cache/BIU init, kernel relocation. See `02-boot-sequence.md`. |
| `0x00460` | `0xBFC00460` | — | ROM-resident helper routines reached from the post-relocation path. |
| `0x06EC4` | `0xBFC06EC4` | — | Continuation target of the `j` at `0xBFC00418`; further ROM-side init before the relocator at `0xBFC00420` runs. |
| `0x0DB51` (1000) / `0x0DFB1` | — | — | Kernel banner: `PS-X Realtime Kernel Ver.2.5`. |
| `0x0DBAD` (1000) / `0x0E00D` | — | — | `PS-X ROM monitor Ver.2.3`. |
| `0x0DC65` (1000) / `0x0E0C5` | — | — | `BOOTSTRAP LOADER Type C Ver 2.1   03-JUL-1994`. |
| `0x10000` | `0xBFC10000` | `0x8BF0` | **Kernel image.** Relocated to RAM `0x00000500`. |
| `0x16D34` | — | — | `PS-X Control PAD Driver  Ver 3.0`. |
| `0x167C0` (1000) | — | — | RCS tag `$Id: kmem.c,v 1.1 1994/01/24 ...`. |
| `0x48xxx`–`0x66xxx` | — | — | Further RCS tags (`sys.c`, `pad.c`, `intr.c`), indicating the source modules linked into this region. |
| `0x7FF32` | `0xBFC7FF32` | `0x22` | Version banner (7000/7502 only). |
| `0x7FF54` | `0xBFC7FF54` | `0x38` | Copyright banner (7000/7502 only). |

The image is exactly 512 KiB with no trailing padding run: the final byte is
part of the copyright banner region, so the whole address space is in use.

## Kernel relocation parameters

Identical across all three images:

- Source: ROM offset `0x10000`, addressed as `0xBFC10000`.
- Destination: RAM `0x00000500`, addressed as `0xA0000500` — the **uncached**
  kseg1 alias.
- Length: `0x8BF0` bytes, copied one 32-bit word at a time.
- Control transfer: `jr` to `0xA0000500`, i.e. execution continues uncached.

`SCPH-1000` runs the same loop but its code sits `0x10` bytes earlier
(`0xBFC00410` instead of `0xBFC00420`) because it omits one initialisation step
present in the later ROMs.

RAM `0x00000000`–`0x000004FF` is deliberately left below the relocation target:
that region holds the exception vectors and the kernel's own low-memory
structures, which the kernel populates itself rather than loading from ROM.

## Notes on the RCS tags

The tags (`kmem.c`, `sys.c`, `pad.c`, `intr.c`) are checked-in `$Id$` keywords
left by the original build. They are useful as *module boundaries*: a tag marks
the rodata of a translation unit, so the surrounding text region belongs to that
module. This gives a first-cut partition of the kernel into subsystems without
needing to follow control flow.

Dates in the tags (1994-01 through 1995-06) also bound the age of each module,
which helps explain why `SCPH-1000` and the v4.x ROMs share so much: the kernel
proper barely changed, while the shell and driver layers grew.
