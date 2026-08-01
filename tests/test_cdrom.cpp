// Tests for docs/spec/37-cdrom-interrupts.md.

#include "cdrom_stub.hpp"

#include <psx/hardware.inc>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n", static_cast<int>(what.size()),
                what.data(), actual, expected);
    ++failures;
  }
}

// The drive raising its interrupt with `flags` in index 1's flag register.
void raiseDriveIrq(uint8_t flags) {
  g_fakeIMask = PSX_IRQ_CD;
  g_fakeIStat = PSX_IRQ_CD;
  g_fakeCdRegs[1][PSX_CD_REG3_OFF] = flags;
}

// -- CDI-3 ------------------------------------------------------------------------

void testEnqueueRegistersTwoNodesOnChainZero() {
  resetFakeCd();
  psxEnqueueCdIntr();

  expectEq(g_fakeCdEnqueueCount, 2, "CDI-3: two nodes");
  expectEq(g_fakeCdEnqueues[0].chain, 0, "CDI-3: chain 0, not the card's 2");
  expectEq(g_fakeCdEnqueues[1].chain, 0, "CDI-3: both of them");
  expect(g_fakeCdEnqueues[0].node == psxCdIrqNode(0), "CDI-3: the drive's node first");
  expect(g_fakeCdEnqueues[1].node == psxCdIrqNode(1), "CDI-3: then the DMA's");
  expect(psxCdIrqNode(0)->verifier == &psxCdIrqVerifier, "CDI-3: A0(90h) verifies");
  expect(psxCdIrqNode(0)->handler == &psxCdIrqHandler, "CDI-3: A0(92h) handles");
  expect(psxCdIrqNode(1)->verifier == &psxCdDmaIrqVerifier, "CDI-3: A0(91h) verifies");
  expect(psxCdIrqNode(1)->handler == &psxCdDmaIrqHandler, "CDI-3: A0(93h) handles");

  // CDI-3: not idempotent. StartCard deregisters first (CARD-5); this does not.
  psxEnqueueCdIntr();
  expectEq(g_fakeCdEnqueueCount, 4, "CDI-3: a second call enqueues both again");

  psxDequeueCdIntr();
  expectEq(g_fakeCdDequeueCount, 2, "CDI-3: and the mirror removes two");
  expectEq(g_fakeCdDequeues[0].chain, 0, "CDI-3: from chain 0");
}

// -- CDI-4 ------------------------------------------------------------------------

void testTheVerifierIgnoresAMaskedOrForeignInterrupt() {
  resetFakeCd();
  g_fakeIMask = 0;
  g_fakeIStat = PSX_IRQ_CD;
  expectEq(psxCdIrqVerifier(), 0, "CDI-4: masked, so not ours");
  expectEq(psxCdLastStatus(), 0, "CDI-4: and I_STAT is not even recorded");

  g_fakeIMask = PSX_IRQ_CD;
  g_fakeIStat = PSX_IRQ_CD_DMA;
  expectEq(psxCdIrqVerifier(), 0, "CDI-4: a different source");
  // CDI-4: written before the source test, so it holds the whole word regardless.
  expectEq(psxCdLastStatus(), PSX_IRQ_CD_DMA, "CDI-4: I_STAT is recorded anyway");
  expectEq(g_fakeCdWriteCount, 0, "CDI-4: and no register was touched");
}

void testTheVerifierAcknowledgesAndDispatches() {
  resetFakeCd();
  raiseDriveIrq(0x03);  // cause 3, no extra bits

  expectEq(psxCdIrqVerifier(), 1, "CDI-4: claimed");
  expectEq(psxCdCauseCount(), 1, "CDI-4: dispatched once");
  expectEq(psxCdLastCause(), 3, "CDI-4: on the low three bits");

  // The index is selected before the read, and again before the acknowledge.
  expectEq(g_fakeCdWrites[0].reg, PSX_CD_INDEX_OFF, "CDI-4: index first");
  expectEq(g_fakeCdWrites[0].value, 1, "CDI-4: index 1");
  expectEq(g_fakeCdWrites[1].reg, PSX_CD_INDEX_OFF, "CDI-4: and again");
  expectEq(g_fakeCdWrites[2].reg, PSX_CD_REG3_OFF, "CDI-4: then the flag register");
  expectEq(g_fakeCdWrites[2].value, 0x07, "CDI-4: all three cause bits, not just ours");
  expectEq(g_fakeCdWriteCount, 3, "CDI-4: no extra bits, so no second acknowledge");
  expectEq(g_fakeCdSettles, 1, "CDI-4a: one settle per acknowledge");
}

void testTheExtraBitsAreASecondAcknowledge() {
  resetFakeCd();
  raiseDriveIrq(0x18 | 0x02);

  expectEq(psxCdIrqVerifier(), 1, "CDI-4: claimed");
  expectEq(psxCdLastCause(), 2, "CDI-4: the cause is the low three bits alone");
  expectEq(g_fakeCdWrites[2].value, 0x07, "CDI-4: the cause acknowledge");
  expectEq(g_fakeCdWrites[4].reg, PSX_CD_REG3_OFF, "CDI-4: then the extra one");
  // CDI-4: one read, two fields -- the second store writes back a value read before the
  // first one landed.
  expectEq(g_fakeCdWrites[4].value, 0x18, "CDI-4: with bits taken before the first store");
  expectEq(g_fakeCdSettles, 2, "CDI-4a: one settle each");
}

void testACauseWithNoHandlerIsStillClaimed() {
  resetFakeCd();
  raiseDriveIrq(0x00);
  expectEq(psxCdIrqVerifier(), 1, "CDI-4: claimed with nothing to dispatch");
  expectEq(psxCdCauseCount(), 0, "CDI-4: and nothing dispatched");
  expectEq(g_fakeCdWriteCount, 1, "CDI-4: a zero cause is not acknowledged either");

  resetFakeCd();
  raiseDriveIrq(0x06);
  expectEq(psxCdIrqVerifier(), 1, "CDI-4: cause 6 is claimed");
  expectEq(psxCdCauseCount(), 0, "CDI-4: and dispatches to nothing");
  expectEq(g_fakeCdSettles, 1, "CDI-4: though it is still acknowledged");
}

void testEveryCauseSelectsItself() {
  for (int32_t cause = 1; cause <= kPsxCdCauseCount; ++cause) {
    resetFakeCd();
    raiseDriveIrq(static_cast<uint8_t>(cause));
    psxCdIrqVerifier();
    expectEq(psxCdLastCause(), cause, "CDI-4: the dispatch is the cause itself");
  }
}

// -- CDI-5 ------------------------------------------------------------------------

void testTheDmaVerifierCountsSectorsDown() {
  resetFakeCd();
  g_fakeIMask = PSX_IRQ_CD_DMA;
  g_fakeIStat = PSX_IRQ_CD_DMA;
  g_fakeDicr = 0x00123456;
  psxSetCdSectorCount(2);

  expectEq(psxCdDmaIrqVerifier(), 1, "CDI-5: claimed");
  expectEq(static_cast<long>(g_fakeDicr), 0x88123456,
           "CDI-5: the flags are set and the enables preserved");
  expectEq(psxCdSectorCount(), 1, "CDI-5: one sector down");
  expectEq(g_fakeCdDelivers, 0, "CDI-5: and nothing reported yet");

  expectEq(psxCdDmaIrqVerifier(), 1, "CDI-5: the last one");
  expectEq(g_fakeCdDelivers, 1, "CDI-5: reports once, at zero");
  expectEq(static_cast<long>(g_fakeCdLastDeliverClass),
           static_cast<long>(kPsxCdEventClass), "CDI-8: on the CD-ROM's class");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecComplete,
           "CDI-5: 0x0010 means the transfer finished");
}

void testASpuriousDmaInterruptWrapsTheCount() {
  resetFakeCd();
  g_fakeIMask = PSX_IRQ_CD_DMA;
  g_fakeIStat = PSX_IRQ_CD_DMA;
  psxSetCdSectorCount(0);

  expectEq(psxCdDmaIrqVerifier(), 1, "CDI-5: claimed");
  // CDI-5: decremented before the test, so this is now 0xFFFFFFFF interrupts from a
  // report rather than one.
  expectEq(psxCdSectorCount(), -1, "CDI-5: the count wraps");
  expectEq(g_fakeCdDelivers, 0, "CDI-5: and nothing is reported");
}

// -- CDI-6 ------------------------------------------------------------------------

void testTheHandlersDoNothingUntilTheyAreTurnedOn() {
  resetFakeCd();
  g_fakeIStat = PSX_IRQ_CD | PSX_IRQ_CD_DMA;

  psxCdIrqHandler(0);
  psxCdDmaIrqHandler(0);
  expectEq(g_fakeCdAcks, 0, "CDI-6: both flags start clear, so nothing is acknowledged");
  expectEq(g_fakeCdReturns, 0, "CDI-6: and the exception is not consumed");
  expectEq(static_cast<long>(g_fakeIStat), PSX_IRQ_CD | PSX_IRQ_CD_DMA,
           "CDI-6: the source stays asserted");

  expectEq(psxSetCdIrqAutoAck(0, 1), 0, "CDI-6a: returns the previous value");
  psxCdIrqHandler(0);
  expectEq(g_fakeCdAcks, 1, "CDI-6: now it acknowledges");
  expectEq(static_cast<long>(g_fakeCdLastAck), static_cast<long>(static_cast<uint32_t>(~PSX_IRQ_CD)),
           "CDI-6: I_STAT = ~bit, so every other source is preserved");
  expectEq(static_cast<long>(g_fakeIStat), PSX_IRQ_CD_DMA, "CDI-6: and only ours cleared");
  expectEq(g_fakeCdReturns, 1, "CDI-6: and returns from the exception");

  // The two flags are independent.
  psxCdDmaIrqHandler(0);
  expectEq(g_fakeCdAcks, 1, "CDI-6: the DMA's is still off");
  expectEq(psxSetCdIrqAutoAck(1, 1), 0, "CDI-6a: its own previous value");
  psxCdDmaIrqHandler(0);
  expectEq(g_fakeCdAcks, 2, "CDI-6: and now it acknowledges too");
  expectEq(static_cast<long>(g_fakeCdLastAck), static_cast<long>(static_cast<uint32_t>(~PSX_IRQ_CD_DMA)),
           "CDI-6: its own bit");
}

void testTheAutoAckSetterIsBounded() {
  resetFakeCd();
  expectEq(psxSetCdIrqAutoAck(0, 1), 0, "CDI-6a: 0 is the drive's");
  expectEq(psxSetCdIrqAutoAck(0, 0), 1, "CDI-6a: and it swaps");
  // CDI-6a: the reference indexes two words with no check. HEAP-0 stops there.
  expectEq(psxSetCdIrqAutoAck(2, 1), 0, "CDI-6a: out of range answers 0");
  expectEq(psxSetCdIrqAutoAck(-1, 1), 0, "CDI-6a: and so does a negative one");
  psxCdIrqHandler(0);
  expectEq(g_fakeCdAcks, 0, "CDI-6a: and wrote neither flag");
}

// -- CDI-7 ------------------------------------------------------------------------

void testEnablingTheDrivesCauses() {
  resetFakeCd();
  psxCdEnableIrqs();
  expectEq(g_fakeCdWriteCount, 2, "CDI-7: two stores");
  expectEq(g_fakeCdWrites[0].reg, PSX_CD_INDEX_OFF, "CDI-7: the index");
  expectEq(g_fakeCdWrites[0].value, 1, "CDI-7: index 1");
  expectEq(g_fakeCdWrites[1].reg, PSX_CD_REG2_OFF, "CDI-7: the enable register");
  expectEq(g_fakeCdWrites[1].value, 0x1F, "CDI-7: all five causes");
  expectEq(g_fakeCdRegs[1][PSX_CD_REG2_OFF], 0x1F, "CDI-7: under index 1");
}

}  // namespace

int main() {
  testEnqueueRegistersTwoNodesOnChainZero();
  testTheVerifierIgnoresAMaskedOrForeignInterrupt();
  testTheVerifierAcknowledgesAndDispatches();
  testTheExtraBitsAreASecondAcknowledge();
  testACauseWithNoHandlerIsStillClaimed();
  testEveryCauseSelectsItself();
  testTheDmaVerifierCountsSectorsDown();
  testASpuriousDmaInterruptWrapsTheCount();
  testTheHandlersDoNothingUntilTheyAreTurnedOn();
  testTheAutoAckSetterIsBounded();
  testEnablingTheDrivesCauses();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all CD-ROM interrupt tests passed\n");
  return 0;
}
