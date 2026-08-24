# Inside the Unreachable Display Init

[`56`](56-gpu-driver.md) §8 established that `0xBFC00460`-`0xBFC00890` is reachable only
from itself, recorded the display sequence at its head, and left the rest of the region —
`0xBFC00778` in particular — unread. It has been on the reading list ever since
(`docs/project-state.md` §5.5).

Reading it stopped being optional when the boot screen chose to borrow the sequence: what
`0xBFC00460` calls is part of what `0xBFC00460` *is*.

Everything below is `tools/romdis.py assets/<image> --range <start> <end>`.

## 1. `0xBFC00800` — a rectangle fill, and the only one in the image

```
fill(x, y, w, h, r, g, b):            # w/h in $a2/$a3, the colour on the stack
    packet[0] = 0x28000000 | (b << 16) | (g << 8) | r
    packet[1] = (y     << 16) | x
    packet[2] = (y     << 16) | (x + w)
    packet[3] = ((y+h) << 16) | x
    packet[4] = ((y+h) << 16) | (x + w)
    A0(4Ah)(packet, 5)
```

Read out of `0xBFC00800`-`0xBFC0088C`. The colour arrives as three separate stack
arguments, is masked to a byte each, and is packed into `GP0(28)`'s command word —
**opaque flat-shaded four-point polygon**, in the vertex order the hardware wants
(top-left, top-right, bottom-left, bottom-right, which is two triangles sharing an edge).
The five words reach the GPU through `A0(4Ah)`, whose own disassembly at `0xBFC03FD0` is a
sync followed by `n` stores to `GP0` — matching `GPU-1`'s entry for it, derived
independently from the slot table.

**A polygon, not `GP0(02)`'s fill.** The distinction matters downstream and is the reason
this is worth a document: `GP0(28)` is a *drawing* command, so it is clipped to the drawing
area and shifted by the drawing offset that `GP0(E3)`/`GP0(E4)`/`GP0(E5)` set. `GP0(A0)`,
which `A0(46h)` uses, is a transfer and honours none of them.

## 2. `0xBFC00778` — it blanks the whole framebuffer

```
clearVram():
    fill(0x000, 0x000, 0x201, 0x101, 0, 0, 0)
    fill(0x000, 0x100, 0x201, 0x101, 0, 0, 0)
    fill(0x200, 0x000, 0x201, 0x101, 0, 0, 0)
    fill(0x200, 0x100, 0x201, 0x101, 0, 0, 0)
```

Four black quads over the four quadrants of the 1024x512 framebuffer, in the order
top-left, bottom-left, top-right, bottom-right. All three colour arguments are stores of
`$zero`.

**The sizes are `0x201` by `0x101`, one more than the quadrant in each direction, and that
is not a mistake.** The rasteriser excludes the right and bottom edges, so a quad 0x200
wide at x=0 covers 0..511 and leaves the column at 512 to the next one; the overlap is what
makes the seams meet. A reader who "corrects" the sizes to `0x200`/`0x100` gets four
one-pixel lines of whatever was there before.

It is called between the second and third `GP1(08)` of `56` §8's sequence, which is where
that document had to stop. So the answer to "what does the display init do in the middle of
setting the display mode" is: **it clears the screen**.

## 3. There is a second display init, at `0xBFC006C8`

`56` §8 recorded one sequence and implied it was the region's. It is not the only one.

```
initAndFill(r, g, b):                  # 0xBFC006C8
    A0(48h)(0x00000000)                # GP1(00) reset
    A0(48h)(0x03000000)                # GP1(03) display enable
    A0(48h)(0x06C40240)                # GP1(06) horizontal display range
    A0(49h)(0xE1000400)                # GP0(E1) draw mode
    A0(49h)(0xE3000000)                # GP0(E3) drawing area top-left
    A0(49h)(0xE407FFFF)                # GP0(E4) drawing area bottom-right
    A0(49h)(0xE5000000)                # GP0(E5) drawing offset
    A0(48h)(0x08000023)                # GP1(08) display mode
    fill(0, 0, 0x280, 0xF0, r, g, b)   # 640 x 240
```

and `0xBFC00698` calls it as `initAndFill(0, 0x45, 0)` — a dark green screen — after a
call to `0xBFC03900`, which is not read here.

Two differences from `56` §8's sequence are worth having written down:

- **`GP1(08)` is `0x08000023`, not `0x08000000`**, and it is sent **once** rather than
  three times. Bit 5 of the parameter is set, and the fill that follows is `0x280` by
  `0xF0` — 640 by 240 — where §8's `GP1(06)`/`GP1(07)` pair frames 256 by 240.
- **No `GP1(07)`.** The vertical range is left at whatever the reset left.

So the region holds at least two "sane setups" and they disagree about the mode. Both are
dead code (`56` §8: nothing in the 512 KB reaches any of it), so neither is more
authoritative than the other — which is worth saying, because §8's has been cited as *the*
reference setup and this project is about to borrow it.

## 4. What this settles and what it does not

Settled:

- `0xBFC00778` is a full-framebuffer clear, built from four `GP0(28)` quads
  (§2) — `docs/project-state.md` §5.5's entry for it closes.
- `0xBFC00800` is a general rectangle fill by flat-shaded polygon, and is the image's only
  one (§1).
- A second display init exists at `0xBFC006C8`, in 640x240 with the interlace bit set, and
  a caller at `0xBFC00698` that paints the screen dark green (§3).
- `A0(4Ah)` is confirmed from a second direction: `GPU-1` derived its shape from the slot
  table, and `0xBFC03FD0`'s disassembly agrees.

Not settled, and not needed by anything yet:

- **`0xBFC03900`**, called by `0xBFC00698` before the init. Unread.
- **Why the region contains two disagreeing setups.** Dead code explains that nothing had
  to reconcile them; it does not say which came first.
- **What the dark green is for.** A distinctive colour on a screen no code displays.
- The rest of `0xBFC00460`-`0xBFC00890` outside the three routines above.
