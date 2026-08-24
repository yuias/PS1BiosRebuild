// A fake drive for the CD-ROM's file system. See cdrom_fs_stub.hpp.

#include "cdrom_fs_stub.hpp"

#include <psx/cdrom.hpp>
#include <psx/cdrom_cmd.hpp>

namespace {

const uint8_t* g_image;
int32_t g_imageSectors;

int32_t g_shellOpen;
int32_t g_statusBusy;

int32_t g_fault;
int32_t g_faultsLeft;

int32_t g_seekLba;
int32_t g_lastLba;
int32_t g_lastCount;
int32_t g_seeks;
int32_t g_reads;

int32_t g_systemErrors;
int32_t g_lastSystemError;

int32_t g_idAnswer;
int32_t g_idAnswersLeft;  // negative means "for ever"
int32_t g_ids;
int32_t g_inits;

// Marked events, by the file system's own index. CDC-9: issuing a command undelivers
// every one of them first.
int32_t g_marked[kPsxCdEventCount];
int32_t g_openEvents;

int32_t fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

void undeliverAll() {
  for (int32_t i = 0; i < kPsxCdEventCount; ++i) {
    g_marked[i] = 0;
  }
}

// A fault fires once per command and then decrements, so a test can fail the first
// attempt and let the retry through.
int32_t takeFault(int32_t which) {
  if (g_faultsLeft > 0 && g_fault == which) {
    --g_faultsLeft;
    return 1;
  }
  return 0;
}

}  // namespace

void psxTestCdSetImage(const uint8_t* image, int32_t sectors) {
  g_image = image;
  g_imageSectors = sectors;
}

void psxTestCdSetShellOpen(int32_t open) { g_shellOpen = open; }

void psxTestCdSetIdAnswer(int32_t answer) {
  g_idAnswer = answer;
  g_idAnswersLeft = -1;
}

void psxTestCdSetIdAnswers(int32_t answer, int32_t count) {
  g_idAnswer = answer;
  g_idAnswersLeft = count;
}

void psxTestCdSetStatusBusy(int32_t refusals) { g_statusBusy = refusals; }

void psxTestCdSetFault(int32_t fault, int32_t count) {
  g_fault = fault;
  g_faultsLeft = count;
}

void psxTestCdReset() {
  g_image = nullptr;
  g_imageSectors = 0;
  g_shellOpen = 0;
  g_statusBusy = 0;
  g_fault = kPsxTestCdNoFault;
  g_faultsLeft = 0;
  g_seekLba = 0;
  g_lastLba = -1;
  g_lastCount = 0;
  g_seeks = 0;
  g_reads = 0;
  g_systemErrors = 0;
  g_lastSystemError = 0;
  g_openEvents = 0;
  g_idAnswer = kPsxTestCdIdDisc;
  g_idAnswersLeft = -1;
  g_ids = 0;
  g_inits = 0;
  undeliverAll();
  psxCdFsResetState();
}

int32_t psxTestCdLastLba() { return g_lastLba; }
int32_t psxTestCdLastCount() { return g_lastCount; }
int32_t psxTestCdSeekCount() { return g_seeks; }
int32_t psxTestCdReadCount() { return g_reads; }
int32_t psxTestCdSystemErrors() { return g_systemErrors; }
int32_t psxTestCdLastSystemError() { return g_lastSystemError; }
int32_t psxTestCdOpenEvents() { return g_openEvents; }
int32_t psxTestCdIdCount() { return g_ids; }
int32_t psxTestCdInitCount() { return g_inits; }

extern "C" {

int32_t psxRomCdAsyncSeek(const uint8_t* msf) {
  if (takeFault(kPsxTestCdRefuseSeek) != 0) {
    return 0;
  }
  undeliverAll();
  ++g_seeks;

  // CDF-5a's round trip, backwards. If the BCD packing is wrong this lands on the wrong
  // sector and every format check downstream fails.
  const int32_t minutes = fromBcd(msf[0]);
  const int32_t seconds = fromBcd(msf[1]);
  const int32_t frames = fromBcd(msf[2]);
  g_seekLba = (minutes * 60 + seconds) * 75 + frames - kPsxCdLbaOffset;

  g_marked[takeFault(kPsxTestCdSeekError) != 0 ? kPsxCdEventError : kPsxCdEventDone] = 1;
  return 1;
}

int32_t psxRomCdAsyncRead(int32_t count, void* dest, int32_t mode) {
  static_cast<void>(mode);
  if (takeFault(kPsxTestCdRefuseRead) != 0) {
    return 0;
  }
  undeliverAll();
  ++g_reads;
  g_lastLba = g_seekLba;
  g_lastCount = count;

  if (takeFault(kPsxTestCdReadError) != 0) {
    g_marked[kPsxCdEventError] = 1;
    return 1;
  }
  if (takeFault(kPsxTestCdReadDataEnd) != 0) {
    g_marked[kPsxCdEventDataEnd] = 1;
    return 1;
  }
  if (g_image == nullptr || g_seekLba < 0 || g_seekLba + count > g_imageSectors) {
    g_marked[kPsxCdEventError] = 1;
    return 1;
  }

  uint8_t* out = static_cast<uint8_t*>(dest);
  const uint8_t* in = g_image + g_seekLba * kPsxCdSectorBytes;
  for (int32_t i = 0; i < count * kPsxCdSectorBytes; ++i) {
    out[i] = in[i];
  }
  g_marked[kPsxCdEventDone] = 1;
  return 1;
}

int32_t psxRomCdAsyncGetStatus(uint8_t* status) {
  if (g_statusBusy > 0) {
    --g_statusBusy;
    return 0;
  }
  undeliverAll();
  *status = static_cast<uint8_t>(g_shellOpen != 0 ? 0x10 : 0x02);
  g_marked[kPsxCdEventDone] = 1;
  return 1;
}

int32_t psxRomCdInitDriver() {
  ++g_inits;
  // CDC-4: the real one rewrites the token whatever it held, so a re-arm after silence
  // clears the outstanding command. Undelivering here is that, seen from outside.
  undeliverAll();
  return 1;
}

// SHELL-5: the shell's own issuer, faked at the same seam as the five above.
int32_t psxRomCdAsyncGetId(uint8_t* dest, uint8_t* err_dest) {
  ++g_ids;
  int32_t answer = g_idAnswer;
  if (g_idAnswersLeft == 0) {
    answer = kPsxTestCdIdDisc;
  } else if (g_idAnswersLeft > 0) {
    --g_idAnswersLeft;
  }
  g_idAnswer = answer;
  if (g_idAnswer == kPsxTestCdIdRefuse) {
    return 0;
  }
  undeliverAll();
  if (g_idAnswer == kPsxTestCdIdSilent) {
    return 1;  // issued, and nothing will ever answer it
  }
  if (g_idAnswer == kPsxTestCdIdDisc) {
    dest[0] = 0x02;
    dest[1] = 0x00;
    dest[2] = 0x20;
    dest[3] = 0x00;
    g_marked[kPsxCdEventDone] = 1;
    return 1;
  }
  err_dest[0] = 0x08;
  err_dest[1] = 0x40;
  g_marked[kPsxCdEventError] = 1;
  return 1;
}

void psxRomCdFsEnqueueIntr() {}
void psxRomCdFsDequeueIntr() {}

int32_t psxRomCdFsOpenEvent(int32_t class_, int32_t spec) {
  static_cast<void>(class_);
  ++g_openEvents;
  // The handle is the file system's own index, which is what makes TestEvent below a
  // lookup rather than a search.
  switch (spec) {
    case kPsxCdSpecComplete:
      return kPsxCdEventComplete;
    case kPsxCdSpecDone:
      return kPsxCdEventDone;
    case kPsxCdSpecDataReady:
      return kPsxCdEventDataReady;
    case kPsxCdSpecDataEnd:
      return kPsxCdEventDataEnd;
    default:
      return kPsxCdEventError;
  }
}

void psxRomCdFsEnableEvent(int32_t handle) { static_cast<void>(handle); }

void psxRomCdFsCloseEvent(int32_t handle) {
  static_cast<void>(handle);
  --g_openEvents;
}

int32_t psxRomCdFsTestEvent(int32_t handle) {
  return (handle >= 0 && handle < kPsxCdEventCount && g_marked[handle] != 0) ? 1 : 0;
}

void psxRomCdFsSystemError(int32_t letter, int32_t code) {
  static_cast<void>(letter);
  ++g_systemErrors;
  g_lastSystemError = code;
}

// CDF-19a: there is no cache to bypass on a host.
void* psxRomUncachedAlias(void* address) { return address; }

// CDF-16's two syscalls. cdrom_stub.cpp defines the same pair for group 2's tests; this
// binary links one stub or the other, never both.
void psxRomEnterCriticalSection() {}
void psxRomExitCriticalSection() {}

}  // extern "C"
