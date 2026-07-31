# Analysis: `A0(B2h)`, and What `ioabort` Actually Does

A correction. `A0(B2h)` has been recorded as unread since `docs/analysis/26`, and three
requirements were written on the assumption that `ioabort` returns to its caller. It does
not: `A0(B2h)` is a `longjmp`.

Found while looking up `A0(97h)`'s address in the reference's A0 master table, which is
the only reason this was not found earlier — nothing before now had cause to read the
table rather than a thunk.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06700 0xbfc06728   # A0(B2h)
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc0227c 0xbfc02290   # A0(14h), longjmp
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06960 0xbfc069d0   # a caller's setjmp
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc06fa4 0xbfc06fd4   # what it lands in
tools/romdis.py assets/SCPH-7000.bin --slice 0x10000 0x8BF0 --vma 0x500 --range 0x2fc8 0x3000
```

## The A0 master table

`0xBFC04300`, 192 words, and it settles four addresses at once:

| Slot | Address | Function |
| --- | --- | --- |
| `A0(13h)` | `0xBFC02240` | `setjmp` |
| `A0(14h)` | `0xBFC0227C` | `longjmp` |
| `A0(96h)` | `0xBFC085B0` | the CD-ROM installer |
| `A0(97h)` | `0xBFC0C1FC` | the memory card installer |
| `A0(B2h)` | `0xBFC06700` | below |

## `A0(B2h)`

Six instructions:

```
A0(B2h)(code):
    longjmp(0xA000B980, code)      # A0(14h), by direct call -- both are in ROM
```

`0xA000B980` is a `jmp_buf`. That is the whole function.

## So `ioabort` does not return

```
ioabort(a, b):
    printf("ioabort exit:%s %s\n", a, b)
    A0(B2h)(1)
    jr $ra                          # DEAD
```

The trailing return exists because the compiler does not know `A0(B2h)` never comes back.
Nothing after an `ioabort` call runs — not the file allocator's `return 0`, not
`_circgetc`'s pop, not the serial console's `transfer` result.

**This is the same mistake `DEV-2a`/`FD-2b` are the convention for.** Both of those read a
table's users and concluded nothing published it, without reading the initialiser. Here a
function's own body was read and its `jr $ra` believed, without reading the call before it.
The rule generalises: *a `jr $ra` is not evidence that a function returns.*

## Where it lands

The ROM's boot path arms the buffer and treats a non-zero return as fatal — fourteen sites
do this, all in `0xBFC069xx`-`0xBFC06Exx`:

```
if (setjmp(0xA000B980) != 0) panic(901)
...
if (setjmp(0xA000B980) != 0) panic(921)
```

and `panic(line)` at `0xBFC06FA4` is

```
postCode(0x0F)
A0(A1h)(0x42, line)          # SystemError, type 'B'
```

So on a machine whose boot has armed the buffer, an `ioabort` prints its message, unwinds
to the boot path, posts `0x0F` and stops with a system error naming the source line. The
buffer is re-armed repeatedly as the boot proceeds, so the line number identifies the stage
that was running.

An `ioabort` before anything armed the buffer jumps through a zeroed `jmp_buf` — to
address `0`, the reset vector.

## What this changes

| Requirement | Said | Should say |
| --- | --- | --- |
| `FD-5a`, `CON-8` | the allocator's `0` reaches its caller | it does not; the machine stops |
| `RING-5a` | underflow diagnoses and then pops anyway | it never pops |
| `RING-8`, `RING-8a` | `ioabort` returns; the abort is deferred | it is a `longjmp` and is not deferred |
| `SIO-7e` | the bad-direction result is `ioabort`'s | there is no result |

The one requirement that survives intact is `RING-6`'s Ctrl-C branch: it calls `A0(B2h)`
directly, and "does not return" is what an abort on Ctrl-C should do. What changes there
is that it is now known rather than assumed.

## What this leaves

Settled: `A0(B2h)`, the abort path end to end, and why `ioabort`'s callers have dead code
after them.

Not settled:

- `A0(A1h)`, the system error entry point the panic ends in. Named by convention; not read.
- Whether anything other than the ROM boot arms the buffer. Fourteen sites were found and
  all of them are in the boot sequence.
