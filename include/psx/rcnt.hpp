#pragma once

// The root counter API: C0(0Ah), B0(02h)-B0(06h).
//
// Implements docs/spec/16-root-counters.md.
//
// This is the half of the interrupt work docs/spec/14-interrupt-nodes.md leaves out:
// C0(00h) registers nodes for three timers and VBLANK and then masks every source
// (IRQ-4), so nothing can start one until these exist.
//
// Three things here are counter-intuitive and deliberate:
//
//   * StartRCnt sets the I_MASK bit BEFORE it range-checks, so StartRCnt(3) unmasks
//     VBLANK and returns 0 -- it works and reports failure.
//   * StopRCnt does not range-check at all and always returns 1, so it is not the mirror
//     of StartRCnt.
//   * SetRCnt's `mode` is a BIOS-level encoding, not the hardware register, and its
//     0x0001 bit acts when CLEAR.

#include <stdint.h>

#include <psx/interrupt.hpp>

extern "C" {

// There are three root counters. VBLANK is a fourth interrupt source with a mask bit but
// no counter, which is where the asymmetries below come from. Must agree with
// PSX_RCNT_COUNT in <psx/hardware.inc>; rcnt_shim.cpp asserts it.
inline constexpr uint32_t kPsxRcntCount = 3;

// RCNT-3: the five B0 functions mask `spec` to 16 bits, so an event class works as a
// spec -- GetRCnt(1) and GetRCnt(0xF2000001) are the same call.
uint32_t psxRcntIndex(int32_t spec);

// True when `spec` names a real counter. ChangeClearRCnt does not use this: it neither
// masks nor range-checks.
bool psxRcntSpecValid(int32_t spec);

// I_MASK bit StartRCnt/StopRCnt act on. The reference's table has four entries, so spec 3
// resolves to VBLANK's bit; RCNT-8 returns 0 beyond that rather than reading past it.
uint32_t psxRcntMaskBit(int32_t spec);

// RCNT-4a: the word SetRCnt stores into the counter's mode register. Only bits 0x1, 0x10
// and 0x1000 of `mode` are read, and 0x1 acts when clear.
uint16_t psxRcntModeWord(int32_t mode);

// C0(0Ah). Swaps the per-source flag that decides whether the interrupt handler
// acknowledges (clears) that source, and returns the previous value. This is IRQ-6c's
// flag: setting it to 0 means the caller acknowledges I_STAT itself and still wants the
// event delivered.
//
// RCNT-8: out of range this writes nothing and returns 0, where the reference indexes
// its table raw.
int32_t psxChangeClearRCnt(int32_t spec, int32_t flag);

// Reads the same flag, for the interrupt handlers.
bool psxRcntClearEnabled(PsxIrqSource source);

// B0(02h)-B0(06h). Defined in src/kernel/rcnt_shim.cpp -- these touch the counter
// registers and I_MASK, so they are target-only (RCNT-10).
int32_t psxSetRCnt(int32_t spec, int32_t target, int32_t mode);
int32_t psxGetRCnt(int32_t spec);
int32_t psxStartRCnt(int32_t spec);
int32_t psxStopRCnt(int32_t spec);
int32_t psxResetRCnt(int32_t spec);

}  // extern "C"
