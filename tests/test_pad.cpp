// Tests for docs/spec/41-controller-pad.md.

#include "card_stub.hpp"
#include "chain_table_stub.hpp"
#include "pad_printf_stub.hpp"

#include <psx/card.hpp>
#include <psx/exception_chain.hpp>
#include <psx/pad.hpp>
#include <psx/port_node.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>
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

// Big enough that PAD-4b's overrun has somewhere to land without corrupting the test.
uint8_t g_pad0[64];
uint8_t g_pad1[64];

void reset() {
  resetTestCard();
  resetTestPad();
  resetTestChains();
  std::memset(g_pad0, 0xAA, sizeof(g_pad0));
  std::memset(g_pad1, 0xAA, sizeof(g_pad1));
  psxSetPadOutgoing(0, nullptr);
  psxSetPadOutgoing(1, nullptr);
  // Clears the update destination, which only psxInitPad can reach. Zero sizes leave the
  // buffers as memset left them.
  psxInitPad(g_pad0, 0, g_pad1, 0);
  psxSetPadEnabled(0);
  resetTestPad();
}

// PAD-6a: what a device puts on the wire for one complete exchange. Two bytes are
// consumed before the identifier -- the pre-drain of the data register, and the answer to
// the address byte.
void scriptDevice(uint8_t id, const uint8_t* data, uint32_t count) {
  testCardRespond(0xFF);
  testCardRespond(0xFF);
  testCardRespond(id);
  testCardRespond(0x5A);
  testCardRespond(data, count);
}

// A digital pad: identifier 0x41, one half-word of buttons.
void scriptDigitalPad(uint16_t buttons) {
  const uint8_t data[2] = {static_cast<uint8_t>(buttons >> 8),
                           static_cast<uint8_t>(buttons & 0xFF)};
  scriptDevice(kPsxPadIdDigital, data, 2);
}

// -- PAD-4: InitPad --------------------------------------------------------------------

void testInitRecordsBothBuffers() {
  reset();
  expectEq(psxInitPad(g_pad0, 8, g_pad1, 12), 1, "PAD-4: returns 1");
  expect(psxPadBuffer(0) == g_pad0, "PAD-4: port 0's buffer");
  expect(psxPadBuffer(1) == g_pad1, "PAD-4: port 1's buffer");
  expectEq(psxPadBufferSize(0), 8, "PAD-4: and its size");
  expectEq(psxPadBufferSize(1), 12, "PAD-4: and the other");
  // PAD-4b: the sizes are used for exactly one thing.
  expectEq(g_pad0[7], 0, "PAD-4b: cleared to the size given");
  expectEq(g_pad0[8], 0xAA, "PAD-4b: and not one byte further");
  expectEq(g_pad1[11], 0, "PAD-4b: the second buffer too");
  expectEq(g_pad1[12], 0xAA, "PAD-4b: and no further");
}

void testInitPrintsTheBanner() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  expectEq(g_padPrintfCalls, 1, "PAD-4a: the banner is printed");
  // PAD-4a: "%s\n" applied to a pointer, which is what a caller intercepting printf sees.
  expect(std::string_view(g_padPrintfText) == "%s\n", "PAD-4a: as %s and a newline");
  expectEq(g_padPrintfArgs, 1, "PAD-4a: with one argument");
}

void testInitLeavesPollingEnabled() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  // PAD-4c: cleared on the way in and set on the way out.
  expectEq(psxPadEnabled(), 1, "PAD-4c: enabled at exit");
  expect(psxPadUpdateDest() == nullptr, "PAD-4: and the update destination is cleared");
}

void testInitClearsTheOutgoingSlots() {
  reset();
  const uint8_t outgoing[4] = {1, 1, 1, 1};
  psxSetPadOutgoing(0, outgoing);
  psxInitPad(g_pad0, 8, g_pad1, 8);
  // PAD-5: both slots, which is why a poll on an unmodified machine sends only zeroes.
  scriptDigitalPad(0x1234);
  g_cardPortAutoAck = true;
  psxPadTick();
  expectEq(g_cardOut[4], 0, "PAD-5: the outgoing slot was cleared by InitPad");
}

void testInitCardEnablesPolling() {
  reset();
  // PAD-4d: CARD-6's argument, whose reader is this driver.
  psxInitCard(1);
  expectEq(psxPadEnabled(), 1, "PAD-4d: InitCard(1) turns pad polling on");
  psxInitCard(0);
  expectEq(psxPadEnabled(), 0, "PAD-4d: and InitCard(0) turns it off");
}

// -- PAD-2: the shared node -------------------------------------------------------------

void testBothInitsFillTheSameNode() {
  reset();
  psxPortNode()->handler = nullptr;
  psxPortNode()->verifier = nullptr;
  psxInitPad(g_pad0, 8, g_pad1, 8);
  expect(psxPortNode()->handler == psxPortNodeHandler, "PAD-2c: InitPad fills the node");
  expect(psxPortNode()->verifier == psxPortNodeVerifier, "PAD-2c: both halves");

  psxPortNode()->handler = nullptr;
  psxInitCard(0);
  expect(psxPortNode()->handler == psxPortNodeHandler, "PAD-2c: InitCard fills it too");
}

void testStartPadRegistersTheSharedNode() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  g_cardIrqStat = 0x01;
  expectEq(psxStartPad(), 1, "PAD-2d: returns 1");
  expect(g_testChains[2].first == psxPortNode(), "PAD-2: on chain 2");
  // PAD-2d: the one difference from StartCard.
  expectEq(g_cardIrqStat & 0x01, 0, "PAD-2d: StartPad acknowledges VBLANK");
  expectEq(g_cardIrqMask & 0x01, 0x01, "PAD-2d: and unmasks it");
  expectEq(g_cardCriticalDepth, 0, "PAD-2d: the critical section is balanced");
}

void testStartCardDoesNotAcknowledge() {
  reset();
  psxInitCard(0);
  g_cardIrqStat = 0x01;
  psxStartCard();
  expectEq(g_cardIrqStat & 0x01, 0x01, "PAD-2d: StartCard leaves VBLANK asserted");
}

void testBothStartsAreIdempotentAndShareOneRegistration() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  psxStartPad();
  psxStartCard();
  psxStartPad();
  expect(g_testChains[2].first == psxPortNode(), "PAD-2d: still the head");
  expect(psxPortNode()->next == nullptr, "PAD-2d: and one registration, not three");
}

void testStoppingEitherStopsTheOther() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  psxStartCard();
  psxStopPad();
  // PAD-2e: neither Stop checks whether the other client is still running.
  expect(g_testChains[2].first == nullptr, "PAD-2e: StopPad removed the card's node");

  psxStartPad();
  psxStopCard();
  expect(g_testChains[2].first == nullptr, "PAD-2e: and StopCard removes the pad's");
}

void testStopPadLeavesPollingEnabled() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  psxStartPad();
  psxStopPad();
  // PAD-2e: only StopCard clears its own client flag.
  expectEq(psxPadEnabled(), 1, "PAD-2e: StopPad does not disable the pad");
  // PAD-2f: the reference writes no return value at all.
  expectEq(psxStopPad(), 0, "PAD-2f: ours answers 0");
}

void testHandlerRunsThePadBeforeTheAcknowledge() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  psxStartPad();
  g_cardIrqStat = 0x01;
  psxPortNodeHandler(0);
  // PAD-2a: the poll ran (it wrote its failure into the buffer) and VBLANK was cleared.
  expectEq(g_pad0[0], 0xFF, "PAD-2a: the pad half ran");
  expectEq(g_cardIrqStat & 0x01, 0, "PAD-2a: and the acknowledge after it");

  psxSetPadEnabled(0);
  g_pad0[0] = 0;
  g_cardIrqStat = 0x01;
  psxPortNodeHandler(0);
  expectEq(g_pad0[0], 0, "PAD-4c: a disabled driver is skipped");
  expectEq(g_cardIrqStat & 0x01, 0, "SCHED-1c: the acknowledge is not the pad's gate");
}

// -- PAD-3: the port reset ---------------------------------------------------------------

void testStartPadResetsThePort() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  psxStartPad();
  expect(g_cardPortWriteCount >= 4, "PAD-3: the port was configured");
  expectEq(g_cardPortWrites[0].value, 0x40, "PAD-3: reset");
  expectEq(g_cardPortWrites[1].reg, 0x0E, "PAD-3: then the baud rate");
  expectEq(g_cardPortWrites[1].value, 0x88, "PAD-3: 0x88");
  expectEq(g_cardPortWrites[2].reg, 0x08, "PAD-3: then the mode");
  expectEq(g_cardPortWrites[2].value, 0x0D, "PAD-3: 0x0D");
}

void testThePortResetClearsTheNewCardFlag() {
  reset();
  psxInitCard(0);
  psxNewCard();
  expectEq(psxCardNewCardFlag(), 1, "CARD-8: the flag is set");
  psxStartPort();
  // PAD-3a: CARD-7d left this out, having read docs/analysis/33's second note about the
  // word rather than its first.
  expectEq(psxCardNewCardFlag(), 0, "PAD-3a: and the port reset clears it");
}

// -- PAD-6: the poll -----------------------------------------------------------------

void testACompleteExchange() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  scriptDigitalPad(0xFEDC);
  g_cardPortAutoAck = true;
  psxPadTick();

  expectEq(g_pad0[0], 0, "PAD-6a: 0 means the exchange completed");
  expectEq(g_pad0[1], kPsxPadIdDigital, "PAD-6a: buf[1] is the identifier");
  expectEq(g_pad0[2], 0xFE, "PAD-6a: and the payload follows");
  expectEq(g_pad0[3], 0xDC, "PAD-6a: both bytes");
  // PAD-6a: the address byte and the command byte.
  expectEq(g_cardOut[0], 0x01, "PAD-6a: the controller is addressed");
  expectEq(g_cardOut[1], 0x42, "PAD-6a: then asked for the buttons");
}

void testAnIdentifierOfZeroAsksForSixteenHalfWords() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 4);
  uint8_t data[32];
  for (uint32_t i = 0; i < sizeof(data); ++i) {
    data[i] = static_cast<uint8_t>(i + 1);
  }
  scriptDevice(0x40, data, sizeof(data));
  g_cardPortAutoAck = true;
  psxPadTick();

  expectEq(g_pad0[0], 0, "PAD-6a: it completed");
  // PAD-6a: a low nibble of 0 is the longest transfer, not the shortest.
  expectEq(g_pad0[2], 1, "PAD-6a: the first payload byte");
  expectEq(g_pad0[33], 32, "PAD-6a: and the thirty-second");
  // PAD-4b: thirty-four bytes written into a buffer declared as four.
  expectEq(psxPadBufferSize(1), 4, "PAD-4b: the size is recorded");
}

void testAPollWithNoAcknowledgeGivesUp() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  scriptDigitalPad(0x1234);
  // PAD-6b: the fake device never raises the port's interrupt.
  g_cardPortAutoAck = false;
  psxPadTick();
  expectEq(g_pad0[0], 0xFF, "PAD-6b: 81 polls and then 0xFF");
  expectEq(g_pad0[1], 0, "PAD-6a: and no identifier was reached");
}

void testAWrongHandshakeGivesUp() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  testCardRespond(0xFF);
  testCardRespond(0xFF);
  testCardRespond(kPsxPadIdDigital);
  // PAD-6a: the device must answer 0x5A.
  testCardRespond(0x00);
  g_cardPortAutoAck = true;
  psxPadTick();
  expectEq(g_pad0[0], 0xFF, "PAD-6a: a bad handshake fails the exchange");
  expectEq(g_pad0[1], kPsxPadIdDigital, "PAD-6a: the identifier is kept anyway");
}

void testAFailedPollPulsesTheOtherConnector() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  g_cardPortAutoAck = false;
  g_cardPortWriteCount = 0;
  psxPadTick();
  // PAD-6f: port 0's failure selects connector 1 and port 1's selects connector 0.
  bool pulsedConnector1 = false;
  bool pulsedConnector0 = false;
  for (uint32_t i = 0; i < g_cardPortWriteCount && i < kMaxPortWrites; ++i) {
    pulsedConnector1 = pulsedConnector1 || g_cardPortWrites[i].value == 0x2002;
    pulsedConnector0 = pulsedConnector0 || g_cardPortWrites[i].value == 0x0002;
  }
  expect(pulsedConnector1, "PAD-6f: port 0's failure pulses connector 1");
  expect(pulsedConnector0, "PAD-6f: and port 1's pulses connector 0");
}

void testTheOutgoingStreamIsOneBitPerByte() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  // PAD-6e: the values never travel. out[0] gates the stream and each later byte
  // contributes only whether it is zero.
  const uint8_t outgoing[4] = {0x99, 0x00, 0x77, 0x00};
  psxSetPadOutgoing(0, outgoing);
  scriptDigitalPad(0x0000);
  g_cardPortAutoAck = true;
  psxPadTick();
  // Writes 0, 1 and 2 are the address, the command and the handshake; the payload follows.
  expectEq(g_cardOut[3], 0, "PAD-6e: out[1] is zero, so a zero goes out");
  expectEq(g_cardOut[4], 1, "PAD-6e: out[2] is not, so a one does -- not 0x77");
}

void testAGatedOutgoingStreamSendsNothing() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  // PAD-6c, PAD-6e: out[0] == 0 disables the whole stream, and it is loaded before the
  // pointer is tested on the reference. Ours tests first, so a null pointer is safe.
  const uint8_t outgoing[4] = {0x00, 0xFF, 0xFF, 0xFF};
  psxSetPadOutgoing(0, outgoing);
  scriptDigitalPad(0x0000);
  g_cardPortAutoAck = true;
  psxPadTick();
  expectEq(g_cardOut[3], 0, "PAD-6e: a zero gate sends zeroes");
  expectEq(g_cardOut[4], 0, "PAD-6e: for every byte");
}

// -- PAD-7: SetupPad --------------------------------------------------------------------

void testSetupPadAcceptsTwoTypes() {
  reset();
  uint32_t dest = 0;
  expectEq(psxSetupPad(kPsxPadTypeSixButton, &dest), 2, "PAD-7: returns 2");
  expect(psxPadUpdateDest() == &dest, "PAD-7: and registers the destination");
  expect(g_testChains[2].first == psxPortNode(), "PAD-7: it also starts the pad");
  // PAD-7: its own buffers, not the caller's.
  expect(psxPadBuffer(0) != nullptr, "PAD-7: with buffers of its own");
  expectEq(psxPadBufferSize(0), kPsxPadBufferBytes, "PAD-7: sized at 2 + 32");
  expectEq(psxPadBufferSize(1), kPsxPadBufferBytes, "PAD-7: both of them");

  reset();
  expectEq(psxSetupPad(kPsxPadTypeSixButtonAlt, &dest), 2, "PAD-7: and the other value");
}

void testSetupPadRefusesTheOtherTypes() {
  reset();
  uint32_t dest = 0;
  expectEq(psxSetupPad(kPsxPadTypeDualCross, &dest), 0, "PAD-7: an unsupported type");
  expectEq(g_padPrintfCalls, 1, "PAD-7: says so once");
  expectEq(g_padPrintfArgs, 1, "PAD-7: with no number of its own");
  expect(psxPadUpdateDest() == nullptr, "PAD-7: and changes nothing");
  expect(g_testChains[2].first == nullptr, "PAD-7: the node stays unregistered");

  reset();
  // PAD-7: 0x10000000 is not 0x10000001, and falls to the unknown case.
  expectEq(psxSetupPad(0x10000000, &dest), 0, "PAD-7: one bit away is unknown");
}

void testTheUnknownTypeMessagePrintsTheSecondArgument() {
  reset();
  uint32_t dest = 0;
  psxSetupPad(0x12345678, &dest);
  expectEq(g_padPrintfCalls, 1, "PAD-7a: printed once");
  expectEq(g_padPrintfArgs, 1, "PAD-7a: with one argument");
  // PAD-7a: the reference never sets it, so what is printed is the destination and the
  // type it is refusing is never shown.
  expectEq(g_padPrintfFirstArg,
           static_cast<int32_t>(reinterpret_cast<uintptr_t>(&dest)),
           "PAD-7a: and it is the destination, not the type");
}

// -- PAD-8: the fold --------------------------------------------------------------------

void testFoldPutsPortOneLowAndPortTwoHigh() {
  reset();
  psxInitPad(g_pad0, 40, g_pad1, 40);
  uint32_t dest = 0;
  scriptDigitalPad(0xABCD);   // port 0
  scriptDigitalPad(0x1234);   // port 1
  g_cardPortAutoAck = true;
  psxPadTick();

  psxSetupPad(kPsxPadTypeSixButton, &dest);
  // psxSetupPad re-inits, so drive the fold against buffers it now owns.
  psxPadBuffer(0)[0] = 0;
  psxPadBuffer(0)[1] = kPsxPadIdDigital;
  psxPadBuffer(0)[2] = 0xAB;
  psxPadBuffer(0)[3] = 0xCD;
  psxPadBuffer(1)[0] = 0;
  psxPadBuffer(1)[1] = kPsxPadIdDigital;
  psxPadBuffer(1)[2] = 0x12;
  psxPadBuffer(1)[3] = 0x34;
  expectEq(static_cast<uint32_t>(psxUpdatePad()), 0x1234ABCDu,
           "PAD-8: port 1 low, port 2 high");
  expectEq(dest, 0x1234ABCDu, "PAD-8: and the destination holds the same word");
}

void testFoldReportsAbsenceAsNothingPressed() {
  reset();
  uint32_t dest = 0;
  psxSetupPad(kPsxPadTypeSixButton, &dest);
  // PAD-8: a failed poll and an unrecognised device are both 0xFFFF, which is also what a
  // pad with no button held reads as. A caller cannot tell them apart.
  psxPadBuffer(0)[0] = 0xFF;
  psxPadBuffer(1)[0] = 0;
  psxPadBuffer(1)[1] = 0x53;
  psxPadBuffer(1)[2] = 0x00;
  psxPadBuffer(1)[3] = 0x00;
  expectEq(static_cast<uint32_t>(psxUpdatePad()), 0xFFFFFFFFu,
           "PAD-8: absent and unrecognised both read as idle");
}

void testTheAnalogButtonDeviceIsSynthesised() {
  reset();
  uint32_t dest = 0;
  psxSetupPad(kPsxPadTypeSixButton, &dest);
  uint8_t* const buf = psxPadBuffer(0);
  buf[0] = 0;
  buf[1] = kPsxPadIdAnalogButtons;
  buf[2] = 0x00;
  buf[3] = 0x00;
  buf[5] = 0x10;   // one below the threshold
  buf[6] = 0x10;
  psxUpdatePad();
  // PAD-8b: eight bits forced released, and neither pressure reached the threshold.
  expectEq(dest & 0xFFFF, kPsxPadAbsentButtons, "PAD-8b: the absent buttons are released");

  buf[5] = kPsxPadPressure;
  psxUpdatePad();
  expectEq(dest & 0x0040, 0, "PAD-8b: 0x11 is pressed");
  expectEq(dest & 0x0080, 0x0080, "PAD-8b: and the other is not");

  buf[6] = 0xFF;
  psxUpdatePad();
  expectEq(dest & 0x0080, 0, "PAD-8b: now both are");
  // PAD-8b: one shoulder bit is deliberately outside the mask.
  expectEq(dest & 0x0008, 0, "PAD-8b: 0x0008 is not in 0x07C7");
}

void testANullDestinationReturnsInsteadOfWriting() {
  reset();
  psxInitPad(g_pad0, 8, g_pad1, 8);
  // PAD-8a: the reference stores here with no test, over address 0.
  expect(psxPadUpdateDest() == nullptr, "PAD-8a: InitPad clears the destination");
  expectEq(psxUpdatePad(), 0, "PAD-8a: and a direct call returns rather than writing");
}

}  // namespace

int main() {
  testInitRecordsBothBuffers();
  testInitPrintsTheBanner();
  testInitLeavesPollingEnabled();
  testInitClearsTheOutgoingSlots();
  testInitCardEnablesPolling();

  testBothInitsFillTheSameNode();
  testStartPadRegistersTheSharedNode();
  testStartCardDoesNotAcknowledge();
  testBothStartsAreIdempotentAndShareOneRegistration();
  testStoppingEitherStopsTheOther();
  testStopPadLeavesPollingEnabled();
  testHandlerRunsThePadBeforeTheAcknowledge();

  testStartPadResetsThePort();
  testThePortResetClearsTheNewCardFlag();

  testACompleteExchange();
  testAnIdentifierOfZeroAsksForSixteenHalfWords();
  testAPollWithNoAcknowledgeGivesUp();
  testAWrongHandshakeGivesUp();
  testAFailedPollPulsesTheOtherConnector();
  testTheOutgoingStreamIsOneBitPerByte();
  testAGatedOutgoingStreamSendsNothing();

  testSetupPadAcceptsTwoTypes();
  testSetupPadRefusesTheOtherTypes();
  testTheUnknownTypeMessagePrintsTheSecondArgument();

  testFoldPutsPortOneLowAndPortTwoHigh();
  testFoldReportsAbsenceAsNothingPressed();
  testTheAnalogButtonDeviceIsSynthesised();
  testANullDestinationReturnsInsteadOfWriting();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all pad tests passed\n");
  return 0;
}
