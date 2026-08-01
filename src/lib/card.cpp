// The card request queue and lifecycle.
//
// Implements docs/spec/29-card-request-queue.md.
//
// B-functions, so kernel-resident -- no PSX_ROM_UNIT. Portable apart from what
// src/kernel/card_shim.cpp holds (CARD-9): I_MASK, and the two critical-section
// syscalls.

#include <psx/card.hpp>

#include <psx/card_dir.hpp>
#include <psx/event.hpp>
#include <psx/rcnt.hpp>

namespace {

// XFER-7, DIR-4: which of the five slots reports a spec. The reference calls the slot
// through the A0 vector immediately before delivering the event, and DIR-4a is why they
// are no longer stubs -- the directory layer's blocking waits are built on them.
int32_t outcomeForSpec(int32_t spec) {
  switch (spec) {
    case 0x0004:
      return kPsxCardOutcomeDone;
    case kPsxCardEventTimeout:
      return kPsxCardOutcomeTimeout;
    case kPsxCardEventNewCard:
      return kPsxCardOutcomeNewCard;
    case 0x0200:
      return kPsxCardOutcomeFifth;
    // PROTO-9's 0x8001 is one bit from 0x8000 and reports the same failure.
    default:
      return kPsxCardOutcomeFailed;
  }
}

PsxCardChannel g_channels[kPsxCardChannels];
PsxExcNode g_node;
// XFER-1: the transfer node, on priority 1.
PsxExcNode g_xferNode;

// The transport's, cleared here and read there (CARD-6a).
int32_t g_step;
int32_t g_servicedChannel;
int32_t g_reportChannel;
int32_t g_requestScalar;

// DIR-10: C0(1Ah)'s variable. Kernel-resident because C0 entry points are, and read
// through the vector by the ROM-resident lookup that depends on it.
int32_t g_findMode;

int32_t g_running;
int32_t g_inFlight;
// XFER-1b: cleared per transfer and never set -- our fast path does not exist (CARD-6b).
int32_t g_fastPathHandled;
// XFER-6.
int32_t g_reportSuppressed;
// XFER-2.
int32_t g_connectorBit;
int32_t g_newCard;
int32_t g_pad;
int32_t g_initFlag;

// B0(5Bh)'s. The controller driver reads it and is out of scope (CARD-8).
int32_t g_padClear;

// CARD-2a: arithmetic, so it rounds toward zero and a negative port is not rejected --
// port -1 names channel 0, which is a real channel.
int32_t channelOf(int32_t port) { return port / 16; }

// CARD-2b: bounded, where the reference is not. Indexing the state array with a channel
// it does not have reads adjacent kernel data as a state byte, which is undefined
// behaviour rather than an observable result (HEAP-0). Refusing is what the reference
// does whenever that byte happens to be zero.
bool channelExists(int32_t chan) { return chan >= 0 && chan < kPsxCardChannels; }

// CARD-4: one function, four constants.
int32_t queue(int32_t port, int32_t sector, void* buffer, PsxCardMachine machine,
              uint8_t pending, bool boundSector) {
  const int32_t chan = channelOf(port);
  if (!channelExists(chan)) {
    return 0;
  }
  // CARD-3b: and this is what makes a busy channel refuse, because a pending request
  // has already cleared the bit.
  if ((g_channels[chan].state & kPsxCardPresent) == 0) {
    return 0;
  }
  // CARD-4b: after the presence test, as the reference has it, and inclusive.
  // CARD-4c: _card_info has no sector, so it does not get here.
  if (boundSector && (sector < 0 || sector > kPsxCardSectorLimit)) {
    return 0;
  }

  g_step = 0;
  g_requestScalar = 0;
  g_channels[chan].port = port;
  g_channels[chan].buffer = buffer;
  g_channels[chan].machine = machine;
  g_channels[chan].sector = sector;
  // CARD-3d: last, and assigned rather than or-ed (CARD-3a). Only this store makes the
  // request visible to an interrupt that could arrive between any two of the others.
  g_channels[chan].state = pending;
  return 1;
}

// -- PROTO-1: the three state machines -------------------------------------------------

// PROTO-2: every step ends this way -- acknowledge the port, then I_STAT bit 7.
void endStep() {
  psxCardWritePortControl(static_cast<uint16_t>(psxCardReadPortControl() | 0x10));
  psxCardAcknowledgeIrq(kPsxCardIrqPort);
}

// PROTO-2a: step 1 of all three, which is also the step that selects the card.
void selectCard(PsxCardChannel& channel) {
  psxCardWritePortControl(static_cast<uint16_t>(g_connectorBit | 0x1003));
  (void)psxCardReadPortData();
  psxCardWritePortData(static_cast<uint8_t>(0x81 + (channel.port & 0xF)));
  endStep();
  g_inFlight = 1;
}

// One byte out, the previous one in. `send` is what goes on the wire.
uint8_t exchange(uint8_t send) {
  const uint8_t received = psxCardReadPortData();
  psxCardWritePortData(send);
  endStep();
  return received;
}

// PROTO-6: a status report stops the transfer and is not a failure. It leaves the channel
// usable, names it, delivers its spec and suppresses XFER-5's report.
int32_t reportStatus(int32_t spec) {
  g_newCard = 0;
  g_channels[g_servicedChannel].state = kPsxCardPresent;
  g_reportChannel = g_servicedChannel;
  // PROTO-8, superseded by DIR-4a: the slot runs first, then the event.
  psxInvokeCardCallback(outcomeForSpec(spec));
  psxDeliverEvent(kPsxCardEventClass, spec);
  g_reportSuppressed = 1;
  return kPsxCardStepStop;
}

// PROTO-6: read and write both test one bit in their step 3 and report the same spec.
int32_t checkStatus(uint8_t status, int32_t spec, uint8_t bit) {
  // Every check is skipped once _new_card has been called (CARD-8).
  if (g_newCard != 0) {
    return kPsxCardStepMore;
  }
  if ((status & bit) == 0) {
    return kPsxCardStepMore;
  }
  return reportStatus(spec);
}

// PROTO-3b, PROTO-4b: the one spin in the driver, inside an interrupt handler. WAIT-3:
// volatile, or the read is hoisted and the loop cannot end.
uint8_t awaitPortThenRead() {
  while ((psxCardReadPortStatus() & 0x02) == 0) {
  }
  return psxCardReadPortData();
}

// PROTO-3: 11 handshake steps, then PROTO-7's payload, then two more.
constexpr int32_t kReadPayloadFirst = 12;
constexpr int32_t kReadPayloadLast = kReadPayloadFirst + kPsxCardSectorBytes - 2;  // 138
constexpr int32_t kReadLastByte = kReadPayloadLast + 1;                            // 139
constexpr int32_t kReadFinish = kReadLastByte + 1;                                 // 140

constexpr int32_t kWritePayloadFirst = 7;
constexpr int32_t kWritePayloadLast = kWritePayloadFirst + kPsxCardSectorBytes - 1;  // 134
constexpr int32_t kWriteChecksum = kWritePayloadLast + 1;                            // 135
constexpr int32_t kWriteFinish = kWriteChecksum + 3;                                 // 138

int32_t readMachine(int32_t step) {
  PsxCardChannel& channel = g_channels[g_servicedChannel];
  auto* buffer = static_cast<uint8_t*>(channel.buffer);
  const uint8_t high = static_cast<uint8_t>((channel.sector >> 8) & 0xFF);
  const uint8_t low = static_cast<uint8_t>(channel.sector & 0xFF);

  if (step >= kReadPayloadFirst && step <= kReadPayloadLast) {
    // PROTO-7: what the reference's patched-in routine moves. One byte per interrupt
    // either way; here it is an ordinary step.
    const uint8_t byte = exchange(0);
    buffer[channel.index] = byte;
    channel.index += 1;
    channel.checksum ^= byte;
    return kPsxCardStepMore;
  }

  switch (step) {
    case 1:
      selectCard(channel);
      return kPsxCardStepMore;
    case 2:
      (void)exchange('R');
      return kPsxCardStepMore;
    case 3: {
      const uint8_t status = exchange(0);
      return checkStatus(status, kPsxCardEventNewCard, kPsxCardStatusNew);
    }
    case 4:
      return exchange(0) == 0x5A ? kPsxCardStepMore : kPsxCardStepStop;
    case 5:
      return exchange(high) == 0x5D ? kPsxCardStepMore : kPsxCardStepStop;
    case 6:
      (void)exchange(low);
      return kPsxCardStepMore;
    case 7:
      (void)exchange(0);
      return kPsxCardStepMore;
    case 8:
      return exchange(0) == 0x5C ? kPsxCardStepMore : kPsxCardStepStop;
    case 9:
      return exchange(0) == 0x5D ? kPsxCardStepMore : kPsxCardStepStop;
    case 10:
      if (exchange(0) != high) {
        return kPsxCardStepStop;
      }
      // PROTO-3a: seeded from the address, and the payload cursor starts here.
      channel.checksum = static_cast<uint8_t>(low ^ high);
      channel.index = 0;
      return kPsxCardStepMore;
    case 11:
      // The index is what the reference sends here, which at this point is zero.
      return exchange(channel.index) == low ? kPsxCardStepMore : kPsxCardStepStop;
    default:
      break;
  }

  if (step == kReadLastByte) {
    // PROTO-7a: the 128th byte, taken by the step that has to notice the payload is over.
    const uint8_t byte = exchange(0);
    buffer[kPsxCardSectorBytes - 1] = byte;
    channel.checksum ^= byte;
    return kPsxCardStepMore;
  }
  if (step == kReadFinish) {
    if (exchange(0) != static_cast<uint8_t>(channel.checksum)) {
      return kPsxCardStepStop;
    }
    // PROTO-3b: 'G' is the card's "good".
    return awaitPortThenRead() == 0x47 ? kPsxCardStepDone : kPsxCardStepStop;
  }
  return kPsxCardStepStop;
}

int32_t writeMachine(int32_t step) {
  PsxCardChannel& channel = g_channels[g_servicedChannel];
  auto* buffer = static_cast<uint8_t*>(channel.buffer);
  const uint8_t high = static_cast<uint8_t>((channel.sector >> 8) & 0xFF);
  const uint8_t low = static_cast<uint8_t>(channel.sector & 0xFF);

  if (step >= kWritePayloadFirst && step <= kWritePayloadLast) {
    // PROTO-7a: all 128, where a read leaves its last byte to a step of its own.
    const uint8_t byte = buffer[step - kWritePayloadFirst];
    (void)exchange(byte);
    channel.checksum ^= byte;
    return kPsxCardStepMore;
  }

  switch (step) {
    case 1:
      selectCard(channel);
      return kPsxCardStepMore;
    case 2:
      (void)exchange('W');
      return kPsxCardStepMore;
    case 3: {
      const uint8_t status = exchange(0);
      // PROTO-4c: saved now, judged in the last step, on a different bit.
      channel.saved_status = status;
      return checkStatus(status, kPsxCardEventNewCard, kPsxCardStatusNew);
    }
    case 4:
      return exchange(0) == 0x5A ? kPsxCardStepMore : kPsxCardStepStop;
    case 5:
      if (exchange(high) != 0x5D) {
        return kPsxCardStepStop;
      }
      // PROTO-4a: seeded here and completed in the next step.
      channel.checksum = high;
      return kPsxCardStepMore;
    case 6:
      (void)exchange(low);
      channel.checksum ^= low;
      return kPsxCardStepMore;
    default:
      break;
  }

  if (step == kWriteChecksum) {
    // The reference reads twice here: its fast path left a byte pending.
    (void)psxCardReadPortData();
    (void)exchange(static_cast<uint8_t>(channel.checksum));
    return kPsxCardStepMore;
  }
  if (step == kWriteChecksum + 1) {
    (void)exchange(0);
    return kPsxCardStepMore;
  }
  if (step == kWriteChecksum + 2) {
    return exchange(0) == 0x5C ? kPsxCardStepMore : kPsxCardStepStop;
  }
  if (step == kWriteFinish) {
    if (exchange(0) != 0x5D) {
      return kPsxCardStepStop;
    }
    const uint8_t result = awaitPortThenRead();
    // PROTO-4c: the byte saved seven steps ago, on bit 0x04 rather than 0x08.
    if (g_newCard == 0 && (channel.saved_status & kPsxCardStatusFault) != 0) {
      (void)reportStatus(kPsxCardEventWriteFault);
    }
    // PROTO-4b: three cases, two of which answer the same as everything else. Kept as
    // three, because collapsing them loses the only sign they were meant to differ.
    switch (result) {
      case 0x47:  // 'G'
        return kPsxCardStepDone;
      case 0x4E:  // 'N'
        return kPsxCardStepStop;
      case 0xFF:
        return kPsxCardStepStop;
      default:
        return kPsxCardStepStop;
    }
  }
  return kPsxCardStepStop;
}

int32_t infoMachine(int32_t step) {
  PsxCardChannel& channel = g_channels[g_servicedChannel];
  switch (step) {
    case 1:
      selectCard(channel);
      return kPsxCardStepMore;
    case 2:
      // PROTO-5: 'R', not a command of its own.
      (void)exchange('R');
      return kPsxCardStepMore;
    case 3: {
      const uint8_t status = exchange(0);
      if (g_newCard != 0) {
        return kPsxCardStepMore;
      }
      // The only step that tests both bits, which is what makes this the call that
      // answers "what is in this slot".
      if ((status & kPsxCardStatusFault) != 0) {
        return reportStatus(kPsxCardEventFault);
      }
      if ((status & kPsxCardStatusNew) != 0) {
        return reportStatus(kPsxCardEventNewCard);
      }
      return kPsxCardStepMore;
    }
    case 4:
      return exchange(0) == 0x5A ? kPsxCardStepDone : kPsxCardStepStop;
    default:
      return kPsxCardStepStop;
  }
}

// XFER-2c, answered: the three machines exist. A channel with no request still answers
// Stop, which is what an out-of-range step does too (PROTO-1).
int32_t runStep(PsxCardMachine machine) {
  switch (machine) {
    case kPsxCardMachineRead:
      return readMachine(g_step);
    case kPsxCardMachineWrite:
      return writeMachine(g_step);
    case kPsxCardMachineInfo:
      return infoMachine(g_step);
    case kPsxCardMachineNone:
    default:
      return kPsxCardStepStop;
  }
}

// SCHED-3: alternate every frame, then look at that one channel only.
void schedule() {
  g_servicedChannel = 1 - g_servicedChannel;
  PsxCardChannel& channel = g_channels[g_servicedChannel];
  // CARD-3a from the other side: Present means "no request pending".
  if ((channel.state & kPsxCardPresent) != 0) {
    return;
  }

  // XFER-1b: the fast path's flag, cleared where the reference clears it. Group 2c's
  // context goes here too.
  g_fastPathHandled = 0;
  psxSysDeqIntRP(1, &g_xferNode);
  psxSysEnqIntRP(1, &g_xferNode);
  g_step = 0;
  g_reportSuppressed = 0;
  // PROTO-2a: the in-flight flag is the machine's step 1, not the scheduler's.
  // The first step runs immediately rather than waiting for an interrupt.
  psxCardXferHandler(0);
}

// CARD-7d: the reference's own delay between the port's control writes -- a countdown of
// ten, which is a few dozen cycles. Volatile so it survives being obviously pointless.
void portSettle() {
  volatile int32_t n = 10;
  while (n != 0) {
    n = n - 1;
  }
}

// CARD-7d: the controller port's own start, which StartCard runs before anything else.
// Nothing else configures the port, so without this SIO_BAUD and SIO_MODE are still zero
// when the first transfer selects a card -- and no byte is ever clocked out. That was
// DIR-14.
void startPort() {
  psxCardWritePortControl(0x40);
  psxCardWritePortBaud(0x88);
  psxCardWritePortMode(0x0D);
  psxCardWritePortControl(0);
  portSettle();
  // A select pulse on each connector in turn, with the same gap between them.
  psxCardWritePortControl(0x0002);
  portSettle();
  psxCardWritePortControl(0x2002);
  portSettle();
  psxCardWritePortControl(0);
}

// SCHED-4: the previous frame's transfer did not finish.
void watchdog() {
  g_inFlight = 0;
  g_step = 0;
  g_requestScalar = 0;
  // SCHED-4: bit 7, the controller/memory-card line -- not bit 8, the serial port.
  psxCardAcknowledgeIrq(kPsxCardIrqPort);
  psxCardMaskIrq(kPsxCardIrqPort);
  psxCardWritePortControl(0);

  // SCHED-4b: usable again AND flagged. Nothing clears the flag; the next request
  // assigns over it (CARD-3a).
  g_channels[g_servicedChannel].state = kPsxCardPresent | kPsxCardError;
  g_newCard = 0;
  g_reportChannel = g_servicedChannel;
  // SCHED-4c, superseded by DIR-4a: A0(A9h) is the directory layer's timeout flag, and
  // it is the only thing that ends DIR-4c's untimed wait.
  psxInvokeCardCallback(kPsxCardOutcomeTimeout);
  psxDeliverEvent(kPsxCardEventClass, kPsxCardEventTimeout);

  // SCHED-4d: reinitialised, not merely stopped.
  psxCardWritePortControl(0x40);
  psxCardWritePortBaud(0x88);
  psxCardWritePortMode(0x0D);
  psxCardWritePortControl(0);
}

}  // namespace

extern "C" {

PsxCardChannel* psxCardChannel(int32_t chan) { return &g_channels[chan]; }
int32_t psxCardStep() { return g_step; }
void psxSetCardStep(int32_t step) { g_step = step; }
int32_t psxCardServicedChannel() { return g_servicedChannel; }
int32_t psxCardRunning() { return g_running; }
int32_t psxCardInFlight() { return g_inFlight; }
void psxSetCardInFlight(int32_t value) { g_inFlight = value; }
int32_t psxCardNewCardFlag() { return g_newCard; }
int32_t psxCardPadFlag() { return g_pad; }
int32_t psxCardPadClearFlag() { return g_padClear; }
PsxExcNode* psxCardNode() { return &g_node; }

// -- CARD-4: the requests -------------------------------------------------------------

int32_t psxCardRead(int32_t port, int32_t sector, void* buffer) {
  return queue(port, sector, buffer, kPsxCardMachineRead, kPsxCardReadPending, true);
}

int32_t psxCardWrite(int32_t port, int32_t sector, void* buffer) {
  return queue(port, sector, buffer, kPsxCardMachineWrite, kPsxCardWritePending, true);
}

int32_t psxCardInfo(int32_t port) {
  // CARD-4c: no sector and no range check, so both fields are stored as zero.
  return queue(port, 0, nullptr, kPsxCardMachineInfo, kPsxCardInfoPending, false);
}

// -- CARD-5: the state readers --------------------------------------------------------

int32_t psxCardPort() {
  // CARD-5a: nothing in this group writes the index, so this answers about channel 0.
  return g_channels[g_reportChannel].port;
}

int32_t psxCardState(int32_t chan) { return g_channels[chan].state; }

int32_t psxCardWait(int32_t chan) {
  // CARD-5b, WAIT-3: volatile, because only an interrupt handler can end this loop and a
  // hoisted load would spin forever. WAIT-3a decodes the built image to prove the load
  // stayed inside it, which is the only check that can.
  volatile uint8_t* state = &g_channels[chan].state;
  while ((*state & kPsxCardPresent) == 0) {
  }
  return *state;
}

// -- SCHED-1, SCHED-2: the node ------------------------------------------------------

int32_t psxCardVerifier() {
  // SCHED-1a: IRQ-5's shape, for VBLANK.
  if ((psxCardIrqMask() & kPsxCardIrqVblank) == 0) {
    return 0;
  }
  return (psxCardIrqStat() & kPsxCardIrqVblank) != 0 ? 1 : 0;
}

void psxCardHandler(int32_t) {
  // SCHED-1: the reference scans the controller ports here when InitCard was given a
  // non-zero argument. That is the pad driver and is out of scope entirely; psxCardPadFlag
  // is stored (CARD-6) so the eventual implementation has its condition.

  // SCHED-1c: B0(5Bh)'s flag, which psxStartCard sets. Clearing it leaves VBLANK
  // asserted with the timer node already told not to clear it, and the machine takes the
  // interrupt again immediately. Reproduced, and not guarded against.
  if (g_padClear != 0) {
    psxCardAcknowledgeIrq(kPsxCardIrqVblank);
  }

  if (g_running != 0) {
    psxCardTick();
  }
  // SCHED-1b: returns, so the chain walk continues. IRQ-6b's timer handlers resume the
  // thread instead; this one deliberately gets out of the way.
}

// XFER-4, XFER-5: the shared tail. `state` and `spec` are what the outcome reports.
void finish(uint8_t state, int32_t spec) {
  if (g_reportSuppressed != 0) {
    return;
  }
  g_newCard = 0;
  g_channels[g_servicedChannel].state = state;
  g_reportChannel = g_servicedChannel;
  // XFER-7b, superseded by DIR-4a: the slot runs immediately before the event.
  psxInvokeCardCallback(outcomeForSpec(spec));
  psxDeliverEvent(kPsxCardEventClass, spec);
}

void releasePort() {
  psxSysDeqIntRP(1, &g_xferNode);
  psxCardAcknowledgeIrq(kPsxCardIrqPort);
  psxCardMaskIrq(kPsxCardIrqPort);
}

void psxCardTick() {
  // SCHED-2b: all five, every frame. DLV-2 is why -- a descriptor still marked delivered
  // would swallow the next one, so a reader has exactly one frame to notice.
  for (const int32_t spec : kPsxCardEventSpecs) {
    psxUnDeliverEvent(static_cast<int32_t>(kPsxCardEventClass), spec);
  }

  if (g_inFlight != 0) {
    watchdog();
  } else {
    schedule();
  }
}

// -- XFER-1, XFER-2: the transfer node ------------------------------------------------

PsxExcNode* psxCardXferNode() { return &g_xferNode; }
int32_t psxCardReportSuppressed() { return g_reportSuppressed; }
void psxSetCardReportSuppressed(int32_t value) { g_reportSuppressed = value; }
int32_t psxCardConnectorBit() { return g_connectorBit; }

int32_t psxCardXferVerifier() {
  // XFER-1a: bit 7, the controller port's.
  if ((psxCardIrqMask() & kPsxCardIrqPort) == 0) {
    return 0;
  }
  if ((psxCardIrqStat() & kPsxCardIrqPort) == 0) {
    return 0;
  }
  // XFER-1b: unreachable here, and kept so group 2c has somewhere to put the fast path.
  return (g_fastPathHandled & 1) != 0 ? 0 : 1;
}

void psxCardXferHandler(int32_t) {
  // XFER-2b: or-ed in, not assigned. 0x2000 is the second connector.
  g_connectorBit = g_servicedChannel != 0 ? 0x2000 : 0;
  psxCardWritePortControl(static_cast<uint16_t>(psxCardReadPortControl() |
                                                g_connectorBit | 0x12));
  // XFER-2a: before the machine runs, so its first call is step 1.
  g_step += 1;

  const int32_t result = runStep(g_channels[g_servicedChannel].machine);

  if (result == kPsxCardStepMore) {
    // XFER-3: the port will interrupt again when the next byte has moved.
    psxCardAcknowledgeIrq(kPsxCardIrqPort);
    psxCardIrqUnmask(kPsxCardIrqPort);
    return;
  }

  if (result == kPsxCardStepDone) {
    // XFER-4.
    g_requestScalar = 0;
    psxCardWritePortControl(0);
    g_inFlight = 0;
    g_step = 0;
    releasePort();
    // XFER-5a: success reports after releasing the port; failure reports before.
    finish(kPsxCardPresent, 0x0004);
    return;
  }

  // XFER-5.
  psxCardWritePortControl(0);
  g_inFlight = 0;
  finish(kPsxCardPresent | kPsxCardTransferFailed, 0x8000);
  g_step = 0;
  g_reportSuppressed = 0;
  releasePort();
}

// -- CARD-6, CARD-7, CARD-8: the lifecycle --------------------------------------------

void psxInitCard(int32_t pad) {
  // CARD-6a as answered by SCHED-1: the node's two halves exist now, which is what
  // makes psxStartCard safe to call (CARD-7c).
  g_node.next = nullptr;
  g_node.handler = psxCardHandler;
  g_node.verifier = psxCardVerifier;
  // XFER-1: the second node, which the scheduler registers per transfer.
  g_xferNode.next = nullptr;
  g_xferNode.handler = psxCardXferHandler;
  g_xferNode.verifier = psxCardXferVerifier;

  g_servicedChannel = 0;
  for (auto& channel : g_channels) {
    // CARD-2: usable, not "a card is inserted". Nothing has been talked to yet.
    channel.state = kPsxCardPresent;
  }
  g_step = 0;
  g_reportChannel = 0;
  g_requestScalar = 0;
  g_inFlight = 0;
  g_reportSuppressed = 0;
  g_fastPathHandled = 0;
  // CARD-6b: the reference also patches four instructions over its own exception entry
  // and calls flushCache. Not reproduced -- our exception entry is our own code at our
  // own offsets, so there is nothing to patch that would mean the same thing. Group 2
  // gets a structural hook instead.
  g_initFlag = 1;
  g_pad = pad;
}

int32_t psxStartCard() {
  // CARD-7d: first, and outside the critical section, as the reference has it.
  startPort();
  psxCardEnterCriticalSection();
  // CARD-7: dequeue first, so a second call replaces rather than doubles.
  psxSysDeqIntRP(2, &g_node);
  psxSysEnqIntRP(2, &g_node);
  psxCardUnmaskVblank();
  psxChangeClearPad(1);
  // CARD-7a: RCNT-1's zero case, used here for the first time anywhere -- the timer node
  // must stop acknowledging VBLANK so this driver's node can. Spec 3 is VBLANK (IRQ-3).
  psxChangeClearRCnt(3, 0);
  g_running = 1;
  psxCardExitCriticalSection();
  return 1;
}

int32_t psxStopCard() {
  psxCardEnterCriticalSection();
  psxChangeClearRCnt(3, 1);
  psxSysDeqIntRP(2, &g_node);
  g_running = 0;
  psxCardExitCriticalSection();
  // CARD-7b: and that is all. VBLANK stays unmasked, ChangeClearPad is not undone, and
  // the controller port is not stopped. StopRCnt is asymmetric the same way (RCNT-7).
  return 1;
}

void psxNewCard() { g_newCard = 1; }

int32_t psxChangeClearPad(int32_t value) {
  const int32_t previous = g_padClear;
  g_padClear = value;
  return previous;
}


// C0(1Ah), C0(1Dh). DIR-10: re-read inside the lookup's loop, so changing the mode from
// a callback changes what the rest of a scan matches.
int32_t psxSetCardFindMode(int32_t mode) {
  const int32_t previous = g_findMode;
  g_findMode = mode;
  return previous;
}

int32_t psxCardFindMode() { return g_findMode; }

}  // extern "C"
