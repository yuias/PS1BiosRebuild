# Clean-Room Policy

This project reimplements the PlayStation BIOS so that the result can be used in
place of a retail ROM by emulators. The reference images in `assets/` are read
during analysis. This document states the rules the project follows and, just as
importantly, where the current process falls short of a textbook clean room.

## What "clean room" means here

A textbook clean-room process separates two roles:

- **Analysts** examine the original artefact and write a specification that
  describes *behaviour and interfaces* only.
- **Implementers** never see the original artefact. They work solely from the
  specification.

The separation is what makes the output defensible: the implementers cannot have
copied expression they never saw.

## Where this project actually stands

**The separation is not currently enforced.** The same contributor (human or
agent) reads the reference disassembly and writes the implementation. That means
the process is *specification-driven reverse engineering*, not a clean room, and
it should not be described as one in any release material until the roles are
genuinely split.

This is a known limitation, recorded here deliberately rather than glossed over.
Anyone intending to rely on the clean-room property should split the roles first.

## Rules that *are* enforced

1. **Reference images are never committed.** `assets/*` is gitignored. The images
   are inputs to analysis on a contributor's machine only.
2. **No verbatim transfer of original code.** Implementation files are written
   from the specifications in `docs/spec/`, not transcribed from disassembly.
   Where our output happens to be instruction-identical to the original — the
   memory controller init is one such region — it is because the values are
   dictated by the hardware and the ordering is dictated by how the hardware
   latches them. That is a fact about the machine, not expression.
3. **No original strings, artwork, or branding.** Vendor names, copyright
   notices, board IDs, logos and the startup animation are not reproduced. Our
   identification block and version banner carry our own text. Placement is
   matched only where a tool reads a fixed offset.

   The largest single case is the **Shift-JIS font**: 104 KB of bitmap glyphs, a
   fifth of the reference image, which `B0(51h)` returns the address of. The
   interface is reproduced and the glyphs are not — `tools/makefont.py` builds
   an equivalent table from freely-licensed material at build time. That is the
   project's only third-party dependency; `licenses/README.md` records its
   provenance and reproduces both licences that apply to it.
4. **Specifications state behaviour and rationale, not code.** `docs/spec/`
   describes what must happen and why the hardware requires it.
   `docs/analysis/` holds the observations that produced those requirements and
   is explicitly the analyst-side artefact.
5. **Analysis is reproducible.** Every claim in `docs/analysis/` names the
   command that produces it, so a reviewer can check it without trusting the
   write-up.

## Trademarks and compatibility

"PlayStation" and "PS one" are trademarks of Sony Interactive Entertainment. This
project is unaffiliated. The goal is interoperability: a functional replacement
that lets software written for the platform run without a retail ROM.

Notably, the copyright-string check that retail consoles apply to discs is a
*protection mechanism*, not a function we need for emulator use. It is out of
scope and will not be implemented.

## Prior art

`OpenBIOS` (part of PCSX-Redux) is an existing open reimplementation. It is
worth reading for its *specification* content — what the kernel functions do —
and this project's documentation cites psx-spx and similar community references
where they corroborate an observation. Reading another reimplementation's source
is a separate question from reading the original ROM; contributors intending to
preserve the clean-room property should treat both as restricted.
