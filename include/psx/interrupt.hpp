#pragma once

// The timer and VBLANK interrupt nodes.
//
// Implements docs/spec/14-interrupt-nodes.md.
//
// Two things here are easy to get wrong and expensive:
//
//   * Acknowledging is `I_STAT = ~bit`. I_STAT bits are cleared by writing 0 and preserved
//     by writing 1, so writing `bit` clears every source EXCEPT this one.
//   * A verifier must require both I_MASK and I_STAT. Testing only I_STAT services a
//     masked source whenever another source raises the line.

#include <stdint.h>

extern "C" {

// The four sources C0(00h) installs, in registration order.
enum PsxIrqSource : int32_t {
  kPsxIrqTimer0 = 0,
  kPsxIrqTimer1 = 1,
  kPsxIrqTimer2 = 2,
  kPsxIrqVblank = 3,
  kPsxIrqSourceCount = 4,
};

// I_STAT/I_MASK bit for each source. VBLANK is bit 0; the timers are bits 4 to 6.
uint32_t psxIrqBit(PsxIrqSource source);

// Event class each source reports under. VBLANK is 0xF2000003 -- the numbering treats it
// as a fourth root counter rather than giving it a class of its own.
int32_t psxIrqEventClass(PsxIrqSource source);

// Spec every source reports with.
inline constexpr int32_t kPsxIrqEventSpec = 2;

// True when this source should be claimed: it must be both unmasked and pending.
bool psxIrqPending(PsxIrqSource source, uint32_t i_stat, uint32_t i_mask);

// The word to store into I_STAT to acknowledge this source, leaving other pending bits
// alone.
uint32_t psxIrqAckWord(PsxIrqSource source);

// C0(00h). Masks the four sources, enables them, registers their nodes in `priority`, and
// zeroes the three root counters.
void psxEnqueueTimerAndVblankIrqs(int32_t priority);

}  // extern "C"
