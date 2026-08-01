// Host-side substitutes for the CD-ROM driver's target-only calls (CDI-10).

#include "cdrom_stub.hpp"

uint8_t g_fakeCdRegs[kFakeCdIndexes][kFakeCdRegs];
uint8_t g_fakeCdIndex = 0;
uint32_t g_fakeIStat = 0;
uint32_t g_fakeIMask = 0;
uint32_t g_fakeDicr = 0;
FakeCdWrite g_fakeCdWrites[kMaxFakeCdWrites];
int32_t g_fakeCdWriteCount = 0;
int32_t g_fakeCdSettles = 0;
uint32_t g_fakeCdLastAck = 0;
int32_t g_fakeCdAcks = 0;
FakeCdEnqueue g_fakeCdEnqueues[kMaxFakeCdEnqueues];
int32_t g_fakeCdEnqueueCount = 0;
FakeCdEnqueue g_fakeCdDequeues[kMaxFakeCdEnqueues];
int32_t g_fakeCdDequeueCount = 0;
int32_t g_fakeCdReturns = 0;
int32_t g_fakeCdDelivers = 0;
int32_t g_fakeCdLastDeliverClass = 0;
int32_t g_fakeCdLastDeliverSpec = 0;

void resetFakeCd() {
  for (int32_t i = 0; i < kFakeCdIndexes; ++i) {
    for (int32_t r = 0; r < kFakeCdRegs; ++r) {
      g_fakeCdRegs[i][r] = 0;
    }
  }
  g_fakeCdIndex = 0;
  g_fakeIStat = 0;
  g_fakeIMask = 0;
  g_fakeDicr = 0;
  g_fakeCdWriteCount = 0;
  g_fakeCdSettles = 0;
  g_fakeCdLastAck = 0;
  g_fakeCdAcks = 0;
  g_fakeCdEnqueueCount = 0;
  g_fakeCdDequeueCount = 0;
  g_fakeCdReturns = 0;
  g_fakeCdDelivers = 0;
  g_fakeCdLastDeliverClass = 0;
  g_fakeCdLastDeliverSpec = 0;
  psxInitCdIrqState();
}

extern "C" {

uint8_t psxCdRegRead(int32_t reg) {
  if (reg == 0) {
    return g_fakeCdIndex;
  }
  return g_fakeCdRegs[g_fakeCdIndex][reg];
}

void psxCdRegWrite(int32_t reg, uint8_t value) {
  if (g_fakeCdWriteCount < kMaxFakeCdWrites) {
    g_fakeCdWrites[g_fakeCdWriteCount] = FakeCdWrite{reg, value, g_fakeCdIndex};
  }
  ++g_fakeCdWriteCount;
  if (reg == 0) {
    // The index register selects which bank the other three name, exactly as the part
    // does -- so a test that forgets to set it reads the wrong bank, like the driver.
    g_fakeCdIndex = value & 0x03;
    return;
  }
  g_fakeCdRegs[g_fakeCdIndex][reg] = value;
}

uint32_t psxCdIrqStat() { return g_fakeIStat; }

uint32_t psxCdIrqMask() { return g_fakeIMask; }

void psxCdIrqAck(uint32_t mask) {
  g_fakeCdLastAck = ~mask;
  ++g_fakeCdAcks;
  // The part's own rule: a written 0 clears, a written 1 preserves.
  g_fakeIStat &= ~mask;
}

uint32_t psxDicrRead() { return g_fakeDicr; }

void psxDicrWrite(uint32_t value) { g_fakeDicr = value; }

void psxCdSettle() { ++g_fakeCdSettles; }

void psxRomSysEnqIntRP(int32_t chain, PsxExcNode* node) {
  if (g_fakeCdEnqueueCount < kMaxFakeCdEnqueues) {
    g_fakeCdEnqueues[g_fakeCdEnqueueCount] = FakeCdEnqueue{chain, node};
  }
  ++g_fakeCdEnqueueCount;
}

void psxRomSysDeqIntRP(int32_t chain, PsxExcNode* node) {
  if (g_fakeCdDequeueCount < kMaxFakeCdEnqueues) {
    g_fakeCdDequeues[g_fakeCdDequeueCount] = FakeCdEnqueue{chain, node};
  }
  ++g_fakeCdDequeueCount;
}

void psxRomReturnFromException() {
  // On the target this does not come back. Counting it is the closest a host gets, and
  // every caller returns immediately afterwards anyway.
  ++g_fakeCdReturns;
}

void psxRomDeliverEvent(int32_t class_, int32_t spec) {
  ++g_fakeCdDelivers;
  g_fakeCdLastDeliverClass = class_;
  g_fakeCdLastDeliverSpec = spec;
}

}  // extern "C"
