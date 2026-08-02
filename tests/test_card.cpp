// Tests for docs/spec/29-card-request-queue.md.

#include "card_stub.hpp"
#include "chain_table_stub.hpp"
#include "event_table_stub.hpp"

#include <psx/card.hpp>
#include <psx/pad.hpp>
#include <psx/port_node.hpp>
#include <psx/exception_chain.hpp>
#include <psx/event.hpp>
#include <psx/interrupt.hpp>
#include <psx/rcnt.hpp>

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
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

void reset() {
  // InitCard does not clear the running flag -- only StopCard does -- so a previous
  // test's StartCard would otherwise leak into this one.
  psxStopCard();
  resetTestCard();
  resetTestChains();
  resetTestEvents();
  psxInitCard(0);
}

char g_buffer[kPsxCardSectorBytes];

// -- CARD-2, CARD-6: init --------------------------------------------------------

void testInitMarksBothChannels() {
  reset();
  for (int32_t chan = 0; chan < kPsxCardChannels; ++chan) {
    // CARD-2: usable, without anything having been asked.
    expectEq(psxCardState(chan), kPsxCardPresent, "CARD-2: the channel exists");
  }
  expectEq(psxCardStep(), 0, "CARD-6: the step is cleared");
  expectEq(psxCardServicedChannel(), 0, "CARD-6: no channel is being serviced");
  // CARD-6a said these stayed unset; SCHED-1 supplies them. testInitInstallsTheNode
  // owns the positive check.
  expect(psxPortNode()->handler != nullptr, "SCHED-1: the node has a handler");
}

void testInitStoresThePadArgument() {
  resetTestCard();
  psxInitCard(7);
  // PAD-4d: the argument is the pad's enable flag, not a card variable.
  expectEq(psxPadEnabled(), 7, "CARD-6, PAD-4d: the argument is the pad's flag");
  psxSetPadEnabled(0);
}

// -- CARD-3, CARD-4: the requests ------------------------------------------------

void testReadRecordsTheRequest() {
  reset();
  expectEq(psxCardRead(0x00, 0x123, g_buffer), 1, "CARD-4: accepted");

  const PsxCardChannel* c = psxCardChannel(0);
  expectEq(c->port, 0x00, "CARD-4: the port");
  expectEq(c->sector, 0x123, "CARD-4: the sector");
  expect(c->buffer == g_buffer, "CARD-4: the buffer");
  expectEq(c->machine, kPsxCardMachineRead, "CARD-3c: which machine");
  // CARD-3a: assigned, so Present is gone.
  expectEq(c->state, kPsxCardReadPending, "CARD-3a: the state byte is assigned");
  expect((c->state & kPsxCardPresent) == 0, "CARD-3a: which clears Present");
}

void testWriteAndInfoDifferOnlyInConstants() {
  reset();
  expectEq(psxCardWrite(0x00, 5, g_buffer), 1, "CARD-4: a write is accepted");
  expectEq(psxCardChannel(0)->machine, kPsxCardMachineWrite, "CARD-3c: the write machine");
  expectEq(psxCardChannel(0)->state, kPsxCardWritePending, "CARD-3a: the write bit");

  reset();
  expectEq(psxCardInfo(0x00), 1, "CARD-4: info is accepted");
  expectEq(psxCardChannel(0)->machine, kPsxCardMachineInfo, "CARD-3c: the info machine");
  expectEq(psxCardChannel(0)->state, kPsxCardInfoPending, "CARD-3a: the info bit");
  // CARD-4c: no sector and no buffer, so both are stored as zero.
  expectEq(psxCardChannel(0)->sector, 0, "CARD-4c: info has no sector");
  expect(psxCardChannel(0)->buffer == nullptr, "CARD-4c: and no buffer");
}

void testASecondRequestIsRefused() {
  reset();
  expectEq(psxCardRead(0x00, 1, g_buffer), 1, "CARD-3b: the first is accepted");
  // CARD-3b: no queue. The Present bit is gone, so this fails the very first test.
  expectEq(psxCardRead(0x00, 2, g_buffer), 0, "CARD-3b: the second is refused");
  expectEq(psxCardChannel(0)->sector, 1, "CARD-3b: and did not overwrite the first");
  // The other channel is untouched.
  expectEq(psxCardRead(0x10, 3, g_buffer), 1, "CARD-3b: channel 1 is independent");
}

void testTheSectorBound() {
  reset();
  expectEq(psxCardRead(0x00, 0, g_buffer), 1, "CARD-4b: sector 0");
  reset();
  expectEq(psxCardRead(0x00, 0x3FF, g_buffer), 1, "CARD-4b: the last real sector");
  reset();
  // CARD-4b: inclusive, so one past the end is accepted. Reproduced.
  expectEq(psxCardRead(0x00, 0x400, g_buffer), 1, "CARD-4b: 0x400 is accepted");
  reset();
  expectEq(psxCardRead(0x00, 0x401, g_buffer), 0, "CARD-4b: 0x401 is not");
  reset();
  expectEq(psxCardRead(0x00, -1, g_buffer), 0, "CARD-4b: nor is a negative sector");
}

void testTheBusyTestComesFirst() {
  reset();
  psxCardRead(0x00, 1, g_buffer);
  // CARD-4: the presence test is before the range check, so a bad sector on a busy
  // channel is refused for being busy. Both give 0; what this pins is that the range
  // check cannot resurrect a busy channel.
  expectEq(psxCardRead(0x00, 0x999, g_buffer), 0, "CARD-4: still refused");
  expectEq(psxCardChannel(0)->state, kPsxCardReadPending, "CARD-4: and nothing moved");
}

void testChannelSelection() {
  reset();
  expectEq(psxCardRead(0x10, 1, g_buffer), 1, "CARD-2a: port 0x10 is channel 1");
  expectEq(psxCardChannel(1)->port, 0x10, "CARD-2a: recorded there");
  expectEq(psxCardChannel(0)->state, kPsxCardPresent, "CARD-2a: channel 0 untouched");

  reset();
  // CARD-2a: port & 0xF is the card within the channel, and does not change the channel.
  expectEq(psxCardRead(0x0F, 1, g_buffer), 1, "CARD-2a: port 0x0F is still channel 0");
  expectEq(psxCardChannel(0)->port, 0x0F, "CARD-2a: with the port kept whole");

  reset();
  // CARD-2a: arithmetic, so -1 rounds toward zero and names a real channel.
  expectEq(psxCardRead(-1, 1, g_buffer), 1, "CARD-2a: a negative port is not rejected");
  expectEq(psxCardChannel(0)->port, -1, "CARD-2a: channel 0, port -1");

  reset();
  // CARD-2b: our deviation. The reference would index past its state array.
  expectEq(psxCardRead(0x20, 1, g_buffer), 0, "CARD-2b: a third channel is refused");
  expectEq(psxCardRead(-0x20, 1, g_buffer), 0, "CARD-2b: and so is a negative one");
}

// -- CARD-5: the state readers ---------------------------------------------------

void testStateReaders() {
  reset();
  expectEq(psxCardState(0), kPsxCardPresent, "CARD-5: the byte, unblocking");
  // CARD-5b: Present is set, so the spin does not spin.
  expectEq(psxCardWait(0), kPsxCardPresent, "CARD-5b: and returns immediately");

  psxCardRead(0x00, 4, g_buffer);
  expectEq(psxCardState(0), kPsxCardReadPending, "CARD-5: reports the pending request");
  // psxCardWait would now block forever, which is CARD-5b's point and is not testable
  // here: only an interrupt handler can end it, and this group has none.
}

void testCardPortReportsChannelZero() {
  reset();
  psxCardRead(0x10, 1, g_buffer);
  psxCardRead(0x05, 1, g_buffer);
  // CARD-5a: nothing in this group selects a channel, so it is always channel 0's.
  expectEq(psxCardPort(), 0x05, "CARD-5a: channel 0's port");
}

// -- CARD-7, CARD-8: the lifecycle -----------------------------------------------

void testStartCard() {
  reset();
  expectEq(psxStartCard(), 1, "CARD-7: returns 1");

  // CARD-7a: VBLANK unmasked, and its acknowledge taken from the timer node.
  expectEq(g_cardIrqMask, 0x01, "CARD-7a: I_MASK bit 0");
  expectEq(psxRcntClearEnabled(kPsxIrqVblank) ? 1 : 0, 0,
           "CARD-7a: the timer node must not acknowledge VBLANK");
  expectEq(psxCardRunning(), 1, "CARD-7: running");
  // The node is registered on chain 2.
  expect(g_testChains[2].first == psxPortNode(), "CARD-7: the node is on chain 2");
  expectEq(g_cardCriticalDepth, 0, "CARD-7: the critical section is balanced");
  expectEq(g_cardCriticalEnters, 1, "CARD-7: and was entered once");
}

// CARD-7d: the port's own start. Its absence is what DIR-14 was -- nothing else writes
// SIO_BAUD or SIO_MODE before the first transfer, so no byte was ever clocked out.
void testStartCardStartsThePort() {
  reset();
  psxStartCard();

  const CardPortWrite expected[] = {
      {0x0A, 0x0040}, {0x0E, 0x0088}, {0x08, 0x000D}, {0x0A, 0x0000},
      {0x0A, 0x0002}, {0x0A, 0x2002}, {0x0A, 0x0000},
  };
  expectEq(static_cast<long>(g_cardPortWriteCount), 7,
           "CARD-7d: seven writes and no more");
  for (uint32_t i = 0; i < 7 && i < g_cardPortWriteCount; ++i) {
    expectEq(static_cast<long>(g_cardPortWrites[i].reg), static_cast<long>(expected[i].reg),
             "CARD-7d: the register");
    expectEq(static_cast<long>(g_cardPortWrites[i].value),
             static_cast<long>(expected[i].value), "CARD-7d: and the value");
  }
}

void testStartCardIsIdempotent() {
  reset();
  psxStartCard();
  psxStartCard();
  // CARD-7: the dequeue comes first, so the node appears once rather than looping.
  expect(g_testChains[2].first == psxPortNode(), "CARD-7: still the head");
  expect(psxPortNode()->next == nullptr, "CARD-7: and not linked to itself");
}

void testStopCardIsNotTheMirror() {
  reset();
  psxStartCard();
  expectEq(psxStopCard(), 1, "CARD-7: returns 1");

  expectEq(psxCardRunning(), 0, "CARD-7: no longer running");
  expect(g_testChains[2].first == nullptr, "CARD-7: the node is gone");
  expectEq(psxRcntClearEnabled(kPsxIrqVblank) ? 1 : 0, 1,
           "CARD-7: the acknowledge is given back");
  // CARD-7b: and these are NOT undone.
  expectEq(g_cardIrqMask, 0x01, "CARD-7b: VBLANK stays unmasked");
  expectEq(psxChangeClearPad(0), 1, "CARD-7b: ChangeClearPad is not undone");
}

void testNewCardAndChangeClearPad() {
  reset();
  expectEq(psxCardNewCardFlag(), 0, "CARD-8: clear to start with");
  psxNewCard();
  expectEq(psxCardNewCardFlag(), 1, "CARD-8: and set afterwards");

  // CARD-8: a swap -- it returns the previous value.
  psxChangeClearPad(0);
  expectEq(psxChangeClearPad(5), 0, "CARD-8: the old value comes back");
  expectEq(psxChangeClearPad(9), 5, "CARD-8: and again");
}

// -- SCHED-1: the node ----------------------------------------------------------

void testVerifierClaimsVblank() {
  reset();
  g_cardIrqMask = 0;
  g_cardIrqStat = 0;
  expectEq(psxPortNodeVerifier(), 0, "SCHED-1a: masked and not pending");
  g_cardIrqStat = kPsxCardIrqVblank;
  expectEq(psxPortNodeVerifier(), 0, "SCHED-1a: pending but masked");
  g_cardIrqMask = kPsxCardIrqVblank;
  expectEq(psxPortNodeVerifier(), 1, "SCHED-1a: pending and unmasked");
  g_cardIrqStat = kPsxCardIrqPort;
  expectEq(psxPortNodeVerifier(), 0, "SCHED-1a: another source is not ours");
}

void testInitInstallsTheNode() {
  reset();
  // CARD-6a as answered by SCHED-1.
  expect(psxPortNode()->verifier == psxPortNodeVerifier, "SCHED-1: the verifier");
  expect(psxPortNode()->handler == psxPortNodeHandler, "SCHED-1: the handler");
}

void testHandlerAcknowledgesOnlyWhenThePadFlagIsSet() {
  reset();
  psxStartCard();
  g_cardIrqStat = kPsxCardIrqVblank;
  psxPortNodeHandler(0);
  // SCHED-1c: StartCard set the flag, so the handler clears VBLANK.
  expectEq(g_cardIrqStat & kPsxCardIrqVblank, 0, "SCHED-1c: acknowledged");

  psxChangeClearPad(0);
  g_cardIrqStat = kPsxCardIrqVblank;
  psxPortNodeHandler(0);
  // The reference leaves it asserted, with the timer node already told not to clear it.
  expectEq(g_cardIrqStat & kPsxCardIrqVblank, kPsxCardIrqVblank,
           "SCHED-1c: and does not, with the flag clear");
}

void testTheTickOnlyRunsWhileStarted() {
  reset();
  const int32_t before = psxCardServicedChannel();
  psxPortNodeHandler(0);
  expectEq(psxCardServicedChannel(), before, "SCHED-2: a stopped card does not tick");

  psxStartCard();
  psxPortNodeHandler(0);
  expectEq(psxCardServicedChannel(), 1 - before, "SCHED-2: a started one does");
}

// -- SCHED-2, SCHED-3: the frame ------------------------------------------------

void testEveryEventIsUndeliveredEachFrame() {
  // SCHED-2b: DLV-2 means a marked descriptor swallows the next delivery, so all five
  // are cleared whether or not anyone read them.
  //
  // One spec at a time: the event table stub holds four descriptors and there are five
  // specs, which is itself the point -- a program cannot watch all of them at once with
  // a table this size.
  for (const int32_t spec : kPsxCardEventSpecs) {
    reset();
    const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass), spec,
                                        kPsxEventModeNoCallback, 0);
    psxEnableEvent(handle);
    psxDeliverEvent(static_cast<int32_t>(kPsxCardEventClass), spec);
    expectEq(psxTestEvent(handle), 1, "SCHED-2b: delivered to start with");

    psxCardTick();

    expectEq(psxTestEvent(handle), 0, "SCHED-2b: and undelivered by the tick");
    psxCloseEvent(handle);
  }
}

void testTheChannelAlternates() {
  reset();
  // SCHED-3a: unconditionally, whether or not either channel has work.
  expectEq(psxCardServicedChannel(), 0, "SCHED-3: starts at 0");
  psxCardTick();
  expectEq(psxCardServicedChannel(), 1, "SCHED-3: then 1");
  psxCardTick();
  expectEq(psxCardServicedChannel(), 0, "SCHED-3: then 0 again");
}

void testAnIdleChannelWaitsItsTurn() {
  reset();
  psxCardRead(0x00, 5, g_buffer);
  // SCHED-3a: channel 1 is serviced first, so the request on channel 0 waits a frame.
  psxCardTick();
  expectEq(psxCardChannel(0)->state, kPsxCardReadPending, "SCHED-3a: still queued");
  expectEq(psxCardInFlight(), 0, "SCHED-3a: and nothing has started");

  psxCardTick();
  // XFER-2: and is then started. PROTO-2a: step 1 marks it in flight.
  expectEq(psxCardInFlight(), 1, "SCHED-3: the transfer started");
  expectEq(psxCardStep(), 1, "XFER-2a: on step 1");
}

// -- SCHED-4: the watchdog ------------------------------------------------------

void testTheWatchdog() {
  reset();
  psxCardRead(0x00, 5, g_buffer);
  psxCardTick();                       // serviced becomes 1
  psxCardTick();                       // serviced becomes 0, the request is noticed

  // What group 2b will do when it starts a transfer.
  psxSetCardInFlight(1);
  g_cardIrqStat = kPsxCardIrqPort | kPsxCardIrqVblank;
  g_cardIrqMask = kPsxCardIrqPort | kPsxCardIrqVblank;
  g_cardPortWriteCount = 0;

  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass),
                                      kPsxCardEventTimeout, kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);

  psxCardTick();

  expectEq(psxCardInFlight(), 0, "SCHED-4: no longer in flight");
  // SCHED-4: bit 7, the controller line -- and it is masked as well as acknowledged.
  expectEq(g_cardIrqStat & kPsxCardIrqPort, 0, "SCHED-4: IRQ 7 acknowledged");
  expectEq(g_cardIrqMask & kPsxCardIrqPort, 0, "SCHED-4: and masked");
  // SCHED-4b: usable again, and flagged.
  expectEq(psxCardChannel(0)->state, kPsxCardPresent | kPsxCardError,
           "SCHED-4b: present | error");
  expectEq(psxCardPort(), 0x00, "SCHED-4: and B0(58h) now names this channel");
  expectEq(psxTestEvent(handle), 1, "SCHED-4: the timeout event was delivered");
  psxCloseEvent(handle);

  // SCHED-4d: stop, then reset, baud, mode, stop -- in that order.
  expectEq(g_cardPortWriteCount, 5, "SCHED-4d: five port writes");
  expectEq(g_cardPortWrites[0].value, 0x00, "SCHED-4d: control cleared first");
  expectEq(g_cardPortWrites[1].value, 0x40, "SCHED-4d: then reset");
  expectEq(g_cardPortWrites[2].reg, 0x0E, "SCHED-4d: then baud");
  expectEq(g_cardPortWrites[2].value, 0x88, "SCHED-4d: 0x88");
  expectEq(g_cardPortWrites[3].reg, 0x08, "SCHED-4d: then mode");
  expectEq(g_cardPortWrites[3].value, 0x0D, "SCHED-4d: 0x0D");
  expectEq(g_cardPortWrites[4].value, 0x00, "SCHED-4d: and control cleared again");
}

void testTheErrorFlagSurvivesUntilTheNextRequest() {
  reset();
  psxSetCardInFlight(1);
  psxCardTick();
  const int32_t chan = psxCardServicedChannel();
  expectEq(psxCardState(chan), kPsxCardPresent | kPsxCardError, "SCHED-4b: flagged");
  // SCHED-4b: nothing clears it, and the next request assigns over it (CARD-3a).
  psxCardTick();
  expectEq(psxCardState(chan), kPsxCardPresent | kPsxCardError, "SCHED-4b: still flagged");
  expectEq(psxCardRead(chan * 0x10, 1, g_buffer), 1, "SCHED-4b: and still usable");
  expectEq(psxCardState(chan), kPsxCardReadPending, "SCHED-4b: assigned over");
}

// -- XFER-1, XFER-2: the transfer node ------------------------------------------

void testXferVerifier() {
  reset();
  g_cardIrqMask = 0;
  g_cardIrqStat = 0;
  expectEq(psxCardXferVerifier(), 0, "XFER-1a: neither");
  g_cardIrqStat = kPsxCardIrqPort;
  expectEq(psxCardXferVerifier(), 0, "XFER-1a: pending but masked");
  g_cardIrqMask = kPsxCardIrqPort;
  expectEq(psxCardXferVerifier(), 1, "XFER-1a: pending and unmasked");
  // XFER-1a: bit 7, not VBLANK's bit 0.
  g_cardIrqStat = kPsxCardIrqVblank;
  g_cardIrqMask = kPsxCardIrqVblank;
  expectEq(psxCardXferVerifier(), 0, "XFER-1a: VBLANK is the other node's");
}

void testInitInstallsBothNodes() {
  reset();
  expect(psxCardXferNode()->verifier == psxCardXferVerifier, "XFER-1: the verifier");
  expect(psxCardXferNode()->handler == psxCardXferHandler, "XFER-1: the handler");
  expect(psxCardXferNode() != psxPortNode(), "XFER-1: and it is a second node");
}

// The whole pipeline: queue, schedule, start, run, report.
void testARequestRunsEndToEnd() {
  reset();
  psxStartCard();
  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass), 0x8000,
                                      kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);

  // A clean status byte, then a wrong acknowledgement -- so the failure is the
  // handshake and not PROTO-6's status report, which would end cleanly instead.
  testCardRespond(0); testCardRespond(0); testCardRespond(0); testCardRespond(0x00);
  expectEq(psxCardRead(0x00, 5, g_buffer), 1, "CARD-4: queued");
  psxCardTick();                                  // channel 1: nothing
  g_cardPortWriteCount = 0;
  psxCardTick();                                  // channel 0: started
  for (int i = 0; i < 10 && psxCardInFlight() != 0; ++i) {
    psxCardXferHandler(0);
  }

  // XFER-5: a handshake that does not match stops the transfer.
  expectEq(psxTestEvent(handle), 1, "XFER-5: the failure event was delivered");
  expectEq(psxCardChannel(0)->state, kPsxCardPresent | kPsxCardTransferFailed,
           "XFER-7a: present | transfer failed");
  expectEq(psxCardPort(), 0x00, "XFER-5: and B0(58h) names the channel");
  expectEq(psxCardStep(), 0, "XFER-5: the step is reset");
  expectEq(psxCardInFlight(), 0, "XFER-5: nothing in flight");
  // XFER-5: the node is unregistered and the interrupt masked again.
  expect(g_testChains[1].first == nullptr, "XFER-5: the transfer node is gone");
  expectEq(g_cardIrqMask & kPsxCardIrqPort, 0, "XFER-5: IRQ 7 masked");
  psxCloseEvent(handle);

  // XFER-2b: the first thing the handler did was or 0x12 into the control register.
  expect(g_cardPortWriteCount >= 2, "XFER-2b: the port was driven");
  expectEq(g_cardPortWrites[0].value, 0x12, "XFER-2b: 0x12 or-ed in for channel 0");
}

void testTheConnectorBitFollowsTheChannel() {
  reset();
  psxStartCard();
  psxCardRead(0x10, 5, g_buffer);        // channel 1
  g_cardPortWriteCount = 0;
  psxCardTick();                          // channel 1 is serviced first
  // XFER-2b: 0x2000 | 0x12, or-ed into whatever step 1's 0x3003 left.
  expectEq(psxCardConnectorBit(), 0x2000, "XFER-2: the second connector");
  expectEq(g_cardPortWrites[0].value, 0x2012, "XFER-2b: 0x2000 | 0x12");
  expectEq(g_cardPortWrites[1].value, 0x3003, "PROTO-3: and 0x3003 selects channel 1");
}

void testTheSuppressionFlag() {
  reset();
  psxStartCard();
  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass), 0x8000,
                                      kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);
  testCardRespond(0); testCardRespond(0); testCardRespond(0); testCardRespond(0x00);
  psxCardRead(0x00, 5, g_buffer);
  psxCardTick();                         // channel 1
  psxCardTick();                         // channel 0: started

  // The scheduler clears the flag when it starts a transfer, so a machine sets it from
  // inside a step. Setting it here and driving the node directly stands in for that.
  psxSetCardReportSuppressed(1);
  for (int i = 0; i < 10 && psxCardInFlight() != 0; ++i) {
    psxCardXferHandler(0);
  }

  expectEq(psxTestEvent(handle), 0, "XFER-6: no failure event");
  expectEq(psxCardChannel(0)->state, kPsxCardReadPending,
           "XFER-6: and the state byte is left alone");
  // XFER-5: but everything else still happened.
  expectEq(psxCardInFlight(), 0, "XFER-6: the transfer still ended");
  expectEq(psxCardReportSuppressed(), 0, "XFER-6: and the flag is cleared");
  psxCloseEvent(handle);
}

// -- PROTO-3, PROTO-4, PROTO-5: the protocols ------------------------------------

// Everything a good card says during a read of `sector`, in order.
void scriptRead(int32_t sector, const uint8_t* payload, uint8_t status = 0) {
  const uint8_t high = static_cast<uint8_t>((sector >> 8) & 0xFF);
  const uint8_t low = static_cast<uint8_t>(sector & 0xFF);
  uint8_t checksum = static_cast<uint8_t>(high ^ low);
  testCardRespond(0);          // the discard in step 1
  testCardRespond(0);          // step 2 reads what step 1 sent
  testCardRespond(status);     // step 3
  testCardRespond(0x5A);       // step 4
  testCardRespond(0x5D);       // step 5
  testCardRespond(0);          // step 6
  testCardRespond(0);          // step 7
  testCardRespond(0x5C);       // step 8
  testCardRespond(0x5D);       // step 9
  testCardRespond(high);       // step 10
  testCardRespond(low);        // step 11
  for (int32_t i = 0; i < kPsxCardSectorBytes; ++i) {
    testCardRespond(payload[i]);
    checksum = static_cast<uint8_t>(checksum ^ payload[i]);
  }
  testCardRespond(checksum);
  testCardRespond(0x47);       // 'G'
}

// Runs the machine until it stops, and answers how it stopped.
int32_t driveTransfer() {
  psxCardTick();               // the other channel
  psxCardTick();               // ours: step 1 runs from here
  for (int32_t i = 0; i < 400 && psxCardInFlight() != 0; ++i) {
    psxCardXferHandler(0);
  }
  return psxCardInFlight();
}

uint8_t g_payload[kPsxCardSectorBytes];
uint8_t g_readBack[kPsxCardSectorBytes];

void testAReadSucceeds() {
  reset();
  psxStartCard();
  for (int32_t i = 0; i < kPsxCardSectorBytes; ++i) {
    g_payload[i] = static_cast<uint8_t>(i * 7 + 3);
    g_readBack[i] = 0;
  }
  scriptRead(0x123, g_payload);

  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass), 0x0004,
                                      kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);
  expectEq(psxCardRead(0x00, 0x123, g_readBack), 1, "CARD-4: queued");
  expectEq(driveTransfer(), 0, "PROTO-3: the transfer ended");

  // PROTO-7: every byte arrived, including the one PROTO-7a leaves to its own step.
  int32_t wrong = 0;
  for (int32_t i = 0; i < kPsxCardSectorBytes; ++i) {
    if (g_readBack[i] != g_payload[i]) {
      ++wrong;
    }
  }
  expectEq(wrong, 0, "PROTO-7: the whole sector arrived");
  expectEq(psxTestEvent(handle), 1, "XFER-4: reported as a success");
  expectEq(psxCardChannel(0)->state, kPsxCardPresent, "XFER-4: and the channel is clean");
  psxCloseEvent(handle);

  // PROTO-3: the card was selected with 0x81 and asked to read.
  expectEq(g_cardOut[0], 0x81, "PROTO-3: 0x81 selects a memory card");
  expectEq(g_cardOut[1], 'R', "PROTO-3: 'R'");
}

void testAReadRejectsABadHandshake() {
  reset();
  psxStartCard();
  testCardRespond(0);
  testCardRespond(0);
  testCardRespond(0);
  testCardRespond(0x00);       // step 4 wants 0x5A
  psxCardRead(0x00, 1, g_readBack);
  driveTransfer();
  // XFER-5: a mismatch stops the transfer, which the driver reports as a failure.
  expectEq(psxCardChannel(0)->state, kPsxCardPresent | kPsxCardTransferFailed,
           "PROTO-3: a bad acknowledgement fails");
}

void testAReadRejectsABadChecksum() {
  reset();
  psxStartCard();
  for (int32_t i = 0; i < kPsxCardSectorBytes; ++i) {
    g_payload[i] = 0x11;
  }
  scriptRead(0x000, g_payload);
  g_cardIn[g_cardInCount - 2] ^= 0xFF;      // corrupt the checksum
  psxCardRead(0x00, 0, g_readBack);
  driveTransfer();
  expectEq(psxCardChannel(0)->state, kPsxCardPresent | kPsxCardTransferFailed,
           "PROTO-3a: a bad checksum fails");
}

void testTheStatusByteStopsTheTransfer() {
  reset();
  psxStartCard();
  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass),
                                      kPsxCardEventNewCard, kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);
  // PROTO-6: 0x08 in the status byte, at step 3.
  scriptRead(0x000, g_payload, kPsxCardStatusNew);
  psxCardRead(0x00, 0, g_readBack);
  driveTransfer();

  expectEq(psxTestEvent(handle), 1, "PROTO-6: the new-card event");
  // PROTO-6: a report stops the transfer and is NOT a failure.
  expectEq(psxCardChannel(0)->state, kPsxCardPresent, "PROTO-6: the channel is clean");
  psxCloseEvent(handle);
}

void testNewCardSuppressesTheStatusCheck() {
  reset();
  psxStartCard();
  psxNewCard();                             // CARD-8: "I know, stop telling me"
  scriptRead(0x000, g_payload, kPsxCardStatusNew);
  psxCardRead(0x00, 0, g_readBack);
  driveTransfer();
  // PROTO-6: the check is skipped, so the read runs to completion instead.
  expectEq(psxCardChannel(0)->state, kPsxCardPresent, "PROTO-6: suppressed, and it read");
  expectEq(g_readBack[0], g_payload[0], "PROTO-6: the sector still arrived");
}

void testAWriteSendsTheSector() {
  reset();
  psxStartCard();
  for (int32_t i = 0; i < kPsxCardSectorBytes; ++i) {
    g_payload[i] = static_cast<uint8_t>(0x40 + i);
  }
  const uint8_t high = 0x01, low = 0x23;
  uint8_t checksum = static_cast<uint8_t>(high ^ low);
  for (int32_t i = 0; i < kPsxCardSectorBytes; ++i) {
    checksum = static_cast<uint8_t>(checksum ^ g_payload[i]);
  }
  testCardRespond(0);          // step 1 discard
  testCardRespond(0);          // step 2
  testCardRespond(0);          // step 3, the status byte
  testCardRespond(0x5A);       // step 4
  testCardRespond(0x5D);       // step 5
  // Step 6, the 128 payload steps, the checksum step's two reads and the one after.
  for (int32_t i = 0; i < kPsxCardSectorBytes + 4; ++i) {
    testCardRespond(0);
  }
  testCardRespond(0x5C);
  testCardRespond(0x5D);
  testCardRespond(0x47);       // 'G'

  psxCardWrite(0x00, 0x0123, g_payload);
  driveTransfer();

  expectEq(psxCardChannel(0)->state, kPsxCardPresent, "PROTO-4: the write succeeded");
  expectEq(g_cardOut[1], 'W', "PROTO-4: 'W'");
  // PROTO-7a: all 128 bytes, then PROTO-4a's checksum.
  expectEq(g_cardOut[4], high, "PROTO-4: the sector's high byte");
  expectEq(g_cardOut[5], low, "PROTO-4: and its low byte");
  expectEq(g_cardOut[6], g_payload[0], "PROTO-7a: the payload starts immediately");
  expectEq(g_cardOut[6 + kPsxCardSectorBytes - 1], g_payload[kPsxCardSectorBytes - 1],
           "PROTO-7a: and runs to 128");
  expectEq(g_cardOut[6 + kPsxCardSectorBytes], checksum, "PROTO-4a: then the checksum");
}

void testAWriteRejectedByTheCard() {
  reset();
  psxStartCard();
  testCardRespond(0); testCardRespond(0); testCardRespond(0);
  testCardRespond(0x5A); testCardRespond(0x5D);
  for (int32_t i = 0; i < kPsxCardSectorBytes + 4; ++i) {
    testCardRespond(0);
  }
  testCardRespond(0x5C);
  testCardRespond(0x5D);
  testCardRespond(0x4E);       // 'N' -- PROTO-4b
  psxCardWrite(0x00, 0, g_payload);
  driveTransfer();
  expectEq(psxCardChannel(0)->state, kPsxCardPresent | kPsxCardTransferFailed,
           "PROTO-4b: 'N' is a failure");
}

void testInfoStopsAfterTheStatusByte() {
  reset();
  psxStartCard();
  testCardRespond(0);          // step 1 discard
  testCardRespond(0);          // step 2
  testCardRespond(0);          // step 3, a clean status byte
  testCardRespond(0x5A);       // step 4
  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass), 0x0004,
                                      kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);

  expectEq(psxCardInfo(0x00), 1, "CARD-4: queued");
  driveTransfer();
  expectEq(psxTestEvent(handle), 1, "PROTO-5: four steps and done");
  // PROTO-5: it sends 'R', not a command of its own.
  expectEq(g_cardOut[1], 'R', "PROTO-5: 'R', like a read");
  expectEq(g_cardOutCount, 4u, "PROTO-5: and only four bytes go out");
  psxCloseEvent(handle);
}

void testInfoReportsTheFaultBit() {
  reset();
  psxStartCard();
  const int32_t handle = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass),
                                      kPsxCardEventFault, kPsxEventModeNoCallback, 0);
  psxEnableEvent(handle);
  testCardRespond(0); testCardRespond(0);
  testCardRespond(kPsxCardStatusFault);
  testCardRespond(0x5A);
  psxCardInfo(0x00);
  driveTransfer();
  // PROTO-5: info is the only step that tests both bits.
  expectEq(psxTestEvent(handle), 1, "PROTO-6: 0x04 reports 0x8000");
  expectEq(psxCardChannel(0)->state, kPsxCardPresent, "PROTO-6: not a failure");
  psxCloseEvent(handle);
}

}  // namespace

int main() {
  testInitMarksBothChannels();
  testInitStoresThePadArgument();
  testReadRecordsTheRequest();
  testWriteAndInfoDifferOnlyInConstants();
  testASecondRequestIsRefused();
  testTheSectorBound();
  testTheBusyTestComesFirst();
  testChannelSelection();
  testStateReaders();
  testCardPortReportsChannelZero();
  testStartCard();
  testStartCardStartsThePort();
  testStartCardIsIdempotent();
  testStopCardIsNotTheMirror();
  testNewCardAndChangeClearPad();
  testVerifierClaimsVblank();
  testInitInstallsTheNode();
  testHandlerAcknowledgesOnlyWhenThePadFlagIsSet();
  testTheTickOnlyRunsWhileStarted();
  testEveryEventIsUndeliveredEachFrame();
  testTheChannelAlternates();
  testAnIdleChannelWaitsItsTurn();
  testTheWatchdog();
  testTheErrorFlagSurvivesUntilTheNextRequest();
  testXferVerifier();
  testInitInstallsBothNodes();
  testARequestRunsEndToEnd();
  testTheConnectorBitFollowsTheChannel();
  testTheSuppressionFlag();
  testAReadSucceeds();
  testAReadRejectsABadHandshake();
  testAReadRejectsABadChecksum();
  testTheStatusByteStopsTheTransfer();
  testNewCardSuppressesTheStatusCheck();
  testAWriteSendsTheSector();
  testAWriteRejectedByTheCard();
  testInfoStopsAfterTheStatusByte();
  testInfoReportsTheFaultBit();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all card tests passed\n");
  return 0;
}
