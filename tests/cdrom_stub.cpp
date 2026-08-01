// Host-side substitutes for the CD-ROM driver's target-only calls (CDI-10).

#include "cdrom_stub.hpp"

uint8_t g_fakeCdRegs[kFakeCdIndexes][kFakeCdRegs];
uint8_t g_fakeCdIndex = 0;
uint8_t g_fakeCdIndexStatus = 0;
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
int32_t g_fakeCdDeliverSpecs[kMaxFakeCdDelivers];
int32_t g_fakeCdUndeliverSpecs[kMaxFakeCdUndelivers];
int32_t g_fakeCdUndelivers = 0;
uint8_t g_fakeCdResponse[kMaxFakeCdResponse];
int32_t g_fakeCdResponseCount = 0;
int32_t g_fakeCdResponseRead = 0;
uint32_t g_fakeCdDelays[2];
uint32_t g_fakeDpcr = 0;
void* g_fakeDma3Madr = nullptr;
uint32_t g_fakeDma3Bcr = 0;
uint32_t g_fakeDma3Chcr = 0;
int32_t g_fakeDma3Starts = 0;
int32_t g_fakeCdCriticalEnters = 0;
int32_t g_fakeCdCriticalExits = 0;

void armFakeCdResponse(const uint8_t* bytes, int32_t count) {
  g_fakeCdResponseCount = count < kMaxFakeCdResponse ? count : kMaxFakeCdResponse;
  g_fakeCdResponseRead = 0;
  for (int32_t i = 0; i < g_fakeCdResponseCount; ++i) {
    g_fakeCdResponse[i] = bytes[i];
  }
}

void resetFakeCd() {
  for (int32_t i = 0; i < kFakeCdIndexes; ++i) {
    for (int32_t r = 0; r < kFakeCdRegs; ++r) {
      g_fakeCdRegs[i][r] = 0;
    }
  }
  g_fakeCdIndex = 0;
  g_fakeCdIndexStatus = 0;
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
  g_fakeCdUndelivers = 0;
  g_fakeCdResponseCount = 0;
  g_fakeCdResponseRead = 0;
  g_fakeCdDelays[0] = 0;
  g_fakeCdDelays[1] = 0;
  g_fakeDpcr = 0;
  g_fakeDma3Madr = nullptr;
  g_fakeDma3Bcr = 0;
  g_fakeDma3Chcr = 0;
  g_fakeDma3Starts = 0;
  g_fakeCdCriticalEnters = 0;
  g_fakeCdCriticalExits = 0;
  psxInitCdIrqState();
  psxInitCdCmdState();
}

extern "C" {

uint8_t psxCdRegRead(int32_t reg) {
  if (reg == 0) {
    return static_cast<uint8_t>(g_fakeCdIndex | g_fakeCdIndexStatus);
  }
  // The response FIFO is register 1 whatever the index, which is how the driver reads it.
  if (reg == 1 && g_fakeCdResponseRead < g_fakeCdResponseCount) {
    return g_fakeCdResponse[g_fakeCdResponseRead++];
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
  if (g_fakeCdDelivers < kMaxFakeCdDelivers) {
    g_fakeCdDeliverSpecs[g_fakeCdDelivers] = spec;
  }
  ++g_fakeCdDelivers;
  g_fakeCdLastDeliverClass = class_;
  g_fakeCdLastDeliverSpec = spec;
}

void psxRomUnDeliverEvent(int32_t, int32_t spec) {
  if (g_fakeCdUndelivers < kMaxFakeCdUndelivers) {
    g_fakeCdUndeliverSpecs[g_fakeCdUndelivers] = spec;
  }
  ++g_fakeCdUndelivers;
}

void psxCdIrqMaskWrite(uint32_t value) { g_fakeIMask = value; }

void psxCdDelayWrite(int32_t which, uint32_t value) {
  g_fakeCdDelays[which == 0 ? 0 : 1] = value;
}

uint32_t psxDpcrRead() { return g_fakeDpcr; }

void psxDpcrWrite(uint32_t value) { g_fakeDpcr = value; }

void psxDma3Write(void* madr, uint32_t bcr, uint32_t chcr) {
  g_fakeDma3Madr = madr;
  g_fakeDma3Bcr = bcr;
  g_fakeDma3Chcr = chcr;
  ++g_fakeDma3Starts;
}

void psxRomEnterCriticalSection() { ++g_fakeCdCriticalEnters; }

void psxRomExitCriticalSection() { ++g_fakeCdCriticalExits; }

}  // extern "C"
