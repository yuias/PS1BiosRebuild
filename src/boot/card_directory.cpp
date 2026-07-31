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

// DIR-1b: how many blocks a file of this size occupies, and how many follow its head.
int32_t continuationBlocks(uint32_t size) {
  const int32_t blocks =
      static_cast<int32_t>((size + kPsxCardBlockBytes - 1) / kPsxCardBlockBytes);
  return blocks - 1;
}

// DIR-4e: the shared completion. Clears the channel's operation state and reports on
// this layer's own event class -- which is what DIR-4d's undeliveries answer.
void finishOperation(int32_t chan, int32_t spec) {
  g_operation[chan] = 0;
  psxRomDeliverEvent(kPsxCardBuEventClass, spec);
}

// DIR-4: the half of a slot that runs after the flag. Every outcome but Done takes this
// path unchanged; Done dispatches on the operation code, and only code 1 -- the info
// request of DIR-8c -- belongs to this group.
void completeOperation(int32_t spec) {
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
  // DIR-4f: the reference dispatches on eight operation codes here. Code 1 is the info
  // request DIR-8c raises and is the only one this group can produce; the other seven
  // belong to the asynchronous A0-level API, which is not analysed.
  completeOperation(0x0004);
}

void psxCardCallbackFailed() {
  g_flags[kPsxCardOutcomeFailed] = 1;
  completeOperation(0x8000);
}

void psxCardCallbackTimeout() {
  g_flags[kPsxCardOutcomeTimeout] = 1;
  completeOperation(0x0100);
}

void psxCardCallbackNewCard() {
  g_flags[kPsxCardOutcomeNewCard] = 1;
  completeOperation(0x2000);
}

void psxCardCallbackFifth() {
  g_flags[kPsxCardOutcomeFifth] = 1;
  // DIR-4f again: the reference's fifth handler dispatches on the operation code too.
  completeOperation(0x0200);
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

int32_t psxCardFormat(int32_t unit) {
  // Group 4's, and unread. DIR-5c keeps auto-format off, so nothing reaches this unless
  // A0(ADh) turned it on -- and then a failure is the honest answer.
  (void)unit;
  return 0;
}

// -- DIR-12: the device -----------------------------------------------------------------

void psxCardInitDirectoryState() {
  for (int32_t chan = 0; chan < kPsxCardChannels; ++chan) {
    g_operation[chan] = 0;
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

// FILE-2b: the shared do-nothing entry point every unimplemented slot points at. Group
// 3b replaces read and write; group 4 replaces the seven at +0x2C.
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
  // DIR-12a: groups 3b and 4.
  device.read = stub;
  device.write = stub;
  for (auto& reserved : device.reserved2C) {
    reserved = stub;
  }
  device.deinit = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCardDeviceDeinit));
  device.reserved4C = stub;

  psxCardInitDirectoryState();
  // The reference forwards AddDevice's result; nothing analysed reads it, and CON-3's
  // thunk does not return one either.
  psxRomAddDevice(&device);
}

}  // extern "C"
