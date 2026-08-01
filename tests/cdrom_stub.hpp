#pragma once

// A fake CD-ROM part and the driver's three vector crossings (CDI-10).
//
// The drive's four registers are index-dependent, so the fake keeps a bank per index and
// a test writes the index the same way the driver does. I_STAT, I_MASK and DICR are
// plain words.

#include <psx/cdrom.hpp>

#include <stdint.h>

inline constexpr int32_t kFakeCdIndexes = 4;
inline constexpr int32_t kFakeCdRegs = 4;

// [index][register]. Register 0 is the index itself and is not banked.
extern uint8_t g_fakeCdRegs[kFakeCdIndexes][kFakeCdRegs];
extern uint8_t g_fakeCdIndex;
extern uint32_t g_fakeIStat;
extern uint32_t g_fakeIMask;
extern uint32_t g_fakeDicr;

// What the driver wrote where, so a test can assert the acknowledge sequence.
inline constexpr int32_t kMaxFakeCdWrites = 32;
struct FakeCdWrite {
  int32_t reg;
  uint8_t value;
  uint8_t index;
};
extern FakeCdWrite g_fakeCdWrites[kMaxFakeCdWrites];
extern int32_t g_fakeCdWriteCount;

// CDI-4a: counted rather than performed -- a host has no address zero to store to.
extern int32_t g_fakeCdSettles;

// The last I_STAT acknowledge, and how many there were.
extern uint32_t g_fakeCdLastAck;
extern int32_t g_fakeCdAcks;

// CDI-3: what psxRomSysEnqIntRP was handed, in order.
inline constexpr int32_t kMaxFakeCdEnqueues = 8;
struct FakeCdEnqueue {
  int32_t chain;
  PsxExcNode* node;
};
extern FakeCdEnqueue g_fakeCdEnqueues[kMaxFakeCdEnqueues];
extern int32_t g_fakeCdEnqueueCount;
extern FakeCdEnqueue g_fakeCdDequeues[kMaxFakeCdEnqueues];
extern int32_t g_fakeCdDequeueCount;

// B0(17h), which does not return on the target. Counted here.
extern int32_t g_fakeCdReturns;

// The driver's own deliveries, which share the memory card's stub.
extern int32_t g_fakeCdDelivers;
extern int32_t g_fakeCdLastDeliverClass;
extern int32_t g_fakeCdLastDeliverSpec;

void resetFakeCd();
