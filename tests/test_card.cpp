// Tests for docs/spec/29-card-request-queue.md.

#include "card_stub.hpp"
#include "chain_table_stub.hpp"

#include <psx/card.hpp>
#include <psx/exception_chain.hpp>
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
  resetTestCard();
  resetTestChains();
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
  // CARD-6a: group 2's, so they stay unset.
  expect(psxCardNode()->handler == nullptr, "CARD-6a: no handler yet");
  expect(psxCardNode()->verifier == nullptr, "CARD-6a: no verifier yet");
}

void testInitStoresThePadArgument() {
  resetTestCard();
  psxInitCard(7);
  expectEq(psxCardPadFlag(), 7, "CARD-6: the argument is kept");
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
  expect(g_testChains[2] == psxCardNode(), "CARD-7: the node is on chain 2");
  expectEq(g_cardCriticalDepth, 0, "CARD-7: the critical section is balanced");
  expectEq(g_cardCriticalEnters, 1, "CARD-7: and was entered once");
}

void testStartCardIsIdempotent() {
  reset();
  psxStartCard();
  psxStartCard();
  // CARD-7: the dequeue comes first, so the node appears once rather than looping.
  expect(g_testChains[2] == psxCardNode(), "CARD-7: still the head");
  expect(psxCardNode()->next == nullptr, "CARD-7: and not linked to itself");
}

void testStopCardIsNotTheMirror() {
  reset();
  psxStartCard();
  expectEq(psxStopCard(), 1, "CARD-7: returns 1");

  expectEq(psxCardRunning(), 0, "CARD-7: no longer running");
  expect(g_testChains[2] == nullptr, "CARD-7: the node is gone");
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
  testStartCardIsIdempotent();
  testStopCardIsNotTheMirror();
  testNewCardAndChangeClearPad();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all card tests passed\n");
  return 0;
}
