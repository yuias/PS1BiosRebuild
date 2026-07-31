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
};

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

// The state block, for tests and for group 2.
PsxCardChannel* psxCardChannel(int32_t chan);
int32_t psxCardStep();
void psxSetCardStep(int32_t step);
int32_t psxCardServicedChannel();
int32_t psxCardRunning();
int32_t psxCardNewCardFlag();
int32_t psxCardPadFlag();
// CARD-6a: allocated here; its handler and verifier are group 2's.
PsxExcNode* psxCardNode();

// -- Per-configuration ------------------------------------------------------------------
//
// CARD-9. I_MASK, and the three things that are a syscall or a C0 call on the target.

void psxCardUnmaskVblank();
void psxCardEnterCriticalSection();
void psxCardExitCriticalSection();

}  // extern "C"
