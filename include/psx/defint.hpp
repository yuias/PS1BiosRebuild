#pragma once

// The default interrupt node: C0(0Ch), C0(0Dh).
//
// Implements docs/spec/19-default-interrupts.md.
//
// The other interrupt registration. docs/spec/14-interrupt-nodes.md covers three timers
// and VBLANK with a verifier/handler pair each; this is one verifier-only node covering
// all eleven I_STAT sources, and it is the only reporter for CD-ROM, DMA, GPU, SPU, SIO,
// PIO and the controller/memory-card line.
//
// Three things about it are counter-intuitive:
//
//   * It never claims the interrupt. The verifier returns 0 on every path, so the chain
//     walk continues past it.
//   * Its acknowledge clears NOTHING by default. InitDefInt zeroes the auto-ack flags,
//     and the resulting store is I_STAT = 0xFFFFFFFF, which preserves every bit.
//   * Timer 2 is reported under Timer 1's class, and 0xF0000007 is delivered by nothing.

#include <stdint.h>

extern "C" {

// One per I_STAT bit, 0 through 10.
inline constexpr uint32_t kPsxDefIntSourceCount = 11;

// Every source reports with this spec, unlike the timer nodes' 2.
inline constexpr int32_t kPsxDefIntEventSpec = 0x1000;

// DEFI-3: the source examined at `order`, 0 through 10. Not the bit order -- the
// reference's sequence is preserved because it is observable when several sources are
// pending at once.
uint32_t psxDefIntBit(uint32_t order);

// DEFI-3/DEFI-3a: the class that source reports under. Timer 1 and Timer 2 share
// 0xF0000006; nothing ever delivers 0xF0000007.
int32_t psxDefIntEventClass(uint32_t order);

// True when this source should be reported: unmasked and pending, as in IRQ-5.
bool psxDefIntPending(uint32_t order, uint32_t i_stat, uint32_t i_mask);

// C0(0Dh). Opts a source in or out of the acknowledge below. `spec` is an I_STAT bit
// number, not an order. DEFI-6: out of range this does nothing, where the reference
// writes past its table.
void psxSetIrqAutoAck(int32_t spec, int32_t flag);

// DEFI-5: the single word stored into I_STAT after the deliveries. Built from the flags
// rather than from what fired, so it clears an opted-in source whether or not it was
// pending -- and with no flags set it is 0xFFFFFFFF, which clears nothing.
uint32_t psxDefIntAckWord();

// Zeroes every flag. Split out of psxInitDefInt so the flags stay with the logic that
// reads them while the registration stays with the node (DEFI-8).
void psxClearIrqAutoAck();

// C0(0Ch). Zeroes the flags and registers the node in `priority`.
void psxInitDefInt(int32_t priority);

}  // extern "C"
