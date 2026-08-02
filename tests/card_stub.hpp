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
// PAD-6a: the status register. Bit 0 is the transmitter, bit 1 the receiver. Both ready
// at rest, so neither the card's spin (PROTO-3b) nor the pad's two spin here.
extern uint16_t g_cardPortStatus;
// PAD-6b: a fake device that raises the port's interrupt for every byte handed to it,
// which is what the pad's bounded waits look for. Off at rest, so a card test's poll
// times out the way it always has.
extern bool g_cardPortAutoAck;

inline constexpr uint32_t kMaxPortWrites = 16;
struct CardPortWrite {
  uint32_t reg;
  uint16_t value;
};
extern CardPortWrite g_cardPortWrites[kMaxPortWrites];
extern uint32_t g_cardPortWriteCount;

// PROTO-10: a fake card. Reads pop from what a test scripted; writes are logged.
inline constexpr uint32_t kMaxCardBytes = 512;
extern uint8_t g_cardIn[kMaxCardBytes];
extern uint32_t g_cardInCount;
extern uint32_t g_cardInIndex;
extern uint8_t g_cardOut[kMaxCardBytes];
extern uint32_t g_cardOutCount;

void testCardRespond(const uint8_t* bytes, uint32_t count);
void testCardRespond(uint8_t byte);

void resetTestCard();
