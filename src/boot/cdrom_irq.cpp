// The CD-ROM's interrupt plumbing.
//
// Implements docs/spec/37-cdrom-interrupts.md.
//
// SYS-11a: ROM-resident, and it has to be. Every entry point here is an A-function in the
// reference, so all of it belongs in one region.
//
// The register accesses, the settle delay and the three vector crossings are in
// src/boot/cdrom_rom_shim.cpp (CDI-10); everything in this file is portable.

#include <psx/cdrom.hpp>

#include <psx/cdrom_cmd.hpp>
#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// CDI-3: the two nodes, in the order EnqueueCdIntr registers them.
PsxExcNode g_node[2];

// CDI-4: the whole of I_STAT at the last interrupt either verifier looked at, written
// before the source test rather than after it.
int32_t g_lastStatus;

// CDI-5: what the DMA still owes. Group 2 sets it; the verifier counts it down.
int32_t g_sectorsLeft;
// Cleared by the DMA verifier and read by nothing yet.
int32_t g_dmaBusy;

// CDI-6: both start clear, so the driver acknowledges nothing until something opts in.
int32_t g_autoAck[2];

// CDI-9: the stub's whole content.
int32_t g_lastCause;
int32_t g_causeCount;

// CDI-4: the drive's flag register, index 1.
constexpr uint8_t kCauseMask = 0x07;
constexpr uint8_t kExtraMask = 0x18;

}  // namespace

extern "C" {

void psxInitCdIrqState() {
  for (int32_t i = 0; i < 2; ++i) {
    g_node[i].next = nullptr;
    g_node[i].handler = nullptr;
    g_node[i].verifier = nullptr;
    g_autoAck[i] = 0;
  }
  g_lastStatus = 0;
  g_sectorsLeft = 0;
  g_dmaBusy = 0;
  g_lastCause = 0;
  g_causeCount = 0;
}

void psxEnqueueCdIntr() {
  g_node[0].next = nullptr;
  g_node[0].handler = &psxCdIrqHandler;
  g_node[0].verifier = &psxCdIrqVerifier;
  // CDI-3: chain 0, where the card uses 2 and the default node 3 -- so these are walked
  // before every other client of the exception path.
  psxRomSysEnqIntRP(0, &g_node[0]);

  g_node[1].next = nullptr;
  g_node[1].handler = &psxCdDmaIrqHandler;
  g_node[1].verifier = &psxCdDmaIrqVerifier;
  psxRomSysEnqIntRP(0, &g_node[1]);
}

void psxDequeueCdIntr() {
  psxRomSysDeqIntRP(0, &g_node[0]);
  psxRomSysDeqIntRP(0, &g_node[1]);
}

int32_t psxCdIrqVerifier() {
  // CDI-4: the mask first, so a masked interrupt does not even reach g_lastStatus.
  if ((psxCdIrqMask() & PSX_IRQ_CD) == 0) {
    return 0;
  }
  g_lastStatus = static_cast<int32_t>(psxCdIrqStat());
  if ((static_cast<uint32_t>(g_lastStatus) & PSX_IRQ_CD) == 0) {
    return 0;
  }

  psxCdRegWrite(PSX_CD_INDEX_OFF, 1);
  // One read, two fields: `extra` is taken before either acknowledge lands, so the second
  // store writes back a value that predates the first.
  const uint8_t flags = psxCdRegRead(PSX_CD_REG3_OFF);
  const uint8_t cause = flags & kCauseMask;
  const uint8_t extra = flags & kExtraMask;

  if (cause != 0) {
    psxCdRegWrite(PSX_CD_INDEX_OFF, 1);
    psxCdRegWrite(PSX_CD_REG3_OFF, kCauseMask);
    psxCdSettle();
  }
  if (extra != 0) {
    psxCdRegWrite(PSX_CD_INDEX_OFF, 1);
    psxCdRegWrite(PSX_CD_REG3_OFF, extra);
    psxCdSettle();
  }

  if (cause >= 1 && cause <= kPsxCdCauseCount) {
    psxCdOnInterrupt(cause);
  }
  // CDI-4: claimed on every path past the source test, including a cause of 0, 6 or 7,
  // which dispatch to nothing.
  return 1;
}

int32_t psxCdDmaIrqVerifier() {
  if ((psxCdIrqMask() & PSX_IRQ_CD_DMA) == 0) {
    return 0;
  }
  g_lastStatus = static_cast<int32_t>(psxCdIrqStat());
  if ((static_cast<uint32_t>(g_lastStatus) & PSX_IRQ_CD_DMA) == 0) {
    return 0;
  }

  // The low 24 bits hold the enables and are preserved; the high byte is the flags.
  psxDicrWrite((psxDicrRead() & 0x00FFFFFFu) | PSX_DICR_ACK_CD);

  // CDI-5: decremented before the test, so an interrupt that arrives with the count
  // already at zero wraps it rather than reporting again.
  --g_sectorsLeft;
  if (g_sectorsLeft == 0) {
    psxRomDeliverEvent(kPsxCdEventClass, kPsxCdSpecComplete);
  }
  g_dmaBusy = 0;
  return 1;
}

void psxCdIrqHandler(int32_t unused) {
  (void)unused;
  // CDI-6: with the flag clear the interrupt stays asserted and the exception carries on
  // to the next node -- the verifier has already claimed it either way.
  if (g_autoAck[0] == 0) {
    return;
  }
  psxCdIrqAck(PSX_IRQ_CD);
  psxRomReturnFromException();
}

void psxCdDmaIrqHandler(int32_t unused) {
  (void)unused;
  if (g_autoAck[1] == 0) {
    return;
  }
  psxCdIrqAck(PSX_IRQ_CD_DMA);
  psxRomReturnFromException();
}

int32_t psxSetCdIrqAutoAck(int32_t which, int32_t value) {
  // CDI-6a: the reference indexes two words with no check at all. HEAP-0 stops there.
  if (which < 0 || which > 1) {
    return 0;
  }
  const int32_t previous = g_autoAck[which];
  g_autoAck[which] = value;
  return previous;
}

void psxCdEnableIrqs() {
  psxCdRegWrite(PSX_CD_INDEX_OFF, 1);
  // All five causes. Index 1's second register is the enable.
  psxCdRegWrite(PSX_CD_REG2_OFF, 0x1F);
}

void psxCdOnInterrupt(int32_t cause) {
  // CDI-9 was a stub; CDC-11 fills it. The recording stays, because the choice of cause is
  // still this group's and a test of the dispatch should not have to reason about what a
  // cause then does.
  g_lastCause = cause;
  ++g_causeCount;

  switch (cause) {
    case 1:
      psxCdOnDataReady();
      return;
    case 2:
      psxCdOnComplete();
      return;
    case 3:
      psxCdOnAcknowledge();
      return;
    case 4:
      psxCdOnDataEnd();
      return;
    case 5:
      psxCdOnError();
      return;
    default:
      return;
  }
}

int32_t psxCdLastCause() { return g_lastCause; }

int32_t psxCdCauseCount() { return g_causeCount; }

int32_t psxCdLastStatus() { return g_lastStatus; }

void psxSetCdSectorCount(int32_t sectors) { g_sectorsLeft = sectors; }

void psxSetCdDmaBusy(int32_t busy) { g_dmaBusy = busy; }

int32_t psxCdSectorCount() { return g_sectorsLeft; }

PsxExcNode* psxCdIrqNode(int32_t which) {
  if (which < 0 || which > 1) {
    return nullptr;
  }
  return &g_node[which];
}

}  // extern "C"
