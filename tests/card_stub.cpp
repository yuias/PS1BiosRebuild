// Host-side substitutes for the card lifecycle's target-only calls (CARD-9).
//
// I_MASK is a variable here and the critical sections are counters, so a test can assert
// that StartCard did all three and in what order relative to the chain registration.

#include "card_stub.hpp"

uint32_t g_cardIrqMask = 0;
uint32_t g_cardIrqStat = 0;
uint16_t g_cardPortControl = 0;
CardPortWrite g_cardPortWrites[kMaxPortWrites];
uint32_t g_cardPortWriteCount = 0;
uint32_t g_cardCriticalDepth = 0;
uint32_t g_cardCriticalEnters = 0;

namespace {

void recordPortWrite(uint32_t reg, uint16_t value) {
  if (g_cardPortWriteCount < kMaxPortWrites) {
    g_cardPortWrites[g_cardPortWriteCount] = CardPortWrite{reg, value};
  }
  ++g_cardPortWriteCount;
}

}  // namespace

void resetTestCard() {
  g_cardIrqStat = 0;
  g_cardPortControl = 0;
  g_cardPortWriteCount = 0;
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

uint32_t psxCardIrqStat() { return g_cardIrqStat; }
uint32_t psxCardIrqMask() { return g_cardIrqMask; }

// IRQ-6: the target writes ~bit, which clears that source and preserves every other.
// Modelled as the clear it is, so a test reads I_STAT rather than the word written.
void psxCardAcknowledgeIrq(uint32_t bit) { g_cardIrqStat &= ~bit; }

void psxCardMaskIrq(uint32_t bit) { g_cardIrqMask &= ~bit; }

void psxCardIrqUnmask(uint32_t bit) { g_cardIrqMask |= bit; }

void psxCardWritePortControl(uint16_t value) {
  g_cardPortControl = value;
  recordPortWrite(0x0A, value);
}

uint16_t psxCardReadPortControl() { return g_cardPortControl; }
void psxCardWritePortBaud(uint16_t value) { recordPortWrite(0x0E, value); }
void psxCardWritePortMode(uint16_t value) { recordPortWrite(0x08, value); }

}  // extern "C"
