# Analysis: `setjmp` / `longjmp`

Covers `A0(13h)` and `A0(14h)`.

```sh
tools/romdis.py assets/SCPH-7000.bin --range 0xbfc02240 0xbfc022c0
```

## Identification

| Slot | Address (v4.0) | Size | Function |
| --- | --- | --- | --- |
| `A0(13h)` | `0xBFC02240` | `0x3C` | `setjmp(buf)` |
| `A0(14h)` | `0xBFC0227C` | `0x44` | `longjmp(buf, value)` |

Both are leaf functions with no prologue: `setjmp` is twelve stores plus a return,
`longjmp` twelve loads plus a return.

## `jmp_buf` layout

Read directly off the store offsets. `setjmp` writes `$gp` second but to offset
`0x2C`, so the store order and the layout differ — only the offsets matter.

| Offset | Register |
| --- | --- |
| `0x00` | `$ra` |
| `0x04` | `$sp` |
| `0x08` | `$fp` (`$30`) |
| `0x0C` | `$s0` (`$16`) |
| `0x10` | `$s1` (`$17`) |
| `0x14` | `$s2` (`$18`) |
| `0x18` | `$s3` (`$19`) |
| `0x1C` | `$s4` (`$20`) |
| `0x20` | `$s5` (`$21`) |
| `0x24` | `$s6` (`$22`) |
| `0x28` | `$s7` (`$23`) |
| `0x2C` | `$gp` (`$28`) |

**Total 48 bytes, twelve words.** The size is part of the interface: callers allocate
the buffer, so a different size would overrun whatever they declared.

## What is saved, and what is not

Saved: `$ra`, `$sp`, `$fp`, `$s0`-`$s7`, `$gp` — exactly the o32 callee-saved set plus
the return address and the global pointer. Nothing else needs saving, since a caller
cannot expect caller-saved registers to survive a call in the first place.

Not saved, and each omission has a consequence:

- **COP0 `Status`.** The interrupt mask and the current/previous/old
  kernel-mode bits are untouched. A `longjmp` out of a region that disabled
  interrupts leaves them disabled; one out of a region that enabled them leaves them
  enabled. Anything that changes `Status` and relies on unwinding to restore it will
  not work.
- **`$hi` / `$lo`.** A multiply or divide result in flight across the jump is lost.
  In practice the compiler consumes these immediately, so this is only a hazard for
  hand-written assembly.
- **The stack contents.** As with any `setjmp`, the frames below the saved `$sp` are
  not preserved — jumping into a frame that has already returned is undefined.

## `setjmp` returns 0; `longjmp` returns its argument verbatim

```
setjmp:   ... twelve stores ...
          move $v0, $zero
          jr   $ra

longjmp:  ... twelve loads ...
          move $v0, $a1
          jr   $ra
```

`longjmp` restores `$ra` from the buffer and returns through it, so control lands
where `setjmp` returned, with `$v0` holding the value passed to `longjmp`.

**`longjmp(buf, 0)` returns 0.** Standard C converts a zero `value` to 1 precisely so
that the `setjmp` call site can distinguish the two paths. This does not, so

```c
if (setjmp(buf)) { /* arrived via longjmp */ }
```

takes the false branch when something calls `longjmp(buf, 0)`.

## No validation

Neither function checks its buffer pointer. `setjmp(nullptr)` writes to address 0,
which on this machine is the exception vector area.
