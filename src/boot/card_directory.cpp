// The memory card's directory, and the "bu" device that carries it.
//
// Implements docs/spec/33-card-directory.md.
//
// SYS-11a: ROM-resident, and it has to be. A0(97h) registers the device and every entry
// point in its descriptor is an A-function in the reference, so all of it belongs in one
// region -- a `jal` between two halves of this file could not cross a boundary.
//
// The transport it drives is a B-function, so every call into it goes through the B0
// vector (DIR-13, and SYS-11b's reason). Those are the psxRom* names below.

#include <psx/card_dir.hpp>

#include <psx/card.hpp>
#include <psx/console.hpp>  // psxDeviceTextAddr, psxDeviceOpAddr, psxRomAddDevice
#include <psx/mem.hpp>
#include <psx/rom_section.hpp>
#include <psx/string.hpp>

PSX_ROM_UNIT

namespace {

// DIR-1, DIR-2: one directory cache and one broken-sector cache per channel, plus one
// frame buffer. The reference puts all three in fixed kernel RAM; nothing outside the
// driver names them, so ours are statics (DIR-1's note).
PsxCardDirEntry g_directory[kPsxCardChannels][kPsxCardDirEntries];
uint32_t g_broken[kPsxCardChannels][kPsxCardBrokenEntries];
uint8_t g_frame[kPsxCardChannels][kPsxCardSectorBytes];

// DIR-4: one flag per outcome, set by the slot and consumed by a wait.
volatile int32_t g_flags[kPsxCardOutcomeCount];

// DIR-4e: the operation code the asynchronous A0-level API left running, 0 when idle.
// open and close refuse a channel that has one (DIR-9, DIR-11).
int32_t g_operation[kPsxCardChannels];

// FIO-7: the asynchronous request in flight, one frame at a time.
int32_t g_asyncFrame[kPsxCardChannels];
int32_t g_asyncRemaining[kPsxCardChannels];
uint8_t* g_asyncBuffer[kPsxCardChannels];
PsxFileControlBlock* g_asyncFile[kPsxCardChannels];
// FIO-6b: the outcome the last failed frame reported, negated into the caller's result.
int32_t g_lastError[kPsxCardChannels];

// AOP-5: A0(ACh)'s two words -- which of the three steps is running, and how far into it.
int32_t g_loadStep[kPsxCardChannels];
int32_t g_loadIndex[kPsxCardChannels];
// AOP-3: the slot a reallocation has claimed, and the sector it will name it after.
int32_t g_spareSlot[kPsxCardChannels];
int32_t g_spareSector[kPsxCardChannels];
// AOP-4: the sector the last asynchronous write was sent to. The reference keeps it as a
// halfword and nothing reads it back; stored because the store itself is the behaviour.
uint16_t g_lastWriteSector[kPsxCardChannels];

// AOP-1: defined below, and reached from the outcome slots defined above them.
void cardCompleteOperation(int32_t chan, int32_t port);
void cardReallocateAsync(int32_t chan, int32_t port);

// DIR-5c. The find mode is not here: C0(1Ah) and C0(1Dh) are C-functions, so they live
// in the relocated kernel and this reaches them through the vector (DIR-10).
int32_t g_autoFormat;
// DIR-10: written on every successful lookup and read by nothing so far.
int32_t g_lastFound;

int32_t channelOf(int32_t unit) {
  // The reference's arithmetic shift, which rounds toward zero. Units are never negative
  // in practice; written this way so a negative one lands where the reference puts it.
  return unit / 16;
}

PsxCardDirEntry* directoryOf(int32_t unit) { return g_directory[channelOf(unit)]; }

uint8_t* frameOf(int32_t unit) { return g_frame[channelOf(unit)]; }

// DIR-1: a freed entry, as every success path writes it. Not a bzero -- DIR-5b is the
// one place that zeroes instead, and the difference is observable.
void freeEntry(PsxCardDirEntry* entry) {
  entry->state = kPsxCardEntryFree;
  entry->size = 0;
  entry->next = kPsxCardChainEnd;
}

// DIR-5b, DIR-6: the failure path. Zeroes the entries rather than freeing them, so their
// state is 0 and `state & 0xF0` is not kPsxCardEntryFree -- which is why a create on an
// invalidated cache reports kPsxCardErrorNoSpace. Reproduced.
void invalidate(int32_t unit) {
  const int32_t chan = channelOf(unit);
  psxBzero(g_directory[chan], kPsxCardDirEntries * kPsxCardDirEntryBytes);
  for (int32_t i = 0; i < kPsxCardBrokenEntries; ++i) {
    g_broken[chan][i] = 0xFFFFFFFFu;
  }
}

// DIR-1b: how many blocks follow a file's head.
//
// DAPI-11: the reference truncates, and the four sites that need this all emit the same
// signed shift. It rounded up here, which agrees for every size the create path can build
// (DIR-9a makes them whole blocks) and disagrees for any other size a card holds.
int32_t continuationBlocks(uint32_t size) {
  return static_cast<int32_t>(size) / kPsxCardBlockBytes - 1;
}

// DIR-4e, AOP-1a: the shared completion. Clears all three words of the channel's
// operation state and reports on this layer's own event class -- which is what DIR-4d's
// undeliveries answer.
void finishOperation(int32_t chan, int32_t spec) {
  g_operation[chan] = 0;
  g_loadStep[chan] = 0;
  g_loadIndex[chan] = 0;
  psxRomDeliverEvent(kPsxCardBuEventClass, spec);
}

// AOP-1b: the group's failure exit. FIO-7b named it for one case; every refused request,
// every unknown operation code and every unknown load step ends here.
void failOperation(int32_t chan) {
  g_flags[kPsxCardOutcomeDone] = 0;
  g_flags[kPsxCardOutcomeFailed] = 1;
  finishOperation(chan, 0x8000);
}

// AOP-2: the half of a slot that runs after the flag, for the three that do not dispatch.
// Any of them ends whatever was in flight, whatever it was.
void reportOperation(int32_t spec) {
  const int32_t chan = channelOf(psxRomCardPort());
  if (g_operation[chan] == 0) {
    return;
  }
  finishOperation(chan, spec);
}

}  // namespace

extern "C" {

// -- DIR-3: the frame checksum ---------------------------------------------------------

uint8_t psxCardFrameChecksum(const uint8_t* frame) {
  uint8_t sum = 0;
  for (int32_t i = 0; i < kPsxCardSectorBytes - 1; ++i) {
    sum ^= frame[i];
  }
  return sum;
}

int32_t psxCardVerifyFrame(const uint8_t* frame) {
  return psxCardFrameChecksum(frame) == frame[kPsxCardSectorBytes - 1] ? 1 : 0;
}

void psxCardStampFrame(uint8_t* frame) {
  frame[kPsxCardSectorBytes - 1] = psxCardFrameChecksum(frame);
}

// -- DIR-4: the five outcomes ----------------------------------------------------------

void psxCardResetState() {
  for (int32_t i = 0; i < kPsxCardOutcomeCount; ++i) {
    g_flags[i] = 0;
  }
  // DIR-4d: four of the five, on this layer's class. The fifth spec is delivered by
  // nothing here, exactly as PROTO-9 records for the transport's own 0x0200.
  psxRomUnDeliverEvent(kPsxCardBuEventClass, 0x0004);
  psxRomUnDeliverEvent(kPsxCardBuEventClass, 0x8000);
  psxRomUnDeliverEvent(kPsxCardBuEventClass, 0x2000);
  psxRomUnDeliverEvent(kPsxCardBuEventClass, 0x0100);
}

void psxCardCallbackDone() {
  g_flags[kPsxCardOutcomeDone] = 1;
  // AOP-1: the only slot of the five that dispatches on the operation code.
  const int32_t port = psxRomCardPort();
  cardCompleteOperation(channelOf(port), port);
}

void psxCardCallbackFailed() {
  g_flags[kPsxCardOutcomeFailed] = 1;
  reportOperation(0x8000);
}

void psxCardCallbackTimeout() {
  g_flags[kPsxCardOutcomeTimeout] = 1;
  reportOperation(0x0100);
}

void psxCardCallbackNewCard() {
  g_flags[kPsxCardOutcomeNewCard] = 1;
  reportOperation(0x2000);
}

void psxCardCallbackFifth() {
  g_flags[kPsxCardOutcomeFifth] = 1;
  // AOP-3: not a report. The card refusing a frame during a write starts a reallocation,
  // and only a write -- codes 3, 5 and 6 -- can be in a position to want one.
  const int32_t port = psxRomCardPort();
  cardReallocateAsync(channelOf(port), port);
}

int32_t psxCardWaitOutcome() {
  // DIR-4c: no timeout. SCHED-4b's watchdog is what makes this terminate, and it
  // terminates it through kPsxCardOutcomeTimeout.
  for (;;) {
    for (int32_t i = 0; i < kPsxCardOutcomeCount; ++i) {
      if (g_flags[i] != 0) {
        psxCardResetState();
        return i;
      }
    }
  }
}

int32_t psxCardWaitOk() {
  for (;;) {
    if (g_flags[kPsxCardOutcomeDone] != 0) {
      psxCardResetState();
      return 1;
    }
    for (int32_t i = 1; i < kPsxCardOutcomeCount; ++i) {
      if (g_flags[i] != 0) {
        psxCardResetState();
        return 0;
      }
    }
  }
}

// FIO-7b: the only thing outside the five slots that writes a flag.
void psxSetCardFlag(int32_t outcome, int32_t value) {
  if (outcome >= 0 && outcome < kPsxCardOutcomeCount) {
    g_flags[outcome] = value;
  }
}

int32_t psxCardOperation(int32_t chan) {
  if (chan < 0 || chan >= kPsxCardChannels) {
    return 0;
  }
  return g_operation[chan];
}

// -- DIR-5c, DIR-8c, DIR-10: the small A0 and C0 entry points --------------------------

int32_t psxCardAuto(int32_t flag) {
  const int32_t previous = g_autoFormat;
  g_autoFormat = flag;
  return previous;
}

int32_t psxCardInfoOperation(int32_t unit) {
  const int32_t chan = channelOf(unit);
  g_operation[chan] = 1;
  if (psxRomCardInfo(unit) == 0) {
    g_operation[chan] = 0;
    return 0;
  }
  return 1;
}

// -- DIR-6: the directory load ---------------------------------------------------------

namespace {

// DIR-7. Returns 1 when it destroyed the chain, which the reference stores and then
// discards -- so the return value exists for its readers, not for its caller.
int32_t repairChain(int32_t chan, int32_t index) {
  PsxCardDirEntry* dir = g_directory[chan];
  PsxCardDirEntry* head = &dir[index];

  uint32_t wrong;
  if (head->state == kPsxCardEntryFirst) {
    wrong = kPsxCardEntryFree;  // a live file must not run through free blocks
  } else if (head->state == kPsxCardEntryDeleted) {
    wrong = 0x50;  // a deleted file must not run through live ones
  } else {
    return 0;
  }

  int32_t remaining = continuationBlocks(head->size);
  uint16_t next = head->next;
  int32_t consistent = 1;
  while (remaining > 0 && next != kPsxCardChainEnd) {
    if ((dir[next].state & 0xF0u) == wrong) {
      consistent = 0;
      break;
    }
    next = dir[next].next;
    --remaining;
  }
  if (consistent != 0) {
    return 0;
  }

  // Truncating the name is the head's alone; every entry on the chain is freed.
  head->name[0] = '\0';
  remaining = continuationBlocks(head->size);
  next = head->next;
  freeEntry(head);
  while (remaining > 0 && next != kPsxCardChainEnd) {
    PsxCardDirEntry* entry = &dir[next];
    next = entry->next;
    freeEntry(entry);
    --remaining;
  }
  return 1;
}

// One blocking transfer. `read` chooses the direction; both end in DIR-4b's wait.
int32_t transferFrame(int32_t unit, int32_t sector, uint8_t* frame, int32_t write) {
  const int32_t accepted = write != 0 ? psxRomCardWrite(unit, sector, frame)
                                      : psxRomCardRead(unit, sector, frame);
  if (accepted != 1) {
    return 0;
  }
  return psxCardWaitOk();
}

}  // namespace

int32_t psxCardLoadDirectory(int32_t unit) {
  const int32_t chan = channelOf(unit);
  PsxCardDirEntry* dir = g_directory[chan];
  uint8_t* frame = g_frame[chan];

  psxRomNewCard();
  if (transferFrame(unit, kPsxCardFrameHeader, frame, 0) == 0) {
    invalidate(unit);
    return 0;
  }
  if (frame[0] != 'M' || frame[1] != 'C') {
    if (g_autoFormat != 0) {
      return psxCardFormat(unit);
    }
    invalidate(unit);
    return 0;
  }

  // DIR-6a: the write test. Unstamped, and neither the request's result nor the outcome
  // is looked at -- so merely opening a file writes to the card.
  psxRomNewCard();
  if (psxRomCardWrite(unit, kPsxCardFrameWriteTest, frame) == 1) {
    psxCardWaitOk();
  }

  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    psxBzero(&dir[i], kPsxCardDirEntryBytes);
    dir[i].state = kPsxCardEntryFree;
    dir[i].size = 0;
  }

  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    if (transferFrame(unit, kPsxCardFrameDirBase + i, frame, 0) == 0 ||
        psxCardVerifyFrame(frame) == 0) {
      invalidate(unit);
      return 0;
    }
    psxMemcpy(&dir[i], frame, kPsxCardDirEntryBytes);
  }

  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    repairChain(chan, i);
  }

  // DIR-6b: reachability. Seeded from heads only, which DIR-1a is what makes correct.
  int32_t refs[kPsxCardDirEntries];
  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    refs[i] = 0;
  }
  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    if (dir[i].state != kPsxCardEntryFirst && dir[i].state != kPsxCardEntryDeleted) {
      continue;
    }
    ++refs[i];
    int32_t remaining = continuationBlocks(dir[i].size);
    uint16_t next = dir[i].next;
    while (remaining > 0 && next != kPsxCardChainEnd) {
      ++refs[next];
      next = dir[next].next;
      --remaining;
    }
  }
  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    if (refs[i] == 0) {
      // The name is left alone, so a collected entry still reads as what it was.
      dir[i].size = 0;
      dir[i].state = kPsxCardEntryFree;
      dir[i].next = kPsxCardChainEnd;
    }
  }

  for (int32_t i = 0; i < kPsxCardBrokenEntries; ++i) {
    if (transferFrame(unit, kPsxCardFrameBrokenBase + i, frame, 0) == 0 ||
        psxCardVerifyFrame(frame) == 0) {
      invalidate(unit);
      return 0;
    }
    // DIR-2: four bytes of a 0x80-byte frame. The other 124 are read and dropped.
    psxMemcpy(&g_broken[chan][i], frame, 4);
  }
  return 1;
}

int32_t psxCardReadDirectory(int32_t unit) {
  uint8_t* frame = frameOf(unit);

  if (psxRomCardRead(unit, kPsxCardFrameHeader, frame) != 1) {
    invalidate(unit);
    return 0;
  }

  const int32_t outcome = psxCardWaitOutcome();
  if (outcome != kPsxCardOutcomeDone) {
    // DIR-5a: the only reload. Every other failure leaves the cache exactly as it was --
    // stale, and reported as a failure without saying so.
    if (outcome == kPsxCardOutcomeNewCard) {
      return psxCardLoadDirectory(unit);
    }
    return 0;
  }

  if (frame[0] == 'M' && frame[1] == 'C') {
    // DIR-5: a good header reuses the cache. Nothing here reads the directory.
    return 1;
  }
  if (g_autoFormat != 0) {
    return psxCardFormat(unit);
  }
  invalidate(unit);
  return 0;
}

// -- DIR-8: the directory write --------------------------------------------------------

namespace {

// DIR-8b: the reference does not return from here -- a failed frame write longjmps to a
// buffer writeDirectory armed. Nothing sits between the two, and psxLongjmp restores no
// COP0 state either (JMP-2), so an ordinary failure return is the same unwind. Written
// that way so the whole file stays host-testable, which DIR-13 is otherwise true of.
int32_t writePass(int32_t unit, const uint8_t* marks, uint8_t want) {
  const int32_t chan = channelOf(unit);
  uint8_t* frame = g_frame[chan];

  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    if (marks[i] != want) {
      continue;
    }
    psxMemcpy(frame, &g_directory[chan][i], kPsxCardDirEntryBytes);
    psxCardStampFrame(frame);
    if (transferFrame(unit, kPsxCardFrameDirBase + i, frame, 1) == 0) {
      return 1;
    }
  }

  // DIR-8c: the handshake, once per pass. A card that went away between the last frame
  // and here still fails the write.
  if (psxCardInfoOperation(unit) != 1 || psxCardWaitOk() == 0) {
    return 1;
  }
  return 0;
}

}  // namespace

int32_t psxCardWriteDirectory(int32_t unit, const uint8_t* marks) {
  // DIR-8a: continuation blocks first, so an interruption leaves the head unchanged and
  // the half-written file simply absent. Reversing these two lines is a corruption bug.
  if (writePass(unit, marks, kPsxCardEntryMiddle) != 0) {
    return 1;
  }
  return writePass(unit, marks, kPsxCardEntryFirst);
}

// -- DIR-10: the lookup ----------------------------------------------------------------

int32_t psxCardMatchName(const char* name, const char* pattern) {
  for (;;) {
    const char a = *name;
    const char b = *pattern;
    if (a == '\0') {
      // Both must end together; '?' still matches a terminator's position in the
      // reference, which is what the trailing test below reproduces.
      return (b == '\0' || b == '?') ? 1 : 0;
    }
    if (b != '?' && b != a) {
      return 0;
    }
    ++name;
    ++pattern;
  }
}

int32_t psxCardFindEntry(int32_t unit, int32_t start, const char* pattern) {
  if (start >= kPsxCardDirEntries) {
    return -1;
  }
  PsxCardDirEntry* dir = directoryOf(unit);
  for (int32_t i = start; i < kPsxCardDirEntries; ++i) {
    // Re-read every iteration, as the reference does through C0(1Dh).
    const uint32_t want =
        psxRomCardFindMode() != 0 ? kPsxCardEntryDeleted : kPsxCardEntryFirst;
    // An exact compare, not `& 0xF0`: only heads are ever found.
    if (dir[i].state != want) {
      continue;
    }
    if (psxStrlen(dir[i].name) == 0) {
      continue;
    }
    if (psxCardMatchName(dir[i].name, pattern) == 0) {
      continue;
    }
    g_lastFound = i;
    return i;
  }
  return -1;
}

// -- DIR-9, DIR-11: the device's open, close and deinit ---------------------------------

namespace {

int32_t createFile(PsxFileControlBlock* file, const char* name, uint32_t mode) {
  const int32_t chan = channelOf(static_cast<int32_t>(file->unit));
  PsxCardDirEntry* dir = g_directory[chan];

  // DIR-9b: an existing live file of the same name refuses the create.
  psxRomSetCardFindMode(0);
  if (psxCardFindEntry(static_cast<int32_t>(file->unit), 0, name) != -1) {
    file->error = kPsxCardErrorExists;
    return 1;
  }

  // DIR-9a: the size is mode's high half, in blocks.
  const uint32_t size = (mode >> 16) << 13;
  file->size = size;

  uint8_t marks[kPsxCardDirEntries];
  int32_t free = 0;
  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    marks[i] = 0;
    if ((dir[i].state & 0xF0u) == kPsxCardEntryFree) {
      ++free;
    }
  }
  if (static_cast<uint32_t>(free) * kPsxCardBlockBytes < size) {
    file->error = kPsxCardErrorNoSpace;
    return 1;
  }

  // The reference rounds this up; the low thirteen bits of `size` are zero by
  // construction, so the rounding can never act and is not reproduced (DIR-9a).
  const int32_t blocks = static_cast<int32_t>(size / kPsxCardBlockBytes);
  int32_t claimed = 0;
  int32_t head = 0;
  int32_t previous = 0;
  int32_t last = 0;
  for (int32_t i = 0; i < kPsxCardDirEntries && claimed < blocks; ++i) {
    if ((dir[i].state & 0xF0u) != kPsxCardEntryFree) {
      continue;
    }
    if (claimed == 0) {
      head = i;
      dir[i].state = kPsxCardEntryFirst;
      dir[i].size = size;
      psxStrncpy(dir[i].name, name, kPsxCardNameBytes);
      marks[i] = kPsxCardEntryFirst;
    } else {
      // The chain is built as free entries are found, so a fragmented card allocates.
      dir[previous].next = static_cast<uint16_t>(i);
      dir[i].state = kPsxCardEntryMiddle;
      marks[i] = kPsxCardEntryMiddle;
    }
    previous = i;
    last = i;
    ++claimed;
  }

  dir[last].next = kPsxCardChainEnd;
  // DIR-1a: only when two or more blocks were claimed.
  if (claimed >= 2) {
    dir[last].state = kPsxCardEntryLast;
  }

  if (psxCardWriteDirectory(static_cast<int32_t>(file->unit), marks) == 0) {
    file->entry = head;
    file->position = 0;
    file->error = 0;
    return 0;
  }

  // DIR-9c: the reference's walk stores the chain terminator into the link it is about to
  // follow and then reads it back, so it never terminates. HEAP-0 says a hang is
  // undefined behaviour, not an observable result -- this is the walk it plainly meant.
  int32_t index = head;
  int32_t remaining = blocks;
  while (remaining > 0) {
    PsxCardDirEntry* entry = &dir[index];
    const uint16_t next = entry->next;
    freeEntry(entry);
    if (next == kPsxCardChainEnd) {
      break;
    }
    index = next;
    --remaining;
  }
  file->error = kPsxCardErrorGeneric;
  return 1;
}

int32_t openExisting(PsxFileControlBlock* file, const char* name) {
  // DIR-9d: forced, so open can never reach a deleted file however C0(1Ah) was left.
  psxRomSetCardFindMode(0);
  const int32_t index = psxCardFindEntry(static_cast<int32_t>(file->unit), 0, name);
  if (index == -1) {
    file->error = kPsxCardErrorNotFound;
    return 1;
  }
  file->entry = index;
  file->position = 0;
  file->error = 0;
  file->size = directoryOf(static_cast<int32_t>(file->unit))[index].size;
  return 0;
}

}  // namespace

int32_t psxCardDeviceOpen(PsxFileControlBlock* file, const char* name, uint32_t mode) {
  // DIR-9e: set first and overwritten by every failure below, so what a caller reads
  // names the last thing that went wrong rather than the first.
  file->error = kPsxCardErrorGeneric;

  const int32_t unit = static_cast<int32_t>(file->unit);
  if (g_operation[channelOf(unit)] != 0) {
    return 1;
  }
  psxCardResetState();

  if ((mode & kPsxCardOpenKeepCache) != kPsxCardOpenKeepCache) {
    if (psxCardReadDirectory(unit) == 0) {
      return 1;
    }
  }

  if ((mode & kPsxCardOpenCreate) == kPsxCardOpenCreate) {
    return createFile(file, name, mode);
  }
  return openExisting(file, name);
}

int32_t psxCardDeviceClose(PsxFileControlBlock* file) {
  // DIR-11: it can fail, and FILE-6a frees the descriptor anyway -- so a close during a
  // transfer loses the handle and leaves the transfer running.
  if (g_operation[channelOf(static_cast<int32_t>(file->unit))] != 0) {
    return 1;
  }
  psxCardResetState();
  return 0;
}

void psxCardDeviceDeinit() { psxCardResetState(); }

// -- DAPI-9: format ----------------------------------------------------------------------

int32_t psxCardFormat(int32_t unit) {
  const int32_t chan = channelOf(unit);
  PsxCardDirEntry* dir = g_directory[chan];
  uint8_t* frame = g_frame[chan];

  psxBzero(frame, kPsxCardSectorBytes);
  frame[0] = 'M';
  frame[1] = 'C';
  psxCardStampFrame(frame);
  psxRomNewCard();
  if (psxRomCardWrite(unit, kPsxCardFrameHeader, frame) != 1) {
    return 0;
  }
  // DAPI-9a: the wait is what lets the next request be queued; its answer is discarded.
  // So a card that accepts every request and writes nothing formats successfully.
  psxCardWaitOk();

  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    psxBzero(&dir[i], kPsxCardDirEntryBytes);
    dir[i].state = kPsxCardEntryFree;
    dir[i].size = 0;
    dir[i].next = kPsxCardChainEnd;
    // DAPI-9b: the frame is not cleared between phases, so bytes past this entry are the
    // previous one's. Nothing reads them.
    psxMemcpy(frame, &dir[i], kPsxCardDirEntryBytes);
    psxCardStampFrame(frame);
    if (psxRomCardWrite(unit, kPsxCardFrameDirBase + i, frame) != 1) {
      return 0;
    }
    psxCardWaitOutcome();
  }

  for (int32_t i = 0; i < kPsxCardBrokenEntries; ++i) {
    g_broken[chan][i] = kPsxCardSpareUnused;
    psxMemcpy(frame, &g_broken[chan][i], 4);
    psxCardStampFrame(frame);
    if (psxRomCardWrite(unit, kPsxCardFrameBrokenBase + i, frame) != 1) {
      return 0;
    }
    psxCardWaitOutcome();
  }
  // DAPI-9c: frames 0x24-0x3E keep whatever they held. A spare is reachable only through
  // a broken-list slot, and every slot has just been cleared.
  return 1;
}

// -- DAPI-4 .. DAPI-10: the directory API ------------------------------------------------

namespace {

// DAPI-4a: twenty characters and a terminator, shared by every channel exactly as the
// reference's is. firstfile fills it; DIR-10's lookup is what reads it.
char g_pattern[kPsxCardNameBytes + 1];

// Every entry point below starts here: the error is set before the test that can fail,
// and a channel with an operation running is refused.
int32_t cardOpBegin(PsxFileControlBlock* file) {
  file->error = kPsxCardErrorGeneric;
  if (g_operation[channelOf(static_cast<int32_t>(file->unit))] != 0) {
    return 0;
  }
  psxCardResetState();
  return 1;
}

// DAPI-7b: a link the reference follows without checking. `0xFFFF` reaches two megabytes
// past the table and a corrupt index reaches somewhere inside it; both are out-of-range
// reads, so HEAP-0 stops the walk instead of reproducing them.
int32_t chainIndex(uint16_t next) {
  return next < kPsxCardDirEntries ? static_cast<int32_t>(next) : -1;
}

// DAPI-7c, DAPI-8: the rollback both take. Every entry the write touched goes back to
// free -- head included, so the file is gone rather than as it was.
void freeMarked(PsxCardDirEntry* dir, const uint8_t* marks) {
  for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
    if (marks[i] != 0) {
      freeEntry(&dir[i]);
    }
  }
}

// DAPI-4a: '*' becomes a run of '?', which is the only wildcard DIR-10a knows.
void buildPattern(const char* name) {
  int32_t i = 0;
  if (psxStrlen(name) != 0) {
    // DAPI-4b: bounded. The reference copies to the terminator with no limit and runs off
    // the end of its own buffer, which is FILE-4d's undefined behaviour again.
    while (i < kPsxCardNameBytes && name[i] != '\0' && name[i] != '*') {
      g_pattern[i] = name[i];
      ++i;
    }
    if (name[i] != '*') {
      g_pattern[i] = '\0';
      return;
    }
  }
  // An empty name lists the card, and so does one that is just '*'.
  while (i < kPsxCardNameBytes) {
    g_pattern[i++] = '?';
  }
  g_pattern[i] = '\0';
}

}  // namespace

int32_t psxCardDeviceDelete(PsxFileControlBlock* file, const char* name) {
  const int32_t unit = static_cast<int32_t>(file->unit);
  if (cardOpBegin(file) == 0 || psxCardReadDirectory(unit) == 0) {
    return 1;
  }

  psxRomSetCardFindMode(0);
  const int32_t head = psxCardFindEntry(unit, 0, name);
  if (head == -1) {
    file->error = kPsxCardErrorNotFound;
    return 1;
  }

  const int32_t chan = channelOf(unit);
  PsxCardDirEntry* dir = g_directory[chan];
  uint8_t marks[kPsxCardDirEntries] = {};

  // DAPI-6: bit 0x80 goes on and nothing else changes, so the chain survives and DAPI-8
  // can put it back.
  dir[head].state = kPsxCardEntryDeleted;
  marks[head] = kPsxCardEntryFirst;

  int32_t remaining = continuationBlocks(dir[head].size);
  int32_t i = chainIndex(dir[head].next);
  // DAPI-7b: the walk trusts the chain. A continuation that is not 0x52, or one that ends
  // the chain early, stops it -- and the rest of the file is orphaned rather than freed.
  while (remaining > 0 && i != -1 && dir[i].next != kPsxCardChainEnd &&
         dir[i].state == kPsxCardEntryMiddle) {
    dir[i].state = kPsxCardEntryDeletedMiddle;
    marks[i] = kPsxCardEntryMiddle;
    --remaining;
    i = chainIndex(dir[i].next);
  }
  if (remaining > 0 && i != -1 && dir[i].next == kPsxCardChainEnd &&
      dir[i].state == kPsxCardEntryLast) {
    dir[i].state = kPsxCardEntryDeletedLast;
    marks[i] = kPsxCardEntryMiddle;
  }

  // DAPI-7a: the marks put the continuations on the card before the head, which is
  // create's order and the wrong one here. writeDirectory owns that, not this.
  if (psxCardWriteDirectory(unit, marks) != 0) {
    freeMarked(dir, marks);
    file->error = kPsxCardErrorGeneric;
    return 1;
  }
  file->error = 0;
  return 0;
}

int32_t psxCardDeviceUndelete(PsxFileControlBlock* file, const char* name) {
  const int32_t unit = static_cast<int32_t>(file->unit);
  if (cardOpBegin(file) == 0 || psxCardReadDirectory(unit) == 0) {
    return 1;
  }

  // DIR-9b's error, for the same reason: the name has to be free to take.
  psxRomSetCardFindMode(0);
  if (psxCardFindEntry(unit, 0, name) != -1) {
    file->error = kPsxCardErrorExists;
    return 1;
  }
  psxRomSetCardFindMode(1);
  const int32_t head = psxCardFindEntry(unit, 0, name);
  psxRomSetCardFindMode(0);

  const int32_t chan = channelOf(unit);
  PsxCardDirEntry* dir = g_directory[chan];
  if (head == -1 || dir[head].state != kPsxCardEntryDeleted) {
    file->error = kPsxCardErrorNotFound;
    return 1;
  }

  // DAPI-8: the validation pass, and the only chain check made before a write anywhere in
  // the subsystem. It walks to the end and requires the end to be a deleted terminator.
  int32_t remaining = continuationBlocks(dir[head].size);
  int32_t last = head;
  int32_t i = chainIndex(dir[head].next);
  if (i != -1 && remaining > 0) {
    for (;;) {
      const int32_t next = chainIndex(dir[i].next);
      if (next == -1 || dir[i].state != kPsxCardEntryDeletedMiddle) {
        last = i;
        break;
      }
      if (--remaining <= 0) {
        last = next;
        break;
      }
      i = next;
    }
  } else if (i != -1) {
    last = i;
  }
  if (dir[last].state != kPsxCardEntryDeleted &&
      dir[last].state != kPsxCardEntryDeletedLast) {
    file->error = kPsxCardErrorNotFound;
    return 1;
  }

  uint8_t marks[kPsxCardDirEntries] = {};
  dir[head].state = kPsxCardEntryFirst;
  marks[head] = kPsxCardEntryFirst;

  remaining = continuationBlocks(dir[head].size);
  i = chainIndex(dir[head].next);
  // The restoring walk tests the index itself where DAPI-7's tests the entry's link. Not
  // the same walk written twice -- the reference's two differ here, and so do these.
  while (remaining > 0 && i != -1 && dir[i].state == kPsxCardEntryDeletedMiddle) {
    dir[i].state = kPsxCardEntryMiddle;
    marks[i] = kPsxCardEntryMiddle;
    i = chainIndex(dir[i].next);
    --remaining;
  }
  if (remaining > 0 && i != -1 && dir[i].state == kPsxCardEntryDeletedLast) {
    dir[i].state = kPsxCardEntryLast;
    marks[i] = kPsxCardEntryMiddle;
  }

  if (psxCardWriteDirectory(unit, marks) != 0) {
    // The file was recoverable before this and is not afterwards, so the obvious retry
    // cannot work. Reproduced.
    freeMarked(dir, marks);
    file->error = kPsxCardErrorGeneric;
    return 1;
  }
  file->error = 0;
  return 0;
}

PsxDirEntry* psxCardDeviceNextFile(PsxFileControlBlock* file, PsxDirEntry* entry) {
  const int32_t unit = static_cast<int32_t>(file->unit);
  if (cardOpBegin(file) == 0) {
    return nullptr;
  }

  // DAPI-5a: the cursor is DIR-10's own, one word for the whole subsystem -- so an open
  // between two of these moves the listing, because open's lookup writes it too.
  const int32_t index = psxCardFindEntry(unit, g_lastFound + 1, g_pattern);
  if (index == -1) {
    // Left where it was, which is what makes a finished listing stay finished.
    file->error = kPsxCardErrorNotFound;
    return nullptr;
  }

  const PsxCardDirEntry* found = &g_directory[channelOf(unit)][index];
  // DAPI-5: the caller sees 0x50 or 0xA0 and cannot tell a head from a continuation. It
  // never sees a continuation -- DIR-10 matches heads only.
  entry->attribute = found->state & 0xF0u;
  entry->size = found->size;
  // FIO-1's map: data block N starts at frame 64 * (N + 1).
  entry->head = static_cast<uint32_t>(index * kPsxCardFramesPerBlock +
                                      kPsxCardFrameDataBase);
  // Bounded, where the reference's strcpy is not. A name filling all twenty characters
  // has its terminator written into the next field there; ours simply has none.
  psxStrncpy(entry->name, found->name, kPsxCardNameBytes);
  file->error = 0;
  return entry;
}

PsxDirEntry* psxCardDeviceFirstFile(PsxFileControlBlock* file, const char* name,
                                    PsxDirEntry* entry) {
  const int32_t unit = static_cast<int32_t>(file->unit);
  if (cardOpBegin(file) == 0 || psxCardReadDirectory(unit) == 0) {
    return nullptr;
  }
  buildPattern(name);
  g_lastFound = -1;
  // DAPI-4c: the find mode is deliberately not forced, unlike open's (DIR-9d). A listing
  // taken with C0(1Ah) set enumerates deleted files, which is how a name reaches undelete.
  return psxCardDeviceNextFile(file, entry);
}

int32_t psxCardDeviceRename(PsxFileControlBlock* file, const char* name,
                            PsxFileControlBlock* file2, const char* name2) {
  // DAPI-2: the destination's control block is not read. It is also the same block as
  // `file` by the time this runs, which is what decides the unit.
  (void)file2;

  const int32_t unit = static_cast<int32_t>(file->unit);
  if (cardOpBegin(file) == 0 || psxCardReadDirectory(unit) == 0) {
    return 1;
  }

  psxRomSetCardFindMode(0);
  if (psxCardFindEntry(unit, 0, name2) != -1) {
    file->error = kPsxCardErrorExists;
    return 1;
  }
  const int32_t index = psxCardFindEntry(unit, 0, name);
  if (index == -1) {
    file->error = kPsxCardErrorNotFound;
    return 1;
  }

  uint8_t marks[kPsxCardDirEntries] = {};
  PsxCardDirEntry* found = &g_directory[channelOf(unit)][index];
  psxStrncpy(found->name, name2, kPsxCardNameBytes);
  marks[index] = kPsxCardEntryFirst;

  if (psxCardWriteDirectory(unit, marks) != 0) {
    // The cache goes back; the card may already hold the new name. Only one of the two
    // is undone, which is the reference's own idea of a rollback.
    psxStrncpy(found->name, name, kPsxCardNameBytes);
    file->error = kPsxCardErrorGeneric;
    return 1;
  }
  file->error = 0;
  return 0;
}

// A0(6Fh), ALIAS-2. Three instructions in the reference, and it sits in ROM immediately
// before `format` below -- which is the only reason it is in this file. It is not in the
// `bu` device's operation table (docs/analysis/65 §4) and nothing in the image calls it,
// so which subsystem owns it is unestablished; the name says what it does rather than
// who it is for.
int32_t psxClearFileError(PsxFileControlBlock* file) {
  file->error = 0;
  return 0;
}

int32_t psxCardDeviceFormat(PsxFileControlBlock* file, const char* name) {
  // The name is resolved away by the dispatcher and ignored here: a format takes the
  // whole card, and the unit is in the control block.
  (void)name;
  if (cardOpBegin(file) == 0) {
    return 1;
  }
  if (psxCardFormat(static_cast<int32_t>(file->unit)) == 0) {
    file->error = kPsxCardErrorGeneric;
    return 1;
  }
  file->error = 0;
  return 0;
}

int32_t psxCardDeviceDecline(PsxFileControlBlock* file, const char* name) {
  // DAPI-10: the reference's `jr $ra` returns its caller's $v0, which at both dispatch
  // sites is the resolver's non-null remainder. Non-zero is the whole of the behaviour;
  // `error` is left as the block's previous owner left it, there and here.
  (void)file;
  (void)name;
  return 1;
}

// -- FIO-1 .. FIO-7: read and write ------------------------------------------------------

int32_t psxCardSectorOf(int32_t chan, int32_t entry, int32_t frame) {
  PsxCardDirEntry* dir = g_directory[chan];
  while (frame >= kPsxCardFramesPerBlock) {
    const uint16_t next = dir[entry].next;
    frame -= kPsxCardFramesPerBlock;
    // Tested after the subtraction, so the first frame past the last block answers -1
    // rather than walking off the end.
    if (next == kPsxCardChainEnd) {
      return -1;
    }
    entry = next;
  }
  return entry * kPsxCardFramesPerBlock + frame + kPsxCardFrameDataBase;
}

int32_t psxCardBrokenSlot(int32_t chan, int32_t sector) {
  const uint32_t want = static_cast<uint32_t>(static_cast<int16_t>(sector));
  for (int32_t i = 0; i < kPsxCardBrokenEntries; ++i) {
    if (g_broken[chan][i] == want) {
      return kPsxCardFrameSpareBase + i;
    }
  }
  return -1;
}

}  // extern "C"

// Outside `extern "C"`: cardContinueTransfer is forward-declared at the top of the file
// in an anonymous namespace, and a definition with C linkage would not match it.
namespace {

// FIO-3: every transfer goes through the remap first.
int32_t cardMappedSector(int32_t chan, int32_t sector) {
  const int32_t spare = psxCardBrokenSlot(chan, sector);
  return spare == -1 ? sector : spare;
}

// FIO-4. The frame the card would not write is retired and its data moved to a spare.
int32_t cardReallocate(int32_t unit, int32_t badSector, uint8_t* buffer) {
  const int32_t chan = channelOf(unit);
  uint32_t* broken = g_broken[chan];

  int32_t slot = 0;
  for (;;) {
    while (slot < kPsxCardBrokenEntries && broken[slot] != kPsxCardSpareUnused) {
      ++slot;
    }
    if (slot >= kPsxCardBrokenEntries) {
      return 0;
    }
    // Claimed before the data goes in, and only named after it arrives -- so a spare is
    // never recorded as replacing a frame it did not take.
    broken[slot] = kPsxCardSpareDead;
    if (psxRomCardWrite(unit, kPsxCardFrameSpareBase + slot, buffer) != 1) {
      return 0;
    }
    if (psxCardWaitOk() != 0) {
      break;
    }
    // This spare will not take data either. It stays dead, and the scan restarts at 0.
    slot = 0;
  }
  broken[slot] = static_cast<uint32_t>(badSector);

  uint8_t* frame = g_frame[chan];
  psxBzero(frame, kPsxCardSectorBytes);
  psxMemcpy(frame, &broken[slot], 4);
  psxCardStampFrame(frame);
  if (psxRomCardWrite(unit, kPsxCardFrameBrokenBase + slot, frame) != 1) {
    return 0;
  }
  return psxCardWaitOk();
}

// FIO-6a. Returns the bytes moved: 0 for a refused request, and short of
// `count * kPsxCardSectorBytes` for one that failed part way.
int32_t cardFrameRun(int32_t unit, int32_t sector, int32_t count, uint8_t* buffer,
                       int32_t write) {
  const int32_t chan = channelOf(unit);
  int32_t moved = 0;
  for (int32_t i = 0; i < count; ++i) {
    const int32_t s = cardMappedSector(chan, sector);
    const int32_t accepted =
        write != 0 ? psxRomCardWrite(unit, s, buffer) : psxRomCardRead(unit, s, buffer);
    if (accepted != 1) {
      // FIO-6b: no outcome to record, so the caller's negated error is whatever the
      // previous failure left behind.
      return 0;
    }
    const int32_t outcome = psxCardWaitOutcome();
    if (outcome != kPsxCardOutcomeDone) {
      // FIO-4: the fifth outcome is the card refusing a frame, not the transfer failing.
      if (write != 0 && outcome == kPsxCardOutcomeFifth &&
          cardReallocate(unit, s, buffer) != 0) {
        ++sector;
        buffer += kPsxCardSectorBytes;
        moved += kPsxCardSectorBytes;
        continue;
      }
      g_lastError[chan] = outcome;
      return moved;
    }
    ++sector;
    buffer += kPsxCardSectorBytes;
    moved += kPsxCardSectorBytes;
  }
  return moved;
}

// FIO-7a: one more frame of an asynchronous transfer. Both directions share it, and the
// port is the transport's own rather than the control block's unit -- which is what the
// reference passes, having just asked the driver whose interrupt this was.
void cardContinueTransfer(int32_t chan, int32_t port, int32_t write) {
  g_asyncBuffer[chan] += kPsxCardSectorBytes;
  PsxFileControlBlock* file = g_asyncFile[chan];
  file->position += kPsxCardSectorBytes;
  ++g_asyncFrame[chan];

  const int32_t sector =
      cardMappedSector(chan, psxCardSectorOf(chan, file->entry, g_asyncFrame[chan]));
  int32_t accepted;
  if (write != 0) {
    // AOP-4: remembered by the reference and read by nothing. The store is the behaviour.
    g_lastWriteSector[chan] = static_cast<uint16_t>(sector);
    accepted = psxRomCardWrite(port, sector, g_asyncBuffer[chan]);
  } else {
    accepted = psxRomCardRead(port, sector, g_asyncBuffer[chan]);
  }
  if (accepted != 1) {
    // FIO-7b: no transfer will report an outcome, so the driver writes the flags itself.
    failOperation(chan);
  }
}

// AOP-4b, AOP-4c: the read's last frame. It does NOT advance the position -- only the
// write's code 7 does -- and it delivers a second event whose class is the descriptor.
void cardReadCompletion(int32_t chan, int32_t port) {
  if (--g_asyncRemaining[chan] != 0) {
    cardContinueTransfer(chan, port, 0);
    return;
  }
  finishOperation(chan, 0x0004);
  psxRomDeliverEvent(g_asyncFile[chan]->descriptor, 0x0004);
}

// AOP-4: a write's last frame is followed by an info handshake, and the operation waits
// for it under code 7. FIO-7d took this for the read's completion plus FIO-4; it is
// neither.
void cardWriteCompletion(int32_t chan, int32_t port) {
  if (--g_asyncRemaining[chan] != 0) {
    cardContinueTransfer(chan, port, 1);
    return;
  }
  g_flags[kPsxCardOutcomeDone] = 0;
  if (psxCardInfoOperation(port) != 1) {
    g_flags[kPsxCardOutcomeFailed] = 1;
    finishOperation(chan, 0x8000);
  }
  // AOP-4a: the reference's store is past the branch, so a refused handshake finishes the
  // operation and then puts a code back that nothing will ever complete. The channel is
  // busy from here on. Reproduced -- the caller's report is right, the channel is stuck.
  g_operation[chan] = 7;
}

// AOP-4b: code 7. The handshake arrived, so the last frame's position lands here.
void cardWriteHandshakeDone(int32_t chan) {
  PsxFileControlBlock* file = g_asyncFile[chan];
  psxRomDeliverEvent(file->descriptor, 0x0004);
  file->position += kPsxCardSectorBytes;
  finishOperation(chan, 0x0004);
}

// AOP-3a: code 5. The refused frame's data is on a spare; name the slot after it and put
// the broken-frame list back on the card under code 6.
void cardSpareWritten(int32_t chan, int32_t port) {
  g_operation[chan] = 6;
  const int32_t slot = g_spareSlot[chan];
  g_broken[chan][slot] = static_cast<uint32_t>(g_spareSector[chan]);

  uint8_t* frame = g_frame[chan];
  psxBzero(frame, kPsxCardSectorBytes);
  psxMemcpy(frame, &g_broken[chan][slot], 4);
  psxCardStampFrame(frame);
  if (psxRomCardWrite(port, kPsxCardFrameBrokenBase + slot, frame) != 1) {
    failOperation(chan);
  }
}

// AOP-5: code 4, one step per interrupt. DIR-6's load turned inside out.
void cardLoadStep(int32_t chan, int32_t port) {
  uint8_t* frame = g_frame[chan];
  PsxCardDirEntry* dir = g_directory[chan];

  if (g_loadStep[chan] == 1) {
    if (frame[0] != 'M' || frame[1] != 'C') {
      // AOP-5b: an unformatted card is reported as one the transport has not seen, and
      // there is no auto-format hook on this path.
      g_flags[kPsxCardOutcomeDone] = 0;
      g_flags[kPsxCardOutcomeNewCard] = 1;
      finishOperation(chan, 0x2000);
      return;
    }
    for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
      psxBzero(&dir[i], kPsxCardDirEntryBytes);
      dir[i].size = 0;
      dir[i].next = kPsxCardChainEnd;
      dir[i].state = kPsxCardEntryFree;
    }
    if (psxRomCardRead(port, kPsxCardFrameDirBase, frame) != 1) {
      failOperation(chan);
      return;
    }
    g_loadIndex[chan] = 0;
    g_loadStep[chan] = 2;
    return;
  }

  if (g_loadStep[chan] == 2) {
    // AOP-5a: a bad checksum skips the copy instead of failing the load, so the entry
    // keeps whatever the previous card left in it.
    if (psxCardVerifyFrame(frame) != 0) {
      psxMemcpy(&dir[g_loadIndex[chan]], frame, kPsxCardDirEntryBytes);
    }
    const int32_t index = ++g_loadIndex[chan];
    if (index < kPsxCardDirEntries) {
      if (psxRomCardRead(port, kPsxCardFrameDirBase + index, frame) != 1) {
        failOperation(chan);
      }
      return;
    }

    for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
      repairChain(chan, i);
    }
    int32_t refs[kPsxCardDirEntries];
    for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
      refs[i] = 0;
    }
    for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
      // AOP-5a: seeded on live heads ALONE, where DIR-6b also seeds on deleted ones. So
      // this collects every deleted file and undelete has nothing left to find.
      if (dir[i].state != kPsxCardEntryFirst) {
        continue;
      }
      ++refs[i];
      int32_t remaining = continuationBlocks(dir[i].size);
      uint16_t next = dir[i].next;
      while (remaining > 0 && next != kPsxCardChainEnd) {
        ++refs[next];
        next = dir[next].next;
        --remaining;
      }
    }
    for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
      if (refs[i] == 0) {
        // AOP-5a: the state alone. DIR-6b clears the size and the chain too, so a
        // collected entry here keeps a chain FIO-2 can still walk.
        dir[i].state = kPsxCardEntryFree;
      }
    }
    for (int32_t i = 0; i < kPsxCardBrokenEntries; ++i) {
      g_broken[chan][i] = kPsxCardSpareUnused;
    }

    if (psxRomCardRead(port, kPsxCardFrameBrokenBase, frame) != 1) {
      // The one refusal in the group that does not forge the flags first (AOP-1b), and
      // the step below is set even though the operation has just been finished.
      finishOperation(chan, 0x8000);
    }
    g_loadIndex[chan] = 0;
    g_loadStep[chan] = 3;
    return;
  }

  if (g_loadStep[chan] == 3) {
    if (psxCardVerifyFrame(frame) != 0) {
      psxMemcpy(&g_broken[chan][g_loadIndex[chan]], frame, 4);
    }
    const int32_t index = ++g_loadIndex[chan];
    if (index < kPsxCardBrokenEntries) {
      if (psxRomCardRead(port, kPsxCardFrameBrokenBase + index, frame) != 1) {
        failOperation(chan);
      }
      return;
    }
    finishOperation(chan, 0x0004);
    return;
  }

  failOperation(chan);
}

void cardReallocateAsync(int32_t chan, int32_t port) {
  const int32_t operation = g_operation[chan];
  if (operation == 0) {
    return;
  }
  // AOP-3: a write and its two reallocation steps. The fifth outcome during anything
  // else -- a read included -- is a plain failure.
  if (operation != 3 && operation != 5 && operation != 6) {
    failOperation(chan);
    return;
  }
  g_operation[chan] = 5;

  // AOP-3: one frame behind the frame that failed. A completion advances the index and
  // the buffer and then queues what they point at, so the frame in flight IS
  // g_asyncFrame -- and this retires its predecessor's sector and copies its
  // predecessor's bytes. Wrong, observable, and kept.
  const int32_t frame = g_asyncFrame[chan] - 1;
  if (frame < 0) {
    // AOP-3b: no predecessor to name. The reference reads 0x80 bytes from in front of the
    // caller's buffer; HEAP-0 says undefined behaviour is where reproduction stops.
    failOperation(chan);
    return;
  }
  PsxFileControlBlock* file = g_asyncFile[chan];
  const int32_t sector = cardMappedSector(chan, psxCardSectorOf(chan, file->entry, frame));

  int32_t slot = 0;
  while (slot < kPsxCardBrokenEntries && g_broken[chan][slot] != kPsxCardSpareUnused) {
    ++slot;
  }
  if (slot >= kPsxCardBrokenEntries) {
    failOperation(chan);
    return;
  }
  if (psxRomCardWrite(port, kPsxCardFrameSpareBase + slot,
                      g_asyncBuffer[chan] - kPsxCardSectorBytes) != 1) {
    failOperation(chan);
    return;
  }
  g_broken[chan][slot] = kPsxCardSpareDead;
  g_spareSlot[chan] = slot;
  g_spareSector[chan] = sector;
  // Nothing else in the subsystem un-sets a flag it did not set. This has to: no wait is
  // going to consume it, and the next one would find it waiting.
  g_flags[kPsxCardOutcomeFifth] = 0;
}

// AOP-1: the dispatch itself.
void cardCompleteOperation(int32_t chan, int32_t port) {
  switch (g_operation[chan]) {
    case 0:
      // Nothing running, so the outcome is dropped. This is the synchronous path: the
      // waits of DIR-4b read the flag instead.
      return;
    case 1:
    case 8:
      // One request with nothing to follow it: the info handshake and the write test.
      finishOperation(chan, 0x0004);
      return;
    case 2:
      cardReadCompletion(chan, port);
      return;
    case 3:
      cardWriteCompletion(chan, port);
      return;
    case 4:
      cardLoadStep(chan, port);
      return;
    case 5:
      cardSpareWritten(chan, port);
      return;
    case 6:
      // AOP-3a: two instructions in the reference. The list is on the card, so the
      // transfer resumes at the frame after the bad one.
      g_operation[chan] = 3;
      cardWriteCompletion(chan, port);
      return;
    case 7:
      cardWriteHandshakeDone(chan);
      return;
    default:
      failOperation(chan);
      return;
  }
}

// FIO-5, FIO-6, FIO-7: read and write differ by four things, and this is all of them.
int32_t cardTransfer(PsxFileControlBlock* file, uint8_t* buffer, int32_t length,
                 int32_t write) {
  file->error = kPsxCardErrorGeneric;
  const int32_t unit = static_cast<int32_t>(file->unit);
  const int32_t chan = channelOf(unit);
  if (g_operation[chan] != 0) {
    return -1;
  }
  psxCardResetState();

  const int32_t position = file->position;
  if ((position & (kPsxCardSectorBytes - 1)) != 0) {
    file->error = kPsxCardErrorInvalid;
    return -1;
  }
  // Only a transfer that STARTS past the end is refused; one that runs past it simply
  // ends short when FIO-2 runs out of chain.
  if (static_cast<uint32_t>(position) >= file->size) {
    file->error = kPsxCardErrorInvalid;
    return -1;
  }

  int32_t frame = position / kPsxCardSectorBytes;
  // Rounded up: a one-byte request moves a whole frame.
  int32_t frames = (length + kPsxCardSectorBytes - 1) / kPsxCardSectorBytes;

  if ((file->flags & kPsxCardTransferAsync) == kPsxCardTransferAsync) {
    // FIO-8: checked again, with nothing between that could have changed it.
    if (g_operation[chan] != 0) {
      return -1;
    }
    g_operation[chan] = write != 0 ? 3 : 2;
    g_asyncFrame[chan] = frame;
    g_asyncRemaining[chan] = frames;
    g_asyncBuffer[chan] = buffer;
    g_asyncFile[chan] = file;
    psxCardResetState();

    if (frames == 0) {
      // FIO-7c: nothing to start, so the completion is raised by hand.
      file->error = 0;
      psxSetCardFlag(kPsxCardOutcomeDone, 1);
      finishOperation(chan, 0x0004);
      return 0;
    }

    const int32_t sector = cardMappedSector(chan, psxCardSectorOf(chan, file->entry, frame));
    file->error = kPsxCardErrorGeneric;
    const int32_t accepted = write != 0 ? psxRomCardWrite(unit, sector, buffer)
                                        : psxRomCardRead(unit, sector, buffer);
    if (accepted != 1) {
      return -1;
    }
    file->error = 0;
    return 0;
  }

  // FIO-6: chunked by block, because a chunk is contiguous only within one.
  int32_t done = 0;
  while (frames > 0) {
    const int32_t room = kPsxCardFramesPerBlock - (frame % kPsxCardFramesPerBlock);
    const int32_t chunk = room < frames ? room : frames;
    const int32_t moved = cardFrameRun(
        unit, psxCardSectorOf(chan, file->entry, frame), chunk, buffer, write);
    if (moved != chunk * kPsxCardSectorBytes) {
      break;
    }
    frame += chunk;
    buffer += moved;
    done += chunk;
    frames -= chunk;
  }

  const int32_t bytes = done * kPsxCardSectorBytes;
  file->position += bytes;
  file->error = 0;
  g_operation[chan] = 0;
  if (bytes == length) {
    return length;
  }
  // FIO-6c: the negated outcome index, which collides with the -1 above.
  return -g_lastError[chan];
}

}  // namespace

extern "C" {

int32_t psxCardDeviceRead(PsxFileControlBlock* file, void* buffer, int32_t length) {
  return cardTransfer(file, static_cast<uint8_t*>(buffer), length, 0);
}

int32_t psxCardDeviceWrite(PsxFileControlBlock* file, void* buffer, int32_t length) {
  return cardTransfer(file, static_cast<uint8_t*>(buffer), length, 1);
}

// -- DIR-12: the device -----------------------------------------------------------------

// -- AOP-5, AOP-6, AOP-7: the asynchronous A0 entry points ------------------------------

int32_t psxCardStartLoad(int32_t unit) {
  const int32_t chan = channelOf(unit);
  g_operation[chan] = 4;
  if (psxRomCardRead(unit, kPsxCardFrameHeader, g_frame[chan]) != 1) {
    g_operation[chan] = 0;
    return 0;
  }
  // Assigned twice in the reference, with nothing between. Reproduced; it costs a store.
  g_operation[chan] = 4;
  g_loadStep[chan] = 1;
  return 1;
}

int32_t psxCardStartWriteTest(int32_t unit) {
  const int32_t chan = channelOf(unit);
  g_operation[chan] = 8;
  psxRomNewCard();
  // AOP-6: unstamped, and whatever the last transfer left in the buffer. DIR-6a does the
  // same thing inside the load; this is it as an operation of its own.
  if (psxRomCardWrite(unit, kPsxCardFrameWriteTest, g_frame[chan]) != 1) {
    g_operation[chan] = 0;
    return 0;
  }
  return 1;
}

int32_t psxCardLoadBothChannels() {
  // AOP-7: redundant -- the init below clears both -- and reproduced because it is free.
  g_operation[0] = 0;
  g_operation[1] = 0;
  psxCardInitDirectoryState();
  // Synchronous, and DIR-4c's wait is behind every one of the seventy-two frames: with no
  // card in either port this does not return.
  psxCardLoadDirectory(0);
  psxCardLoadDirectory(kPsxCardChannelStride);
  return 0;
}

void psxCardInitDirectoryState() {
  for (int32_t chan = 0; chan < kPsxCardChannels; ++chan) {
    g_operation[chan] = 0;
    g_loadStep[chan] = 0;
    g_loadIndex[chan] = 0;
    g_spareSlot[chan] = 0;
    g_spareSector[chan] = 0;
    g_lastWriteSector[chan] = 0;
    g_asyncFrame[chan] = 0;
    g_asyncRemaining[chan] = 0;
    g_asyncBuffer[chan] = nullptr;
    g_asyncFile[chan] = nullptr;
    g_lastError[chan] = 0;
    for (int32_t i = 0; i < kPsxCardDirEntries; ++i) {
      psxBzero(&g_directory[chan][i], kPsxCardDirEntryBytes);
      g_directory[chan][i].state = kPsxCardEntryFree;
      g_directory[chan][i].next = kPsxCardChainEnd;
      g_directory[chan][i].size = 0;
    }
    for (int32_t i = 0; i < kPsxCardBrokenEntries; ++i) {
      g_broken[chan][i] = 0xFFFFFFFFu;
    }
  }
  g_autoFormat = 0;
  psxRomSetCardFindMode(0);
  psxCardResetState();
}

PsxCardDirEntry* psxCardDirectory(int32_t chan) { return g_directory[chan]; }

uint32_t* psxCardBrokenList(int32_t chan) { return g_broken[chan]; }

namespace {

// FILE-2b: the shared do-nothing entry point every unimplemented slot points at. The
// memory card has none left -- it is here for `init`, `transfer` and `ioctl`.
int32_t unimplementedOp() { return 0; }

}  // namespace

void psxAddMemCardDevice() {
  PsxDevice device;
  const PsxTargetAddr stub = psxDeviceOpAddr(&unimplementedOp);

  device.name = psxDeviceTextAddr("bu");
  // DIR-12: neither 0x01 nor 0x02, so isatty denies it. 0x04 and 0x10 are new and
  // unread; kPsxDeviceBlock is what makes block_size mean anything.
  device.flags = 0x14;
  device.block_size = kPsxCardSectorBytes;
  device.description = psxDeviceTextAddr("MEMORY CARD");

  // DIR-12: the reference's init is the stub. The directory is loaded lazily by open.
  device.init = stub;
  device.open = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceOpen));
  device.transfer = stub;
  device.close = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceClose));
  device.ioctl = stub;
  device.read = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceRead));
  device.write = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceWrite));
  // DAPI-1: the first device to populate any of these.
  device.erase = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceDelete));
  device.undelete =
      psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceUndelete));
  device.firstfile =
      psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceFirstFile));
  device.nextfile =
      psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceNextFile));
  device.format = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceFormat));
  device.rename = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceRename));
  // DAPI-10: declined, which is not the same as the shared stub -- that one reports
  // success. The reference uses a second stub of its own here.
  device.op40 = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceDecline));
  device.op4C = device.op40;
  device.deinit = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceDeinit));

  psxCardInitDirectoryState();
  // The reference forwards AddDevice's result; nothing analysed reads it, and CON-3's
  // thunk does not return one either.
  psxRomAddDevice(&device);
}

}  // extern "C"
