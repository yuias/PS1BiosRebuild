// Host-side substitutes for the card lifecycle's target-only calls (CARD-9).
//
// I_MASK is a variable here and the critical sections are counters, so a test can assert
// that StartCard did all three and in what order relative to the chain registration.

#include "card_stub.hpp"

uint32_t g_cardIrqMask = 0;
uint32_t g_cardCriticalDepth = 0;
uint32_t g_cardCriticalEnters = 0;

void resetTestCard() {
  g_cardIrqMask = 0;
  g_cardCriticalDepth = 0;
  g_cardCriticalEnters = 0;
}

extern "C" {

void psxCardUnmaskVblank() { g_cardIrqMask |= 0x01; }

void psxCardEnterCriticalSection() {
  ++g_cardCriticalDepth;
  ++g_cardCriticalEnters;
}

void psxCardExitCriticalSection() { --g_cardCriticalDepth; }

}  // extern "C"
