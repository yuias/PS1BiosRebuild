#pragma once

// Host-side substitutes for the card lifecycle's target-only calls (CARD-9).

#include <psx/card.hpp>

// CARD-7a: I_MASK, as a variable. Bit 0 is VBLANK.
extern uint32_t g_cardIrqMask;

// Zero at rest. A non-zero depth after a call means an ExitCriticalSection went missing.
extern uint32_t g_cardCriticalDepth;
extern uint32_t g_cardCriticalEnters;

// SCHED-5: I_STAT, and the controller port's three halfword registers as a log.
extern uint32_t g_cardIrqStat;
extern uint16_t g_cardPortControl;

inline constexpr uint32_t kMaxPortWrites = 16;
struct CardPortWrite {
  uint32_t reg;
  uint16_t value;
};
extern CardPortWrite g_cardPortWrites[kMaxPortWrites];
extern uint32_t g_cardPortWriteCount;

void resetTestCard();
