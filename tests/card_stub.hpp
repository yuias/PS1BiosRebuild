#pragma once

// Host-side substitutes for the card lifecycle's target-only calls (CARD-9).

#include <psx/card.hpp>

// CARD-7a: I_MASK, as a variable. Bit 0 is VBLANK.
extern uint32_t g_cardIrqMask;

// Zero at rest. A non-zero depth after a call means an ExitCriticalSection went missing.
extern uint32_t g_cardCriticalDepth;
extern uint32_t g_cardCriticalEnters;

void resetTestCard();
