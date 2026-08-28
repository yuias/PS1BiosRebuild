#pragma once

// Placement for ROM-resident code.
//
// A-functions execute in place from the BIOS ROM at 0xBFCxxxxx rather than from
// the relocated kernel image, which is why the A0 table needs installing at all.
// The link script gathers .text.rom into the ROM-resident output section.
//
// Both macros expand to nothing off-target so that the same translation units
// compile natively for tests/.

// SYS-11a: put this once, before the first definition, in a translation unit whose
// code belongs in ROM. It covers the whole file.
//
// Per-file rather than per-function because a function attribute cannot reach
// `namespace {}` helpers or anything the compiler generates. Marking only the exported
// functions left their helpers in the relocated kernel, which put a region boundary in
// the middle of a group -- and `j`/`jal` cannot cross one. That shipped undetected until
// an emulator ran the image; see docs/emulator-harness.md.
//
// A file is wholly ROM-resident or wholly kernel-resident. Do not mix A-functions with
// B/C-functions in one file.
#if defined(PSX_TARGET)
#define PSX_ROM_UNIT _Pragma("clang section text=\".text.rom\"")
#else
#define PSX_ROM_UNIT
#endif

// SINF-2: the identification block's own section, which the link script pins to
// 0xBFC00100. Off-target it is ordinary rodata, so tests/ reads the same struct.
#if defined(PSX_TARGET)
#define PSX_ROM_ID __attribute__((section(".romid")))
#else
#define PSX_ROM_ID
#endif

// Single-function placement. Prefer PSX_ROM_UNIT: this one cannot cover the callees a
// function acquires later, which is exactly how the boundary bug arose.
#if defined(PSX_TARGET)
#define PSX_ROM_TEXT __attribute__((section(".text.rom")))
#else
#define PSX_ROM_TEXT
#endif
