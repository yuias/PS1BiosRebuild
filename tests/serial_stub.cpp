// Host-side definitions of the serial console's target-only calls (SIO-13).
//
// A fake SCN2681, plus direct calls where the target needs the C0 vector.

#include "serial_stub.hpp"

#include "file_stub.hpp"

#include <psx/console_ring.hpp>
#include <psx/file.hpp>

DuartWrite g_duartWrites[kMaxDuartWrites];
uint32_t g_duartWriteCount = 0;
char g_duartTx[kPsxSerialUnits][kMaxDuartBytes];
uint32_t g_duartTxCount[kPsxSerialUnits];
uint8_t g_duartStatusExtra[kPsxSerialUnits];
bool g_duartTxReady = true;
uint32_t g_duartSpins = 0;
int32_t g_postCodes[kMaxDuartWrites];
uint32_t g_postCodeCount = 0;
uint32_t g_cdevScanCalls = 0;
void (*g_onCdevScan)() = nullptr;

namespace {

char g_rx[kPsxSerialUnits][kMaxDuartBytes];
uint32_t g_rxHead[kPsxSerialUnits];
uint32_t g_rxTail[kPsxSerialUnits];

}  // namespace

void testSerialFeed(int32_t unit, const char* bytes, uint32_t count) {
  for (uint32_t i = 0; i < count && g_rxHead[unit] < kMaxDuartBytes; ++i) {
    g_rx[unit][g_rxHead[unit]++] = bytes[i];
  }
}

uint32_t testSerialPending(int32_t unit) { return g_rxHead[unit] - g_rxTail[unit]; }

void resetTestSerial() {
  g_duartWriteCount = 0;
  g_duartSpins = 0;
  g_postCodeCount = 0;
  g_cdevScanCalls = 0;
  g_onCdevScan = nullptr;
  g_duartTxReady = true;
  for (int32_t unit = 0; unit < kPsxSerialUnits; ++unit) {
    g_duartTxCount[unit] = 0;
    g_duartStatusExtra[unit] = 0;
    g_rxHead[unit] = 0;
    g_rxTail[unit] = 0;
  }
}

extern "C" {

uint8_t psxDuartRead(int32_t unit, uint32_t reg) {
  if (reg == kPsxDuartStatus) {
    uint8_t status = g_duartStatusExtra[unit];
    if (testSerialPending(unit) != 0) {
      status |= kPsxDuartRxReady;
    }
    if (g_duartTxReady) {
      status |= kPsxDuartTxReady;
    }
    return status;
  }
  if (reg == kPsxDuartHolding) {
    // An empty queue reads as zero, which is what an idle receiver would give. The
    // driver only reads this after seeing kPsxDuartRxReady, except on SIO-9a's drain.
    return testSerialPending(unit) == 0
               ? 0
               : static_cast<uint8_t>(g_rx[unit][g_rxTail[unit]++]);
  }
  return 0;
}

void psxDuartWrite(int32_t unit, uint32_t reg, uint8_t value) {
  if (g_duartWriteCount < kMaxDuartWrites) {
    g_duartWrites[g_duartWriteCount] = DuartWrite{unit, reg, value};
  }
  ++g_duartWriteCount;
  if (reg == kPsxDuartHolding && g_duartTxCount[unit] < kMaxDuartBytes) {
    g_duartTx[unit][g_duartTxCount[unit]++] = static_cast<char>(value);
  }
}

void psxDuartWriteShared(uint32_t reg, uint8_t value) {
  if (g_duartWriteCount < kMaxDuartWrites) {
    g_duartWrites[g_duartWriteCount] = DuartWrite{-1, reg, value};
  }
  ++g_duartWriteCount;
}

void psxDuartSpin(int32_t /*count*/) {
  // The count is time, not behaviour. Only that one happened is worth recording -- a
  // host test that actually counted to 0x7530 would be measuring the host.
  ++g_duartSpins;
}

void psxSerialPostCode(int32_t code) {
  if (g_postCodeCount < kMaxDuartWrites) {
    g_postCodes[g_postCodeCount] = code;
  }
  ++g_postCodeCount;
}

char* psxBufferPointer(PsxTargetAddr buffer) {
  return const_cast<char*>(static_cast<const char*>(testBufferPointer(buffer)));
}

// SIO-13: four C0 vector calls on the target. No boundary here.
void psxRomCdevInput(PsxConsoleRing* ring, int32_t c) { psxCdevInput(ring, c); }

void psxRomCdevScan() {
  ++g_cdevScanCalls;
  if (g_onCdevScan != nullptr) {
    g_onCdevScan();
  }
  psxSyncOpenFiles();
}

int32_t psxRomCircGetc(PsxConsoleRing* ring) { return psxCircGetc(ring); }

void psxRomIoAbort(const char* a, const char* b) { psxIoAbort(a, b); }

// SIO-12: A0(98h) through the vector on the target.
void psxVectorAddSerialTty() { psxAddConsoleDevice(); }

}  // extern "C"
