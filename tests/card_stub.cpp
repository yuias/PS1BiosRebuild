// Host-side substitutes for the card lifecycle's target-only calls (CARD-9).
//
// I_MASK is a variable here and the critical sections are counters, so a test can assert
// that StartCard did all three and in what order relative to the chain registration.

#include "card_stub.hpp"

uint32_t g_cardIrqMask = 0;
uint32_t g_cardIrqStat = 0;
uint16_t g_cardPortControl = 0;
uint16_t g_cardPortStatus = 0x03;
bool g_cardPortAutoAck = false;

namespace {
// The acknowledge is raised lazily, on the next look at I_STAT, because the driver
// clears the bit immediately after handing the byte over (PAD-6a) -- a device that had
// already raised it would be acknowledged out of existence.
bool g_cardPortAckPending = false;
}  // namespace
CardPortWrite g_cardPortWrites[kMaxPortWrites];
uint32_t g_cardPortWriteCount = 0;
uint32_t g_cardCriticalDepth = 0;
uint32_t g_cardCriticalEnters = 0;
uint8_t g_cardIn[kMaxCardBytes];
uint32_t g_cardInCount = 0;
uint32_t g_cardInIndex = 0;
uint8_t g_cardOut[kMaxCardBytes];
uint32_t g_cardOutCount = 0;

void testCardRespond(const uint8_t* bytes, uint32_t count) {
  for (uint32_t i = 0; i < count && g_cardInCount < kMaxCardBytes; ++i) {
    g_cardIn[g_cardInCount++] = bytes[i];
  }
}

void testCardRespond(uint8_t byte) { testCardRespond(&byte, 1); }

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
  g_cardPortStatus = 0x03;
  g_cardPortAutoAck = false;
  g_cardPortAckPending = false;
  g_cardPortWriteCount = 0;
  g_cardIrqMask = 0;
  g_cardCriticalDepth = 0;
  g_cardCriticalEnters = 0;
  g_cardInCount = 0;
  g_cardInIndex = 0;
  g_cardOutCount = 0;
}

extern "C" {

void psxCardUnmaskVblank() { g_cardIrqMask |= 0x01; }

void psxCardEnterCriticalSection() {
  ++g_cardCriticalDepth;
  ++g_cardCriticalEnters;
}

void psxCardExitCriticalSection() { --g_cardCriticalDepth; }

uint32_t psxCardIrqStat() {
  if (g_cardPortAckPending) {
    g_cardPortAckPending = false;
    g_cardIrqStat |= 0x80;
  }
  return g_cardIrqStat;
}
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

// An exhausted queue reads as 0xFF, which is what an absent card looks like -- and what
// every protocol step below the first rejects.
uint8_t psxCardReadPortData() {
  return g_cardInIndex < g_cardInCount ? g_cardIn[g_cardInIndex++] : 0xFF;
}

void psxCardWritePortData(uint8_t value) {
  if (g_cardOutCount < kMaxCardBytes) {
    g_cardOut[g_cardOutCount] = value;
  }
  ++g_cardOutCount;
  if (g_cardPortAutoAck) {
    g_cardPortAckPending = true;
  }
}

uint16_t psxCardReadPortStatus() { return g_cardPortStatus; }
void psxCardWritePortBaud(uint16_t value) { recordPortWrite(0x0E, value); }
void psxCardWritePortMode(uint16_t value) { recordPortWrite(0x08, value); }

}  // extern "C"
