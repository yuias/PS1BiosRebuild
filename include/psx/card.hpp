#pragma once

// The card request queue and lifecycle: B0(4Ah)-B0(50h), B0(58h), B0(5Bh)-B0(5Dh).
//
// Implements docs/spec/29-card-request-queue.md, which is group 1 of the four
// docs/analysis/32-memory-card-survey.md names.
//
// Nothing here touches the controller port. A request validates its arguments, records
// them and sets a pending bit; the transport that acts on it is group 2.
//
// Three things catch callers out:
//
//   * A request returns 1 when it is ACCEPTED, not when it is done (CARD-4a).
//   * There is one request per channel and no queue: a second one on a busy channel is
//     refused outright (CARD-3b).
//   * Nothing may call psxStartCard yet. It unmasks VBLANK and takes the acknowledge
//     away from the timer node, and until group 2's node acknowledges it the first frame
//     interrupt is never cleared (CARD-7c).

#include <psx/exception_chain.hpp>

#include <stdint.h>

extern "C" {

// CARD-2: both are marked usable by InitCard, without asking the hardware.
inline constexpr int32_t kPsxCardChannels = 2;
// CARD-3: `port >> 4` is the channel and `port & 0xF` the card within it, so this is the
// unit number of channel 1's first card.
inline constexpr int32_t kPsxCardChannelStride = 16;

// CARD-4b: inclusive, so sector 0x400 is accepted -- one past the last sector of a card
// of kPsxCardSectors. Reproduced.
inline constexpr int32_t kPsxCardSectorLimit = 0x400;
inline constexpr int32_t kPsxCardSectorBytes = 0x80;

// CARD-3a: the state byte. Assigned, never or-ed, so a pending request clears Present.
enum PsxCardStateBit : uint8_t {
  kPsxCardPresent = 0x01,
  kPsxCardReadPending = 0x02,
  kPsxCardWritePending = 0x04,
  kPsxCardInfoPending = 0x08,
  // SCHED-4b: a fifth value, and only the watchdog produces it. A timed-out channel goes
  // back to Present | Error, so it is usable again and flagged.
  kPsxCardError = 0x10,
  // XFER-7a: the other cause of death -- the transfer itself failed rather than timing
  // out. Both leave Present set, so the channel is usable either way.
  kPsxCardTransferFailed = 0x20,
};

// SCHED-2a. Four of the five specs are group 2b's; only the timeout is delivered here.
inline constexpr uint32_t kPsxCardEventClass = 0xF0000011;
inline constexpr int32_t kPsxCardEventSpecs[] = {0x0004, 0x0100, 0x0200, 0x2000, 0x8000};
inline constexpr int32_t kPsxCardEventTimeout = 0x0100;
// XFER-4: the transfer finished and the data is in the caller's buffer.
inline constexpr int32_t kPsxCardEventDone = 0x0004;

// CARD-3c: the reference stores the state machine's address. Ours stores which one,
// because the three machines are group 2. Driver-private either way.
enum PsxCardMachine : int32_t {
  kPsxCardMachineNone = 0,
  kPsxCardMachineRead,
  kPsxCardMachineWrite,
  kPsxCardMachineInfo,
};

// CARD-3. Driver-private: written here, read by the transport, and by nothing outside
// the subsystem -- so `buffer` is a native pointer, as PsxConsoleRing's ends are
// (RING-2a).
struct PsxCardChannel {
  int32_t port;
  int32_t sector;
  void* buffer;
  PsxCardMachine machine;
  uint8_t state;
  // PROTO-3a, PROTO-4a: the running checksum, seeded from the sector and xored with
  // every payload byte. A separate per-channel array in the reference.
  uint32_t checksum;
  // PROTO-3: the data index step 10 clears and step 11 sends, reused here as the
  // payload cursor -- the reference's fast path keeps its own counter instead.
  uint8_t index;
  // PROTO-4c: the status byte the write machine's step 3 saves and its last step judges,
  // on a different bit.
  uint8_t saved_status;
};

// B0(4Ah). Marks both channels usable and clears the transport's state.
void psxInitCard(int32_t pad);

// B0(4Bh), B0(4Ch). CARD-7c: nothing may call psxStartCard until group 2 exists.
int32_t psxStartCard();
int32_t psxStopCard();

// B0(4Dh), B0(4Eh), B0(4Fh). Queue one request. 1 means accepted (CARD-4a); 0 means the
// channel does not exist, is busy, or the sector is out of range.
int32_t psxCardInfo(int32_t port);
int32_t psxCardWrite(int32_t port, int32_t sector, void* buffer);
int32_t psxCardRead(int32_t port, int32_t sector, void* buffer);

// B0(50h).
void psxNewCard();

// B0(58h). CARD-5a: reports on a channel this group never selects, so channel 0 until
// group 2 changes it.
int32_t psxCardPort();

// B0(5Bh). A pad function, here only because psxStartCard calls it (CARD-1).
int32_t psxChangeClearPad(int32_t value);

// B0(5Ch), B0(5Dh). The same byte, without and with a spin (CARD-5b).
int32_t psxCardState(int32_t chan);
int32_t psxCardWait(int32_t chan);

// SCHED-1: the node's two halves. Registered by psxStartCard, which fills them in
// through psxInitCard.
int32_t psxCardVerifier();
void psxCardHandler(int32_t);

// XFER-1: the transfer node's two halves, on chain priority 1. Registered by the
// scheduler for the duration of one transfer.
int32_t psxCardXferVerifier();
void psxCardXferHandler(int32_t);
PsxExcNode* psxCardXferNode();

// XFER-2c: what a machine answers. Group 2c supplies the machines; until then every
// request's machine is absent, which answers Stop and completes the pipeline as a
// failure.
enum PsxCardStepResult : int32_t {
  kPsxCardStepMore = 0,
  kPsxCardStepDone = 1,
  kPsxCardStepStop = -1,
};

// XFER-6: set by a machine that has already delivered an event of its own, so the driver
// does not overwrite it with a completion report.
int32_t psxCardReportSuppressed();
void psxSetCardReportSuppressed(int32_t value);

// XFER-2: the connector bit for the step in progress, which a machine reads rather than
// working out which channel it is on.
int32_t psxCardConnectorBit();

// C0(1Ah), C0(1Dh). DIR-10: which entries the directory lookup matches -- live heads
// when zero, deleted ones otherwise. Kernel-resident because C0 entry points are.
int32_t psxSetCardFindMode(int32_t mode);
int32_t psxCardFindMode();

// SCHED-2: what the handler runs while the card is started. Exposed so a test can drive
// a frame without an interrupt.
void psxCardTick();

// SCHED-4: set by group 2b when it starts a transfer, and the only thing that makes the
// watchdog fire. Nothing sets it yet (SCHED-3b).
int32_t psxCardInFlight();
void psxSetCardInFlight(int32_t value);

// The state block, for tests and for group 2.
PsxCardChannel* psxCardChannel(int32_t chan);
int32_t psxCardStep();
void psxSetCardStep(int32_t step);
int32_t psxCardServicedChannel();
int32_t psxCardRunning();
int32_t psxCardNewCardFlag();
int32_t psxCardPadFlag();
// SCHED-1c: B0(5Bh)'s variable, read by the handler.
int32_t psxCardPadClearFlag();
// CARD-6a: allocated here; its handler and verifier are group 2's.
PsxExcNode* psxCardNode();

// -- Per-configuration ------------------------------------------------------------------
//
// CARD-9. I_MASK, and the three things that are a syscall or a C0 call on the target.

void psxCardUnmaskVblank();
void psxCardEnterCriticalSection();
void psxCardExitCriticalSection();

// PROTO-10: the port's data and status registers.
uint8_t psxCardReadPortData();
void psxCardWritePortData(uint8_t value);
uint16_t psxCardReadPortStatus();

// SCHED-5: the interrupt controller and the controller port.
uint32_t psxCardIrqStat();
uint32_t psxCardIrqMask();
// I_STAT = ~bit, which clears that source and preserves every other (IRQ-6).
void psxCardAcknowledgeIrq(uint32_t bit);
void psxCardMaskIrq(uint32_t bit);
void psxCardIrqUnmask(uint32_t bit);
void psxCardWritePortControl(uint16_t value);
void psxCardWritePortBaud(uint16_t value);
void psxCardWritePortMode(uint16_t value);
// XFER-2b: read-modify-write, so the accessor has to read as well.
uint16_t psxCardReadPortControl();

// PROTO-6: the status byte's two bits, and the specs they report.
inline constexpr uint8_t kPsxCardStatusFault = 0x04;
inline constexpr uint8_t kPsxCardStatusNew = 0x08;
inline constexpr int32_t kPsxCardEventNewCard = 0x2000;
inline constexpr int32_t kPsxCardEventFault = 0x8000;
// PROTO-9: delivered by the write machine, and undelivered by nothing.
inline constexpr int32_t kPsxCardEventWriteFault = 0x8001;

// SCHED-1a, SCHED-4: the two I_STAT bits this group touches. Bit 7 is the
// controller/memory-card line, which is the transport's, not the serial port's.
inline constexpr uint32_t kPsxCardIrqVblank = 0x01;
inline constexpr uint32_t kPsxCardIrqPort = 0x80;

}  // extern "C"
