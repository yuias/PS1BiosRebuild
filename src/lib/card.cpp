// The card request queue and lifecycle.
//
// Implements docs/spec/29-card-request-queue.md.
//
// B-functions, so kernel-resident -- no PSX_ROM_UNIT. Portable apart from what
// src/kernel/card_shim.cpp holds (CARD-9): I_MASK, and the two critical-section
// syscalls.

#include <psx/card.hpp>

#include <psx/event.hpp>
#include <psx/rcnt.hpp>

namespace {

PsxCardChannel g_channels[kPsxCardChannels];
PsxExcNode g_node;

// The transport's, cleared here and read there (CARD-6a).
int32_t g_step;
int32_t g_servicedChannel;
int32_t g_reportChannel;
int32_t g_requestScalar;

int32_t g_running;
int32_t g_inFlight;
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

// SCHED-3: alternate every frame, then look at that one channel only.
void schedule() {
  g_servicedChannel = 1 - g_servicedChannel;
  PsxCardChannel& channel = g_channels[g_servicedChannel];
  // CARD-3a from the other side: Present means "no request pending".
  if ((channel.state & kPsxCardPresent) != 0) {
    return;
  }
  // SCHED-3b: registering the SIO node, preparing the context and kicking the port are
  // group 2b. Inert rather than dangerous -- nothing sets the in-flight flag, so the
  // watchdog never fires either and the request just stays queued.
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
  // SCHED-4c: A0(A9h) goes here, and is deferred -- unread, so the slot stays on the
  // stub as A0(B2h) did before docs/analysis/31.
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

// -- CARD-6, CARD-7, CARD-8: the lifecycle --------------------------------------------

void psxInitCard(int32_t pad) {
  // CARD-6a as answered by SCHED-1: the node's two halves exist now, which is what
  // makes psxStartCard safe to call (CARD-7c).
  g_node.next = nullptr;
  g_node.handler = psxCardHandler;
  g_node.verifier = psxCardVerifier;

  g_servicedChannel = 0;
  for (auto& channel : g_channels) {
    // CARD-2: usable, not "a card is inserted". Nothing has been talked to yet.
    channel.state = kPsxCardPresent;
  }
  g_step = 0;
  g_reportChannel = 0;
  g_requestScalar = 0;
  g_inFlight = 0;
  // CARD-6b: the reference also patches four instructions over its own exception entry
  // and calls flushCache. Not reproduced -- our exception entry is our own code at our
  // own offsets, so there is nothing to patch that would mean the same thing. Group 2
  // gets a structural hook instead.
  g_initFlag = 1;
  g_pad = pad;
}

int32_t psxStartCard() {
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

}  // extern "C"
