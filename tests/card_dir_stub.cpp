// Host-side substitutes for the directory layer's target-only calls (DIR-13).

#include "card_dir_stub.hpp"

#include <psx/card.hpp>
#include <psx/card_dir.hpp>

uint8_t g_fakeCard[2][kFakeCardFrames][kFakeCardFrameBytes];
FakeCardFault g_fakeCardReadFault = kFakeCardOk;
FakeCardFault g_fakeCardWriteFault = kFakeCardOk;
int32_t g_fakeCardReads = 0;
int32_t g_fakeCardWrites = 0;
int32_t g_fakeCardInfos = 0;
bool g_fakeCardInfoRefuse = false;
int32_t g_fakeCardWriteTrace[kMaxFakeCardTrace];
int32_t g_fakeCardWriteTraceCount = 0;
int32_t g_fakeCardDelivers = 0;
int32_t g_fakeCardUndelivers = 0;
int32_t g_fakeCardLastDeliverSpec = 0;
int32_t g_fakeCardBadSector = -1;

bool g_fakeCardDefer = false;

namespace {

int32_t g_lastPort = 0;
// -1 when no interrupt is outstanding.
int32_t g_pendingOutcome = -1;

int32_t outcomeOf(FakeCardFault fault, int32_t sector) {
  if (fault == kFakeCardBadFrame && sector != g_fakeCardBadSector) {
    return kPsxCardOutcomeDone;
  }
  switch (fault) {
    case kFakeCardFail: return kPsxCardOutcomeFailed;
    case kFakeCardNewCard: return kPsxCardOutcomeNewCard;
    case kFakeCardBadFrame: return kPsxCardOutcomeFifth;
    default: return kPsxCardOutcomeDone;
  }
}

void deliver(int32_t outcome) {
  switch (outcome) {
    case kPsxCardOutcomeFailed: psxCardCallbackFailed(); return;
    case kPsxCardOutcomeNewCard: psxCardCallbackNewCard(); return;
    case kPsxCardOutcomeFifth: psxCardCallbackFifth(); return;
    default: psxCardCallbackDone(); return;
  }
}

void report(FakeCardFault fault, int32_t sector) {
  const int32_t outcome = outcomeOf(fault, sector);
  if (g_fakeCardDefer) {
    g_pendingOutcome = outcome;
    return;
  }
  deliver(outcome);
}

}  // namespace

int32_t runFakeCard() {
  if (g_pendingOutcome < 0) {
    return 0;
  }
  const int32_t outcome = g_pendingOutcome;
  g_pendingOutcome = -1;
  deliver(outcome);
  return 1;
}

void resetFakeCard() {
  for (int32_t chan = 0; chan < 2; ++chan) {
    for (int32_t frame = 0; frame < kFakeCardFrames; ++frame) {
      for (int32_t i = 0; i < kFakeCardFrameBytes; ++i) {
        g_fakeCard[chan][frame][i] = 0;
      }
    }
  }
  g_fakeCardReadFault = kFakeCardOk;
  g_fakeCardWriteFault = kFakeCardOk;
  g_fakeCardReads = 0;
  g_fakeCardWrites = 0;
  g_fakeCardInfos = 0;
  g_fakeCardInfoRefuse = false;
  g_fakeCardWriteTraceCount = 0;
  g_fakeCardDelivers = 0;
  g_fakeCardUndelivers = 0;
  g_fakeCardLastDeliverSpec = 0;
  g_fakeCardBadSector = -1;
  g_lastPort = 0;
  g_fakeCardDefer = false;
  g_pendingOutcome = -1;
}

void stampFakeFrame(int32_t chan, int32_t frame) {
  psxCardStampFrame(g_fakeCard[chan][frame]);
}

void formatFakeCard(int32_t chan) {
  g_fakeCard[chan][0][0] = 'M';
  g_fakeCard[chan][0][1] = 'C';
  for (int32_t frame = 0; frame < kFakeCardFrames; ++frame) {
    if (frame >= 1 && frame <= 15) {
      // DIR-1: an empty directory is fifteen free entries, not fifteen zeroed ones.
      g_fakeCard[chan][frame][0] = 0xA0;
      g_fakeCard[chan][frame][8] = 0xFF;
      g_fakeCard[chan][frame][9] = 0xFF;
    }
    if (frame >= 0x10 && frame <= 0x23) {
      for (int32_t i = 0; i < 4; ++i) {
        g_fakeCard[chan][frame][i] = 0xFF;
      }
    }
    stampFakeFrame(chan, frame);
  }
}

extern "C" {

int32_t psxRomCardRead(int32_t port, int32_t sector, void* buffer) {
  g_lastPort = port;
  ++g_fakeCardReads;
  if (g_fakeCardReadFault == kFakeCardRefuse) {
    return 0;
  }
  const int32_t chan = port / 16;
  auto* out = static_cast<uint8_t*>(buffer);
  if (sector >= 0 && sector < kFakeCardFrames) {
    for (int32_t i = 0; i < kFakeCardFrameBytes; ++i) {
      out[i] = g_fakeCard[chan][sector][i];
    }
  }
  report(g_fakeCardReadFault, sector);
  return 1;
}

int32_t psxRomCardWrite(int32_t port, int32_t sector, void* buffer) {
  g_lastPort = port;
  ++g_fakeCardWrites;
  if (g_fakeCardWriteTraceCount < kMaxFakeCardTrace) {
    g_fakeCardWriteTrace[g_fakeCardWriteTraceCount] = sector;
  }
  ++g_fakeCardWriteTraceCount;
  if (g_fakeCardWriteFault == kFakeCardRefuse) {
    return 0;
  }
  const int32_t chan = port / 16;
  const auto* in = static_cast<const uint8_t*>(buffer);
  if (sector >= 0 && sector < kFakeCardFrames) {
    for (int32_t i = 0; i < kFakeCardFrameBytes; ++i) {
      g_fakeCard[chan][sector][i] = in[i];
    }
  }
  report(g_fakeCardWriteFault, sector);
  return 1;
}

int32_t psxRomCardInfo(int32_t port) {
  g_lastPort = port;
  ++g_fakeCardInfos;
  if (g_fakeCardInfoRefuse) {
    return 0;
  }
  // An info request has no fault of its own: the card is either there or the transport
  // refuses. AOP-4's handshake is the one caller that needs it deferred.
  report(kFakeCardOk, -1);
  return 1;
}

void psxRomNewCard() {}

int32_t psxRomCardPort() { return g_lastPort; }

void psxRomDeliverEvent(int32_t, int32_t spec) {
  ++g_fakeCardDelivers;
  g_fakeCardLastDeliverSpec = spec;
}

void psxRomUnDeliverEvent(int32_t, int32_t) { ++g_fakeCardUndelivers; }

// The two C-functions really are the ones in src/lib/card.cpp; only the vector is gone.
int32_t psxRomSetCardFindMode(int32_t mode) { return psxSetCardFindMode(mode); }
int32_t psxRomCardFindMode() { return psxCardFindMode(); }

// DIR-13: the A0 crossing. Substituted by the direct calls it would have made.
void psxInvokeCardCallback(int32_t outcome) {
  switch (outcome) {
    case kPsxCardOutcomeDone: psxCardCallbackDone(); return;
    case kPsxCardOutcomeFailed: psxCardCallbackFailed(); return;
    case kPsxCardOutcomeTimeout: psxCardCallbackTimeout(); return;
    case kPsxCardOutcomeNewCard: psxCardCallbackNewCard(); return;
    case kPsxCardOutcomeFifth: psxCardCallbackFifth(); return;
    default: return;
  }
}

}  // extern "C"
