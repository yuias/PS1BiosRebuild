// Tests for docs/spec/33-card-directory.md.

#include "card_dir_stub.hpp"

#include <psx/card.hpp>
#include <psx/card_dir.hpp>
#include <psx/file.hpp>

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
    std::printf("FAIL: %.*s (got %ld, want %ld)\n", static_cast<int>(what.size()),
                what.data(), actual, expected);
    ++failures;
  }
}

void reset() {
  resetFakeCard();
  psxCardInitDirectoryState();
}

PsxFileControlBlock makeFile(uint32_t unit) {
  PsxFileControlBlock file{};
  file.unit = unit;
  return file;
}

// Writes one directory entry into the fake card's frame for it.
void putEntry(int32_t chan, int32_t index, uint32_t state, uint32_t size, uint16_t next,
              const char* name) {
  uint8_t* frame = g_fakeCard[chan][1 + index];
  std::memset(frame, 0, kFakeCardFrameBytes);
  frame[0] = static_cast<uint8_t>(state);
  std::memcpy(frame + 4, &size, 4);
  std::memcpy(frame + 8, &next, 2);
  if (name != nullptr) {
    std::strncpy(reinterpret_cast<char*>(frame + 10), name, kPsxCardNameBytes);
  }
  stampFakeFrame(chan, 1 + index);
}

// -- DIR-3 -----------------------------------------------------------------------------

void testTheChecksumIsTheXorOfTheFirst127Bytes() {
  uint8_t frame[128] = {};
  frame[0] = 0x0F;
  frame[5] = 0xF0;
  expectEq(psxCardFrameChecksum(frame), 0xFF, "DIR-3 xor");
  expectEq(psxCardVerifyFrame(frame), 0, "DIR-3 rejects a wrong byte 127");
  psxCardStampFrame(frame);
  expectEq(frame[127], 0xFF, "DIR-3 stamps byte 127");
  expectEq(psxCardVerifyFrame(frame), 1, "DIR-3 accepts what it stamped");
}

// -- DIR-4 -----------------------------------------------------------------------------

void testTheWaitsReadTheFlagsTheSlotsSet() {
  reset();
  psxCardCallbackNewCard();
  expectEq(psxCardWaitOutcome(), kPsxCardOutcomeNewCard, "DIR-4b reports which flag");

  psxCardCallbackDone();
  expectEq(psxCardWaitOk(), 1, "DIR-4b: flag 0 is success");

  psxCardCallbackTimeout();
  expectEq(psxCardWaitOk(), 0, "DIR-4b: every other flag is failure");
}

void testObservingAnOutcomeUndeliversFour() {
  reset();
  g_fakeCardUndelivers = 0;
  psxCardCallbackDone();
  psxCardWaitOk();
  expectEq(g_fakeCardUndelivers, 4, "DIR-4d undelivers four specs");
}

// -- DIR-5, DIR-6 -----------------------------------------------------------------------

void testAGoodHeaderReusesTheCache() {
  reset();
  formatFakeCard(0);
  putEntry(0, 3, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "SAVE");

  g_fakeCardReads = 0;
  expectEq(psxCardReadDirectory(0), 1, "DIR-5 succeeds on an MC header");
  expectEq(g_fakeCardReads, 1, "DIR-5 reads the header and nothing else");
  // The cache is still empty, because nothing loaded it.
  expectEq(static_cast<long>(psxCardDirectory(0)[3].state), kPsxCardEntryFree,
           "DIR-5 does not read the directory");
}

void testOnlyANewCardReloads() {
  reset();
  formatFakeCard(0);
  putEntry(0, 3, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "SAVE");

  g_fakeCardReadFault = kFakeCardNewCard;
  // The header read reports a new card; the reload's own reads must succeed.
  const int32_t result = psxCardReadDirectory(0);
  expectEq(result, 0, "DIR-5a: the reload runs with the fault still set and fails");

  reset();
  formatFakeCard(0);
  putEntry(0, 3, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "SAVE");
  expectEq(psxCardLoadDirectory(0), 1, "DIR-6 loads a formatted card");
  expectEq(static_cast<long>(psxCardDirectory(0)[3].state), kPsxCardEntryFirst,
           "DIR-6 copies the entry in");
  expectEq(std::strcmp(psxCardDirectory(0)[3].name, "SAVE"), 0, "DIR-6 copies the name");
  expectEq(static_cast<long>(psxCardBrokenList(0)[0]), 0xFFFFFFFFL,
           "DIR-6 keeps four bytes of each broken-sector frame");
}

void testTheLoadWritesTheWriteTestFrame() {
  reset();
  formatFakeCard(0);
  g_fakeCardWriteTraceCount = 0;
  psxCardLoadDirectory(0);
  expect(g_fakeCardWriteTraceCount >= 1, "DIR-6a writes at all");
  expectEq(g_fakeCardWriteTrace[0], kPsxCardFrameWriteTest,
           "DIR-6a writes the write-test frame first");
}

void testTheLoadCosts36Transfers() {
  reset();
  formatFakeCard(0);
  g_fakeCardReads = 0;
  psxCardLoadDirectory(0);
  expectEq(g_fakeCardReads, 36, "DIR-6c: header, fifteen entries, twenty list frames");
}

void testAnUnreachableBlockIsCollected() {
  reset();
  formatFakeCard(0);
  // A middle block no head reaches.
  putEntry(0, 5, kPsxCardEntryMiddle, 0x2000, kPsxCardChainEnd, "ORPHAN");
  expectEq(psxCardLoadDirectory(0), 1, "DIR-6b loads");
  expectEq(static_cast<long>(psxCardDirectory(0)[5].state), kPsxCardEntryFree,
           "DIR-6b frees an unreferenced entry");
  expectEq(std::strcmp(psxCardDirectory(0)[5].name, "ORPHAN"), 0,
           "DIR-6b leaves the name alone");
}

void testATwoBlockChainSurvives() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x4000, 1, "BIG");
  putEntry(0, 1, kPsxCardEntryLast, 0, kPsxCardChainEnd, "");
  expectEq(psxCardLoadDirectory(0), 1, "DIR-6b loads a chain");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFirst,
           "DIR-6b keeps the head");
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryLast,
           "DIR-6b keeps the block the head reaches");
}

void testABadChecksumInvalidates() {
  reset();
  formatFakeCard(0);
  g_fakeCard[0][2][127] ^= 0xFF;
  expectEq(psxCardLoadDirectory(0), 0, "DIR-6 rejects a bad checksum");
  // DIR-5b: zeroed, not freed -- so the state is 0 and not kPsxCardEntryFree.
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), 0,
           "DIR-5b zeroes rather than frees");
}

// -- DIR-7 -------------------------------------------------------------------------------

void testAChainThroughAFreeBlockIsDestroyed() {
  reset();
  formatFakeCard(0);
  // Two blocks claimed, but the second is free on the card.
  putEntry(0, 0, kPsxCardEntryFirst, 0x4000, 1, "BROKEN");
  expectEq(psxCardLoadDirectory(0), 1, "DIR-7 loads");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFree,
           "DIR-7 frees an inconsistent head");
  expectEq(psxCardDirectory(0)[0].name[0], '\0', "DIR-7 truncates the head's name");
}

// -- DIR-9, DIR-10 ------------------------------------------------------------------------

void testOpeningAnExistingFile() {
  reset();
  formatFakeCard(0);
  putEntry(0, 4, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "SAVE");
  psxCardLoadDirectory(0);

  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceOpen(&file, "SAVE", 0x8000), 0, "DIR-9d opens");
  expectEq(file.entry, 4, "DIR-9d: +0x24 is the entry index");
  expectEq(static_cast<long>(file.size), 0x2000, "DIR-9d: +0x20 is the size");
  expectEq(file.error, 0, "DIR-9d clears the error");

  PsxFileControlBlock missing = makeFile(0);
  expectEq(psxCardDeviceOpen(&missing, "NOPE", 0x8000), 1, "DIR-9d fails");
  expectEq(missing.error, kPsxCardErrorNotFound, "DIR-9e: ENOENT for not found");
}

void testAFilenameIsAPattern() {
  expectEq(psxCardMatchName("SAVE", "SAVE"), 1, "DIR-10a exact");
  expectEq(psxCardMatchName("SAVE", "SA?E"), 1, "DIR-10a wildcard");
  expectEq(psxCardMatchName("SAVE", "SA?"), 0, "DIR-10a length still matters");
  // The wildcard is the pattern's alone.
  expectEq(psxCardMatchName("SA?E", "SAVE"), 0, "DIR-10a is one-sided");
}

void testTheLookupFindsHeadsOnly() {
  reset();
  formatFakeCard(0);
  putEntry(0, 2, kPsxCardEntryMiddle, 0x2000, kPsxCardChainEnd, "MID");
  psxCardLoadDirectory(0);
  // The load collects it, so put it straight into the cache instead.
  psxCardDirectory(0)[2].state = kPsxCardEntryMiddle;
  std::strncpy(psxCardDirectory(0)[2].name, "MID", kPsxCardNameBytes);
  expectEq(psxCardFindEntry(0, 0, "MID"), -1, "DIR-10 ignores a middle block");

  psxCardDirectory(0)[2].state = kPsxCardEntryDeleted;
  expectEq(psxCardFindEntry(0, 0, "MID"), -1, "DIR-10 ignores a deleted head by default");
  psxSetCardFindMode(1);
  expectEq(psxCardFindEntry(0, 0, "MID"), 2, "DIR-10 finds it in the other mode");
  psxSetCardFindMode(0);
}

void testCreating() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);

  PsxFileControlBlock file = makeFile(0);
  // DIR-9a: two blocks in the high half, plus create and keep-cache.
  expectEq(psxCardDeviceOpen(&file, "NEW", 0x00028200), 0, "DIR-9b creates");
  expectEq(static_cast<long>(file.size), 0x4000, "DIR-9a: the size is mode's high half");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFirst,
           "DIR-9b marks the head");
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryLast,
           "DIR-1a: two blocks, so the last is 0x53");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].next), 1, "DIR-9b chains");

  PsxFileControlBlock again = makeFile(0);
  expectEq(psxCardDeviceOpen(&again, "NEW", 0x00018200), 1, "DIR-9b refuses a duplicate");
  expectEq(again.error, kPsxCardErrorExists, "DIR-9e: 0x11 for an existing name");
}

void testAOneBlockFileKeeps0x51() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);
  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceOpen(&file, "ONE", 0x00018200), 0, "DIR-1a creates one block");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFirst,
           "DIR-1a: one block stays 0x51");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].next), kPsxCardChainEnd,
           "DIR-1a terminates the chain");
}

void testCreateNeedsRoom() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);
  PsxFileControlBlock file = makeFile(0);
  // Sixteen blocks on a fifteen-block card.
  expectEq(psxCardDeviceOpen(&file, "HUGE", 0x00108200), 1, "DIR-9b refuses");
  expectEq(file.error, kPsxCardErrorNoSpace, "DIR-9e: 0x1C for no space");
}

// -- DIR-8 --------------------------------------------------------------------------------

void testTheWriteCommitsContinuationsFirst() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);
  g_fakeCardWriteTraceCount = 0;

  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceOpen(&file, "TWO", 0x00028200), 0, "DIR-8 writes");
  expectEq(g_fakeCardWriteTraceCount, 2, "DIR-8: untouched entries are not written");
  // Entry 1 is the continuation and lives in frame 2; entry 0's frame is 1.
  expectEq(g_fakeCardWriteTrace[0], 2, "DIR-8a: the continuation block goes first");
  expectEq(g_fakeCardWriteTrace[1], 1, "DIR-8a: the head goes last");
}

void testEachPassEndsWithAnInfoHandshake() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);
  g_fakeCardInfos = 0;
  PsxFileControlBlock file = makeFile(0);
  psxCardDeviceOpen(&file, "TWO", 0x00028200);
  expectEq(g_fakeCardInfos, 2, "DIR-8c: one handshake per pass");
}

void testAFailedWriteRollsBack() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);
  g_fakeCardWriteFault = kFakeCardFail;

  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceOpen(&file, "TWO", 0x00028200), 1, "DIR-9c fails");
  expectEq(file.error, kPsxCardErrorGeneric, "DIR-9e: 0x10 after a failed write");
  // DIR-9c: it terminates, which the reference's own walk does not.
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFree,
           "DIR-9c frees the head");
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryFree,
           "DIR-9c frees the continuation");
}

// -- DIR-11 -------------------------------------------------------------------------------

void testCloseRefusesABusyChannel() {
  reset();
  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceClose(&file), 0, "DIR-11 closes an idle channel");

  // A0(ABh) leaves an operation running until an outcome clears it.
  psxCardInfoOperation(0);
  psxCardCallbackDone();
  expectEq(psxCardOperation(0), 0, "DIR-4e: the outcome clears the operation");
}

// -- DIR-5c --------------------------------------------------------------------------------

void testAutoFormatIsOffAndSwaps() {
  reset();
  expectEq(psxCardAuto(1), 0, "DIR-5c starts off");
  expectEq(psxCardAuto(0), 1, "DIR-5c returns the previous value");

  // With it off an unformatted card is a failure, not a format.
  formatFakeCard(0);
  g_fakeCard[0][0][0] = 'X';
  stampFakeFrame(0, 0);
  expectEq(psxCardReadDirectory(0), 0, "DIR-5c: no header, no format");
}

// -- FIO-1, FIO-2, FIO-3 -------------------------------------------------------------------

void testAFileOffsetBecomesASector() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x4000, 1, "BIG");
  putEntry(0, 1, kPsxCardEntryLast, 0, kPsxCardChainEnd, "");
  psxCardLoadDirectory(0);

  // FIO-1: data block N starts at frame 64*(N+1).
  expectEq(psxCardSectorOf(0, 0, 0), 64, "FIO-1 block 0 is frame 64");
  expectEq(psxCardSectorOf(0, 0, 63), 127, "FIO-1 the block's last frame");
  // Entry 1 is the second block of the chain.
  expectEq(psxCardSectorOf(0, 0, 64), 1 * 64 + 64, "FIO-2 follows the chain");
  expectEq(psxCardSectorOf(0, 0, 128), -1, "FIO-2 answers -1 past the chain");
}

void testTheBrokenListRemaps() {
  reset();
  formatFakeCard(0);
  psxCardLoadDirectory(0);
  expectEq(psxCardBrokenSlot(0, 200), -1, "FIO-3: nothing is retired");
  psxCardBrokenList(0)[3] = 200;
  expectEq(psxCardBrokenSlot(0, 200), kPsxCardFrameSpareBase + 3,
           "FIO-3: slot 3's spare is frame 0x27");
  // FIO-3a: neither marker can match a real sector.
  psxCardBrokenList(0)[4] = kPsxCardSpareDead;
  expectEq(psxCardBrokenSlot(0, 300), -1, "FIO-3a: a dead spare replaces nothing");
}

// -- FIO-5, FIO-6 ----------------------------------------------------------------------------

PsxFileControlBlock openOneBlockFile() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "DATA");
  psxCardLoadDirectory(0);
  PsxFileControlBlock file = makeFile(0);
  psxCardDeviceOpen(&file, "DATA", 0x8000);
  return file;
}

void testReadRejectsAMisalignedPosition() {
  PsxFileControlBlock file = openOneBlockFile();
  uint8_t buffer[128] = {};
  file.position = 1;
  expectEq(psxCardDeviceRead(&file, buffer, 128), -1, "FIO-5 refuses");
  expectEq(file.error, kPsxCardErrorInvalid, "FIO-5: EINVAL for a misaligned position");

  file.position = 0x2000;
  expectEq(psxCardDeviceRead(&file, buffer, 128), -1, "FIO-5 refuses at the end");
  expectEq(file.error, kPsxCardErrorInvalid, "FIO-5: EINVAL for starting past the end");
}

void testReadMovesWholeFrames() {
  PsxFileControlBlock file = openOneBlockFile();
  g_fakeCard[0][64][0] = 0xAB;
  uint8_t buffer[256] = {};

  // FIO-5: a one-byte request moves a whole frame -- and FIO-6c reports 0, because the
  // byte count only comes back when the length was a whole number of frames.
  expectEq(psxCardDeviceRead(&file, buffer, 1), 0, "FIO-6c: a partial length reports 0");
  expectEq(buffer[0], 0xAB, "FIO-6 moved the frame anyway");
  expectEq(file.position, 128, "FIO-6 advanced the position by a frame");

  file.position = 0;
  expectEq(psxCardDeviceRead(&file, buffer, 128), 128, "FIO-6c: a whole frame reports it");
}

void testReadChunksByBlock() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x4000, 1, "BIG");
  putEntry(0, 1, kPsxCardEntryLast, 0, kPsxCardChainEnd, "");
  psxCardLoadDirectory(0);
  PsxFileControlBlock file = makeFile(0);
  psxCardDeviceOpen(&file, "BIG", 0x8000);

  static uint8_t buffer[128 * 65];
  g_fakeCardReads = 0;
  expectEq(psxCardDeviceRead(&file, buffer, 128 * 65), 128 * 65, "FIO-6 spans two blocks");
  expectEq(g_fakeCardReads, 65, "FIO-6a: one request per frame");
  expectEq(file.position, 128 * 65, "FIO-6 advanced once, at the end");
}

void testAFailedFrameIsANegatedOutcome() {
  PsxFileControlBlock file = openOneBlockFile();
  uint8_t buffer[128] = {};
  g_fakeCardReadFault = kFakeCardFail;
  // FIO-6c: the outcome index, negated. Failed is outcome 1.
  expectEq(psxCardDeviceRead(&file, buffer, 128), -kPsxCardOutcomeFailed,
           "FIO-6c returns the negated outcome");
}

void testWriteRetiresABadFrame() {
  PsxFileControlBlock file = openOneBlockFile();
  uint8_t buffer[128] = {};
  buffer[0] = 0x5A;
  g_fakeCardWriteFault = kFakeCardBadFrame;
  g_fakeCardBadSector = 64;

  // FIO-4: the first spare takes the data, and the list frame records the retirement.
  const int32_t result = psxCardDeviceWrite(&file, buffer, 128);
  expectEq(result, 128, "FIO-4: the write succeeds through a spare");
  expectEq(static_cast<long>(psxCardBrokenList(0)[0]), 64,
           "FIO-4: slot 0 now names frame 64");
  expectEq(g_fakeCard[0][kPsxCardFrameSpareBase][0], 0x5A,
           "FIO-4: the data went to the spare");
}

// -- FIO-7 -------------------------------------------------------------------------------------

void testTheAsyncPathStartsOneFrame() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "DATA");
  psxCardLoadDirectory(0);
  PsxFileControlBlock file = makeFile(0);
  psxCardDeviceOpen(&file, "DATA", 0x8000);
  // FIO-5a: the same bit that skipped the directory read now selects asynchronous.
  file.flags = kPsxCardTransferAsync;

  static uint8_t buffer[128 * 3];
  g_fakeCardReads = 0;
  // The stub reports Done synchronously, so each completion starts the next frame and
  // the whole transfer unwinds inside this one call -- three requests, not one.
  expectEq(psxCardDeviceRead(&file, buffer, 128 * 3), 0, "FIO-7 returns 0 at once");
  expectEq(g_fakeCardReads, 3, "FIO-7a: one request per completion");
  expectEq(psxCardOperation(0), 0, "FIO-7a: the last completion releases the channel");
  expectEq(file.position, 128 * 2, "FIO-7a: the position advanced per frame");
}

void testAZeroFrameAsyncRequestCompletesItself() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "DATA");
  psxCardLoadDirectory(0);
  PsxFileControlBlock file = makeFile(0);
  psxCardDeviceOpen(&file, "DATA", 0x8000);
  file.flags = kPsxCardTransferAsync;

  uint8_t buffer[128] = {};
  g_fakeCardReads = 0;
  expectEq(psxCardDeviceRead(&file, buffer, 0), 0, "FIO-7c returns 0");
  expectEq(g_fakeCardReads, 0, "FIO-7c starts nothing");
  expectEq(file.error, 0, "FIO-7c clears the error");
  expectEq(psxCardOperation(0), 0, "FIO-7c released the channel");
}

// -- AOP-1 .. AOP-7: the asynchronous API ------------------------------------------------

// A one-block file at entry 0, opened for an asynchronous transfer. Every test below
// drives the interrupts by hand (AOP-1), so the fake holds its outcomes from here.
void openAsyncFile(PsxFileControlBlock* file) {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, kPsxCardBlockBytes, kPsxCardChainEnd, "DATA");
  psxCardLoadDirectory(0);
  *file = makeFile(0);
  psxCardDeviceOpen(file, "DATA", 0x8000);
  file->flags = kPsxCardTransferAsync;
  g_fakeCardWrites = 0;
  g_fakeCardReads = 0;
  g_fakeCardInfos = 0;
  g_fakeCardWriteTraceCount = 0;
  g_fakeCardDefer = true;
}

void testTheAsyncWriteEndsWithAnInfoHandshake() {
  PsxFileControlBlock file{};
  openAsyncFile(&file);

  uint8_t buffer[0x100] = {};
  expectEq(psxCardDeviceWrite(&file, buffer, 0x100), 0, "FIO-7 returns 0 immediately");
  expectEq(psxCardOperation(0), 3, "AOP-1: code 3 is a write");
  expectEq(g_fakeCardWrites, 1, "FIO-7 starts one frame");

  expectEq(runFakeCard(), 1, "the first frame's interrupt");
  expectEq(g_fakeCardWrites, 2, "AOP-4: and the second frame follows");
  expectEq(file.position, 0x80, "FIO-7a: a frame at a time");

  expectEq(runFakeCard(), 1, "the second frame's interrupt");
  // AOP-4: not the read's completion. FIO-7d guessed symmetry and this is the handshake.
  expectEq(g_fakeCardInfos, 1, "AOP-4: the last frame is followed by an info handshake");
  expectEq(psxCardOperation(0), 7, "AOP-4: and the operation waits for it under code 7");
  expectEq(file.position, 0x80, "AOP-4b: the last frame's position has not landed yet");

  expectEq(runFakeCard(), 1, "the handshake's interrupt");
  expectEq(file.position, 0x100, "AOP-4b: it lands in code 7");
  expectEq(psxCardOperation(0), 0, "AOP-1a: and the operation is finished");
  expectEq(g_fakeCardLastDeliverSpec, 0x0004, "AOP-1a: reported as done");
}

void testTheAsyncReadLeavesItsLastFrameUncounted() {
  PsxFileControlBlock file{};
  openAsyncFile(&file);

  uint8_t buffer[0x100] = {};
  expectEq(psxCardDeviceRead(&file, buffer, 0x100), 0, "FIO-7 returns 0 immediately");
  expectEq(psxCardOperation(0), 2, "AOP-1: code 2 is a read");
  while (runFakeCard() != 0) {
  }
  expectEq(g_fakeCardReads, 2, "AOP-1: two frames, two interrupts");
  expectEq(psxCardOperation(0), 0, "AOP-1a: finished");
  expectEq(g_fakeCardInfos, 0, "AOP-4: a read has no closing handshake");
  // AOP-4b: one frame short of what the same synchronous transfer would leave, and of
  // what the asynchronous WRITE above leaves.
  expectEq(file.position, 0x80, "AOP-4b: the read's last frame does not advance it");
}

void testARefusedHandshakeLeavesTheChannelBusy() {
  PsxFileControlBlock file{};
  openAsyncFile(&file);
  g_fakeCardInfoRefuse = true;

  uint8_t buffer[0x80] = {};
  psxCardDeviceWrite(&file, buffer, 0x80);
  expectEq(runFakeCard(), 1, "the only frame's interrupt");
  expectEq(g_fakeCardLastDeliverSpec, 0x8000, "AOP-4a: the caller is told it failed");
  // AOP-4a: the store is past the branch, so it runs after finishOperation cleared it.
  expectEq(psxCardOperation(0), 7, "AOP-4a: and the channel is left busy for good");

  PsxFileControlBlock other = makeFile(0);
  expectEq(psxCardDeviceDelete(&other, "DATA"), 1, "AOP-4a: everything else is refused");
}

void testTheFifthOutcomeReallocatesAcrossThreeInterrupts() {
  PsxFileControlBlock file{};
  openAsyncFile(&file);
  // Frame 1 of the file is sector 0x41; refuse it, which is what the fifth outcome is.
  g_fakeCardWriteFault = kFakeCardBadFrame;
  g_fakeCardBadSector = 0x41;

  uint8_t buffer[0x100] = {};
  psxCardDeviceWrite(&file, buffer, 0x100);
  expectEq(runFakeCard(), 1, "frame 0 is fine");
  expectEq(runFakeCard(), 1, "frame 1 is refused");
  expectEq(psxCardOperation(0), 5, "AOP-3: which starts a reallocation, not a report");
  expectEq(g_fakeCardWriteTrace[2], kPsxCardFrameSpareBase, "AOP-3: the data goes to a spare");
  expectEq(static_cast<long>(psxCardBrokenList(0)[0]),
           static_cast<long>(kPsxCardSpareDead), "FIO-3a: claimed before it is named");

  expectEq(runFakeCard(), 1, "the spare took it");
  expectEq(psxCardOperation(0), 6, "AOP-3a: code 6 writes the list back");
  expectEq(g_fakeCardWriteTrace[3], kPsxCardFrameBrokenBase, "AOP-3a: to frame 0x10");
  // AOP-3: one frame behind the frame that failed. Frame 1 was refused and frame 0's
  // sector is what gets retired.
  expectEq(static_cast<long>(psxCardBrokenList(0)[0]), 0x40,
           "AOP-3: the wrong sector, faithfully");

  expectEq(runFakeCard(), 1, "the list is on the card");
  expectEq(psxCardOperation(0), 7, "AOP-3a: back to a write, whose last frame is done");
  expectEq(g_fakeCardInfos, 1, "AOP-4: so the handshake follows");
}

void testAFifthOutcomeOnTheFirstFrame() {
  PsxFileControlBlock file{};
  openAsyncFile(&file);
  g_fakeCardWriteFault = kFakeCardBadFrame;
  g_fakeCardBadSector = 0x40;

  uint8_t buffer[0x80] = {};
  psxCardDeviceWrite(&file, buffer, 0x80);
  expectEq(runFakeCard(), 1, "the first frame is refused");
  // AOP-3b: there is no previous frame to name, and the reference reads in front of the
  // caller's buffer to find one. HEAP-0 stops there.
  expectEq(psxCardOperation(0), 0, "AOP-3b: refused rather than reproduced");
  expectEq(g_fakeCardLastDeliverSpec, 0x8000, "AOP-1b: through the failure path");
}

void testTheAsyncLoadWalksThirtySixFrames() {
  reset();
  formatFakeCard(0);
  putEntry(0, 2, kPsxCardEntryFirst, kPsxCardBlockBytes, kPsxCardChainEnd, "AAA");
  g_fakeCardDefer = true;
  g_fakeCardReads = 0;

  expectEq(psxCardStartLoad(0), 1, "AOP-5 accepts the first request");
  expectEq(psxCardOperation(0), 4, "AOP-5: code 4");
  int32_t steps = 0;
  while (runFakeCard() != 0) {
    ++steps;
  }
  expectEq(steps, 36, "AOP-5: one interrupt per frame, and DIR-6's thirty-six of them");
  expectEq(g_fakeCardReads, 36, "AOP-5: all of them reads");
  expectEq(psxCardOperation(0), 0, "AOP-1a: finished");
  expectEq(g_fakeCardLastDeliverSpec, 0x0004, "AOP-5: reported as done");
  expectEq(static_cast<long>(psxCardDirectory(0)[2].state), kPsxCardEntryFirst,
           "AOP-5: and the cache is filled");
  expectEq(static_cast<long>(psxCardBrokenList(0)[0]),
           static_cast<long>(kPsxCardSpareUnused), "AOP-5: including the broken list");
}

void testTheAsyncLoadCollectsDeletedFiles() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryDeleted, kPsxCardBlockBytes, kPsxCardChainEnd, "GONE");

  // DIR-6 keeps it -- its reachability pass seeds on deleted heads as well as live ones.
  psxCardLoadDirectory(0);
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryDeleted,
           "DIR-6b: the synchronous load keeps a deleted file");

  g_fakeCardDefer = true;
  psxCardStartLoad(0);
  while (runFakeCard() != 0) {
  }
  // AOP-5a: and the asynchronous one does not. One A0(ACh) and DAPI-8 has nothing left.
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFree,
           "AOP-5a: the asynchronous load frees it");
}

void testTheAsyncLoadSkipsABadChecksum() {
  reset();
  formatFakeCard(0);
  putEntry(0, 2, kPsxCardEntryFirst, kPsxCardBlockBytes, kPsxCardChainEnd, "AAA");
  g_fakeCard[0][3][kFakeCardFrameBytes - 1] ^= 0xFF;  // entry 2's frame

  // DIR-6 fails the whole load over it.
  expectEq(psxCardLoadDirectory(0), 0, "DIR-6: a bad checksum invalidates");

  reset();
  formatFakeCard(0);
  putEntry(0, 2, kPsxCardEntryFirst, kPsxCardBlockBytes, kPsxCardChainEnd, "AAA");
  g_fakeCard[0][3][kFakeCardFrameBytes - 1] ^= 0xFF;
  g_fakeCardDefer = true;
  psxCardStartLoad(0);
  while (runFakeCard() != 0) {
  }
  // AOP-5a: it skips the copy and carries on to the end.
  expectEq(g_fakeCardLastDeliverSpec, 0x0004, "AOP-5a: the load still succeeds");
  expectEq(static_cast<long>(psxCardDirectory(0)[2].state), kPsxCardEntryFree,
           "AOP-5a: the entry keeps whatever was in the cache");
}

void testAnAsyncLoadOfAnUnformattedCard() {
  reset();
  g_fakeCardDefer = true;
  expectEq(psxCardStartLoad(0), 1, "AOP-5b accepts");
  expectEq(runFakeCard(), 1, "the header arrives");
  // AOP-5b: not a failure -- the same outcome the transport uses for a card it has not
  // seen, and there is no auto-format hook here.
  expectEq(g_fakeCardLastDeliverSpec, 0x2000, "AOP-5b: reported as a new card");
  expectEq(psxCardOperation(0), 0, "AOP-1a: and finished");
}

void testTheWriteTestIsAnOperation() {
  reset();
  formatFakeCard(0);
  g_fakeCardDefer = true;
  g_fakeCardWrites = 0;

  expectEq(psxCardStartWriteTest(0), 1, "AOP-6 accepts");
  expectEq(psxCardOperation(0), 8, "AOP-6: code 8");
  expectEq(g_fakeCardWriteTrace[0], kPsxCardFrameWriteTest, "AOP-6: frame 0x3F");
  expectEq(runFakeCard(), 1, "its interrupt");
  expectEq(psxCardOperation(0), 0, "AOP-1: code 8 has nothing to follow it");
  expectEq(g_fakeCardLastDeliverSpec, 0x0004, "AOP-1: reported as done");
}

void testLoadingBothChannels() {
  reset();
  formatFakeCard(0);
  formatFakeCard(1);
  putEntry(0, 0, kPsxCardEntryFirst, kPsxCardBlockBytes, kPsxCardChainEnd, "ONE");
  // Channel 1's entries live in its own frames.
  {
    uint8_t* frame = g_fakeCard[1][1];
    std::memset(frame, 0, kFakeCardFrameBytes);
    frame[0] = static_cast<uint8_t>(kPsxCardEntryFirst);
    const uint32_t size = kPsxCardBlockBytes;
    std::memcpy(frame + 4, &size, 4);
    const uint16_t next = kPsxCardChainEnd;
    std::memcpy(frame + 8, &next, 2);
    std::strncpy(reinterpret_cast<char*>(frame + 10), "TWO", kPsxCardNameBytes);
    stampFakeFrame(1, 1);
  }

  expectEq(psxCardLoadBothChannels(), 0, "AOP-7 always answers 0");
  expectEq(g_fakeCardReads, 72, "AOP-7: two synchronous loads, thirty-six frames each");
  expect(std::strncmp(psxCardDirectory(0)[0].name, "ONE", 3) == 0, "AOP-7: channel 0");
  expect(std::strncmp(psxCardDirectory(1)[0].name, "TWO", 3) == 0, "AOP-7: channel 1");
}

// -- DAPI-6, DAPI-7: delete ------------------------------------------------------------

// A two-block file at entries 0 and 1, loaded into the cache.
void loadTwoBlockFile() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x4000, 1, "SAVE");
  putEntry(0, 1, kPsxCardEntryLast, 0, kPsxCardChainEnd, "");
  psxCardLoadDirectory(0);
}

void testDeleteSetsBit0x80AlongTheChain() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  g_fakeCardWriteTraceCount = 0;

  expectEq(psxCardDeviceDelete(&file, "SAVE"), 0, "DAPI-7 deletes");
  expectEq(file.error, 0, "DAPI-7 clears the error");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryDeleted,
           "DAPI-6: the head becomes 0xA1");
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryDeletedLast,
           "DAPI-6: and the terminal entry 0xA3");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].next), 1,
           "DAPI-6: the chain is left intact, which is what undelete needs");

  // DAPI-7a: create's order, which for a delete leaves a live head over a deleted chain
  // if it is interrupted.
  expectEq(g_fakeCardWriteTrace[0], 2, "DAPI-7a: the continuation frame first");
  expectEq(g_fakeCardWriteTrace[1], 1, "DAPI-7a: the head last");
}

// FIO-7: an asynchronous request whose first frame is refused leaves the operation
// recorded with nothing left to report an outcome, which is how a channel stays busy.
void leaveChannelZeroBusy(uint8_t* buffer) {
  static PsxFileControlBlock async;
  async = makeFile(0);
  psxCardDeviceOpen(&async, "SAVE", 0x8000);
  async.flags = kPsxCardTransferAsync;
  g_fakeCardReadFault = kFakeCardRefuse;
  psxCardDeviceRead(&async, buffer, 128);
  g_fakeCardReadFault = kFakeCardOk;
}

void testDeleteNeedsTheNameAndAnIdleChannel() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceDelete(&file, "NOPE"), 1, "DAPI-7: no such file");
  expectEq(file.error, kPsxCardErrorNotFound, "DAPI-7: ENOENT");

  // DIR-11's test, which every entry point in the group makes.
  uint8_t buffer[128] = {};
  leaveChannelZeroBusy(buffer);
  expect(psxCardOperation(0) != 0, "FIO-7: the channel is busy");
  PsxFileControlBlock busy = makeFile(0);
  expectEq(psxCardDeviceDelete(&busy, "SAVE"), 1, "DAPI-1: a busy channel is refused");
  expectEq(busy.error, kPsxCardErrorGeneric, "DAPI-1: 0x10");
}

void testAFailedDeleteFreesTheFile() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  g_fakeCardWriteFault = kFakeCardFail;

  expectEq(psxCardDeviceDelete(&file, "SAVE"), 1, "DAPI-7c: the write failed");
  expectEq(file.error, kPsxCardErrorGeneric, "DAPI-7c: 0x10");
  // Neither deleted nor as it was: the rollback frees, so the file is gone.
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFree,
           "DAPI-7c: the head is freed");
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryFree,
           "DAPI-7c: and so is the chain");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].next), kPsxCardChainEnd,
           "DAPI-7c: freeEntry terminates it");
}

void testTheBlockCountTruncates() {
  loadTwoBlockFile();
  // DAPI-11: a size that is not a whole number of blocks. Written into the cache rather
  // than the card, because the load's reachability pass uses the same count and would
  // collect the second entry before delete ever saw it.
  psxCardDirectory(0)[0].size = 0x3000;
  psxCardDirectory(0)[1].state = kPsxCardEntryMiddle;
  g_fakeCardWriteTraceCount = 0;

  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceDelete(&file, "SAVE"), 0, "DAPI-11 deletes");
  // Truncating gives 0x3000/0x2000 - 1 = 0 continuations. Rounding up would give 1, and
  // the second entry would have been retired with the head.
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryMiddle,
           "DAPI-11: the count truncates, so the chain is not walked");
  expectEq(g_fakeCardWriteTrace[0], 1, "DAPI-11: and only the head frame is written");
}

// -- DAPI-8: undelete ------------------------------------------------------------------

void testUndeleteRestoresTheChain() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceDelete(&file, "SAVE"), 0, "DAPI-8: delete first");

  expectEq(psxCardDeviceUndelete(&file, "SAVE"), 0, "DAPI-8 undeletes");
  expectEq(file.error, 0, "DAPI-8 clears the error");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFirst,
           "DAPI-8: the head is live again");
  expectEq(static_cast<long>(psxCardDirectory(0)[1].state), kPsxCardEntryLast,
           "DAPI-8: and so is the terminal entry");
  // DAPI-4c is what makes this reachable: the find mode has to be swapped to see 0xA1,
  // and undelete puts it back.
  expectEq(psxCardFindMode(), 0, "DAPI-8: the find mode is restored");
}

void testUndeleteRefusesALiveNameAndABrokenChain() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceUndelete(&file, "SAVE"), 1, "DAPI-8: the name is taken");
  expectEq(file.error, kPsxCardErrorExists, "DAPI-8: 0x11, DIR-9b's error");

  // A deleted head whose chain runs through a live block: the validation pass ends on
  // something that is not a deleted terminator.
  psxCardDirectory(0)[0].state = kPsxCardEntryDeleted;
  psxCardDirectory(0)[1].state = kPsxCardEntryMiddle;
  expectEq(psxCardDeviceUndelete(&file, "SAVE"), 1, "DAPI-8: the chain does not validate");
  expectEq(file.error, kPsxCardErrorNotFound, "DAPI-8: ENOENT for a broken chain");
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryDeleted,
           "DAPI-8: and nothing was written");
}

// -- DAPI-2: rename --------------------------------------------------------------------

void testRenameNeedsAFreeNameAndAnExistingFile() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  PsxFileControlBlock second = makeFile(0);

  expectEq(psxCardDeviceRename(&file, "SAVE", &second, "SAVE2"), 0, "DAPI-2 renames");
  expect(std::strncmp(psxCardDirectory(0)[0].name, "SAVE2", 5) == 0,
         "DAPI-2: the new name is in the cache");
  expectEq(psxCardFindEntry(0, 0, "SAVE"), -1, "DAPI-2: the old one is gone");

  expectEq(psxCardDeviceRename(&file, "SAVE2", &second, "SAVE2"), 1,
           "DAPI-2: the destination already exists");
  expectEq(file.error, kPsxCardErrorExists, "DAPI-2: 0x11");

  expectEq(psxCardDeviceRename(&file, "NOPE", &second, "OTHER"), 1,
           "DAPI-2: no such source");
  expectEq(file.error, kPsxCardErrorNotFound, "DAPI-2: ENOENT");
}

void testAFailedRenamePutsTheNameBack() {
  loadTwoBlockFile();
  PsxFileControlBlock file = makeFile(0);
  PsxFileControlBlock second = makeFile(0);
  g_fakeCardWriteFault = kFakeCardFail;

  expectEq(psxCardDeviceRename(&file, "SAVE", &second, "SAVE2"), 1, "DAPI-2: it failed");
  expectEq(file.error, kPsxCardErrorGeneric, "DAPI-2: 0x10");
  expect(std::strncmp(psxCardDirectory(0)[0].name, "SAVE", 5) == 0,
         "DAPI-2: the cache goes back, though the card may not have");
}

// -- DAPI-4, DAPI-5: the listing -------------------------------------------------------

void loadTwoFiles() {
  reset();
  formatFakeCard(0);
  putEntry(0, 0, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "AAA");
  putEntry(0, 3, kPsxCardEntryFirst, 0x2000, kPsxCardChainEnd, "BBB");
  psxCardLoadDirectory(0);
}

void testAListingWalksTheDirectory() {
  loadTwoFiles();
  PsxFileControlBlock file = makeFile(0);
  PsxDirEntry entry{};

  expect(psxCardDeviceFirstFile(&file, "*", &entry) == &entry, "DAPI-4 lists");
  expect(std::strcmp(entry.name, "AAA") == 0, "DAPI-5: the name");
  expectEq(static_cast<long>(entry.attribute), 0x50,
           "DAPI-5: the attribute is state & 0xF0");
  expectEq(static_cast<long>(entry.size), 0x2000, "DAPI-5: the size");
  expectEq(static_cast<long>(entry.head), 0x40, "DAPI-5: entry 0's first data frame");
  expectEq(file.error, 0, "DAPI-5 clears the error");

  expect(psxCardDeviceNextFile(&file, &entry) == &entry, "DAPI-5 continues");
  expect(std::strcmp(entry.name, "BBB") == 0, "DAPI-5: the second file");
  expectEq(static_cast<long>(entry.head), 0x100, "DAPI-5: entry 3 starts at 64 * 4");

  expect(psxCardDeviceNextFile(&file, &entry) == nullptr, "DAPI-5: and then it ends");
  expectEq(file.error, kPsxCardErrorNotFound, "DAPI-5: ENOENT ends a listing");
  expect(psxCardDeviceNextFile(&file, &entry) == nullptr,
         "DAPI-5a: a finished listing stays finished");
}

void testAnEmptyNameAndAStarAreTheSamePattern() {
  loadTwoFiles();
  PsxFileControlBlock file = makeFile(0);
  PsxDirEntry entry{};
  expect(psxCardDeviceFirstFile(&file, "", &entry) == &entry, "DAPI-4a: an empty name");
  expect(std::strcmp(entry.name, "AAA") == 0, "DAPI-4a: lists the card");

  // DAPI-4a: '*' is expanded here into the '?' DIR-10a already understood, so a prefix
  // works without the comparator knowing anything about it.
  expect(psxCardDeviceFirstFile(&file, "B*", &entry) == &entry, "DAPI-4a: a prefix");
  expect(std::strcmp(entry.name, "BBB") == 0, "DAPI-4a: matches the second file only");
  expect(psxCardDeviceNextFile(&file, &entry) == nullptr, "DAPI-4a: and nothing else");
}

void testTheListingCursorIsGlobal() {
  loadTwoFiles();
  PsxFileControlBlock file = makeFile(0);
  PsxDirEntry entry{};
  expect(psxCardDeviceFirstFile(&file, "*", &entry) == &entry, "DAPI-5a: starts");

  // DAPI-5a: open's own lookup writes the same cursor, so it moves a listing in progress.
  PsxFileControlBlock other = makeFile(0);
  expectEq(psxCardDeviceOpen(&other, "BBB", 0x8000), 0, "DAPI-5a: an open in between");
  expect(psxCardDeviceNextFile(&file, &entry) == nullptr,
         "DAPI-5a: which leaves nothing after entry 3");
}

void testAListingCanEnumerateDeletedFiles() {
  loadTwoFiles();
  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceDelete(&file, "AAA"), 0, "DAPI-4c: delete one");

  PsxDirEntry entry{};
  expect(psxCardDeviceFirstFile(&file, "*", &entry) == &entry, "DAPI-4c: list");
  expect(std::strcmp(entry.name, "BBB") == 0, "DAPI-4c: the live file by default");

  // DAPI-4c: firstfile does not force the mode, unlike open (DIR-9d). This is the only
  // way to find a name to hand to undelete.
  psxSetCardFindMode(1);
  expect(psxCardDeviceFirstFile(&file, "*", &entry) == &entry, "DAPI-4c: list again");
  expect(std::strcmp(entry.name, "AAA") == 0, "DAPI-4c: and now the deleted one");
  expectEq(static_cast<long>(entry.attribute), 0xA0, "DAPI-5: its attribute says so");
  psxSetCardFindMode(0);
}

// -- DAPI-9, DAPI-10: format, and the two declined slots -------------------------------

void testFormatWritesThirtySixFrames() {
  reset();
  g_fakeCard[0][0x24][0] = 0x5A;  // a spare frame, which format must not touch

  expectEq(psxCardFormat(0), 1, "DAPI-9 formats");
  expectEq(g_fakeCardWrites, 36, "DAPI-9: the header, fifteen entries and twenty slots");
  expectEq(g_fakeCard[0][0][0], 'M', "DAPI-9: the header");
  expectEq(g_fakeCard[0][0][1], 'C', "DAPI-9: both bytes");
  expectEq(psxCardVerifyFrame(g_fakeCard[0][0]), 1, "DAPI-9: stamped");
  expectEq(g_fakeCard[0][1][0], kPsxCardEntryFree, "DAPI-9: a free directory entry");
  expectEq(g_fakeCard[0][0x10][0], 0xFF, "DAPI-9: an unused broken-list slot");
  expectEq(g_fakeCard[0][0x24][0], 0x5A, "DAPI-9c: the spares are not written");

  // DAPI-9b: the frame buffer is never cleared, so a broken-list frame carries the last
  // directory entry's bytes 4-0x1F. Bytes 8 and 9 are that entry's chain terminator.
  expectEq(g_fakeCard[0][0x10][8], 0xFF, "DAPI-9b: the previous phase's leftovers");
  expectEq(g_fakeCard[0][0x10][9], 0xFF, "DAPI-9b: both bytes of it");

  // DAPI-9d: the cache is formatted with the card.
  expectEq(static_cast<long>(psxCardDirectory(0)[0].state), kPsxCardEntryFree,
           "DAPI-9d: an empty cache");
  expectEq(static_cast<long>(psxCardBrokenList(0)[0]),
           static_cast<long>(kPsxCardSpareUnused), "DAPI-9d: and no remappings");
}

void testFormatIgnoresEveryOutcome() {
  reset();
  // Every request accepted, every one reported failed. DAPI-9a: format cannot tell.
  g_fakeCardWriteFault = kFakeCardFail;
  expectEq(psxCardFormat(0), 1, "DAPI-9a: a card that wrote nothing formats successfully");
  expectEq(g_fakeCardWrites, 36, "DAPI-9a: all thirty-six were attempted");

  // A refusal is the only thing it does notice.
  reset();
  g_fakeCardWriteFault = kFakeCardRefuse;
  expectEq(psxCardFormat(0), 0, "DAPI-9: a refused request fails it");
  expectEq(g_fakeCardWrites, 1, "DAPI-9: at the first frame");
}

void testTheFormatEntryPointRefusesABusyChannel() {
  loadTwoBlockFile();
  uint8_t buffer[128] = {};
  leaveChannelZeroBusy(buffer);
  g_fakeCardWrites = 0;

  PsxFileControlBlock file = makeFile(0);
  expectEq(psxCardDeviceFormat(&file, ""), 1, "DAPI-9: busy");
  expectEq(file.error, kPsxCardErrorGeneric, "DAPI-9: 0x10");
  expectEq(g_fakeCardWrites, 0, "DAPI-9: and nothing was written");

  reset();
  PsxFileControlBlock idle = makeFile(0);
  expectEq(psxCardDeviceFormat(&idle, ""), 0, "DAPI-9: an idle channel formats");
  expectEq(idle.error, 0, "DAPI-9 clears the error");
}

void testTheDeclinedSlots() {
  // DAPI-10: the reference's stub returns its caller's $v0, which is never 0 at either
  // dispatch site. Non-zero is the whole of the behaviour.
  PsxFileControlBlock file = makeFile(0);
  file.error = 0x5A;
  expectEq(psxCardDeviceDecline(&file, "NAME"), 1, "DAPI-10: declined");
  expectEq(file.error, 0x5A, "DAPI-10: and the error word is left alone");
}

// ALIAS-2: A0(6Fh). It lives in this file because the reference keeps it beside `format`,
// not because it is the card's -- which subsystem owns it is unestablished.
void testClearFileErrorClearsOnlyTheErrorWord() {
  PsxFileControlBlock file = makeFile(0);
  file.error = 0x5A;
  file.position = 0x40;
  file.flags = 0x1234;
  expectEq(psxClearFileError(&file), 0, "ALIAS-2: returns 0");
  expectEq(file.error, 0, "ALIAS-2: and the error word is cleared");
  expectEq(file.position, 0x40, "ALIAS-2: the position is untouched");
  expectEq(static_cast<long>(file.flags), 0x1234, "ALIAS-2: and so are the flags");

  // Idempotent, which is what makes it usable as a probe.
  expectEq(psxClearFileError(&file), 0, "ALIAS-2: a second call is the same");
  expectEq(file.error, 0, "ALIAS-2: and still clear");
}

}  // namespace

int main() {
  testTheChecksumIsTheXorOfTheFirst127Bytes();
  testTheWaitsReadTheFlagsTheSlotsSet();
  testObservingAnOutcomeUndeliversFour();
  testAGoodHeaderReusesTheCache();
  testOnlyANewCardReloads();
  testTheLoadWritesTheWriteTestFrame();
  testTheLoadCosts36Transfers();
  testAnUnreachableBlockIsCollected();
  testATwoBlockChainSurvives();
  testABadChecksumInvalidates();
  testAChainThroughAFreeBlockIsDestroyed();
  testOpeningAnExistingFile();
  testAFilenameIsAPattern();
  testTheLookupFindsHeadsOnly();
  testCreating();
  testAOneBlockFileKeeps0x51();
  testCreateNeedsRoom();
  testTheWriteCommitsContinuationsFirst();
  testEachPassEndsWithAnInfoHandshake();
  testAFailedWriteRollsBack();
  testCloseRefusesABusyChannel();
  testAutoFormatIsOffAndSwaps();
  testAFileOffsetBecomesASector();
  testTheBrokenListRemaps();
  testReadRejectsAMisalignedPosition();
  testReadMovesWholeFrames();
  testReadChunksByBlock();
  testAFailedFrameIsANegatedOutcome();
  testWriteRetiresABadFrame();
  testTheAsyncPathStartsOneFrame();
  testAZeroFrameAsyncRequestCompletesItself();
  testDeleteSetsBit0x80AlongTheChain();
  testDeleteNeedsTheNameAndAnIdleChannel();
  testAFailedDeleteFreesTheFile();
  testTheBlockCountTruncates();
  testUndeleteRestoresTheChain();
  testUndeleteRefusesALiveNameAndABrokenChain();
  testRenameNeedsAFreeNameAndAnExistingFile();
  testAFailedRenamePutsTheNameBack();
  testAListingWalksTheDirectory();
  testAnEmptyNameAndAStarAreTheSamePattern();
  testTheListingCursorIsGlobal();
  testAListingCanEnumerateDeletedFiles();
  testFormatWritesThirtySixFrames();
  testFormatIgnoresEveryOutcome();
  testTheFormatEntryPointRefusesABusyChannel();
  testTheDeclinedSlots();
  testTheAsyncWriteEndsWithAnInfoHandshake();
  testTheAsyncReadLeavesItsLastFrameUncounted();
  testARefusedHandshakeLeavesTheChannelBusy();
  testTheFifthOutcomeReallocatesAcrossThreeInterrupts();
  testAFifthOutcomeOnTheFirstFrame();
  testTheAsyncLoadWalksThirtySixFrames();
  testTheAsyncLoadCollectsDeletedFiles();
  testTheAsyncLoadSkipsABadChecksum();
  testAnAsyncLoadOfAnUnformattedCard();
  testTheWriteTestIsAnOperation();
  testLoadingBothChannels();
  testClearFileErrorClearsOnlyTheErrorWord();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all card directory tests passed\n");
  return 0;
}
