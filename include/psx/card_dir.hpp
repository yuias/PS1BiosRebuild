#pragma once

// The memory card's directory: the "bu" device's open, close and deinit, the two
// directory transfers, and the lookup they share.
//
// Implements docs/spec/33-card-directory.md, which is group 3a of the four
// docs/analysis/32-memory-card-survey.md names.
//
// This is the transport's first client. Nothing here touches the controller port -- it
// queues psxCardRead/psxCardWrite/psxCardInfo and blocks until an outcome arrives.
//
// Four things catch callers out:
//
//   * The waits have no timeout (DIR-4c). Entering one without a started card never
//     returns, because nothing will ever set a flag.
//   * open's third argument carries the file's size (DIR-9a). It is a field, not bits.
//   * A filename is a PATTERN: '?' matches any character (DIR-10a).
//   * A good header reuses the cache (DIR-5). Only the transport reporting a card it has
//     not talked to before reloads the directory.

#include <psx/event.hpp>  // PsxTargetAddr
#include <psx/file.hpp>

#include <stdint.h>

extern "C" {

// -- DIR-1, DIR-2: the format on media -------------------------------------------------

inline constexpr int32_t kPsxCardDirEntries = 15;
inline constexpr int32_t kPsxCardDirEntryBytes = 0x20;
inline constexpr int32_t kPsxCardNameBytes = 0x14;
inline constexpr int32_t kPsxCardBlockBytes = 0x2000;
inline constexpr uint16_t kPsxCardChainEnd = 0xFFFF;
inline constexpr int32_t kPsxCardBrokenEntries = 20;

// DIR-2: which frame holds what.
inline constexpr int32_t kPsxCardFrameHeader = 0;
inline constexpr int32_t kPsxCardFrameDirBase = 1;
inline constexpr int32_t kPsxCardFrameBrokenBase = 0x10;
inline constexpr int32_t kPsxCardFrameWriteTest = 0x3F;

enum PsxCardEntryState : uint32_t {
  kPsxCardEntryFree = 0xA0,
  // DIR-10: a free entry that still remembers it was a file's first block. The lookup
  // finds these instead of live ones when the find mode is non-zero.
  kPsxCardEntryDeleted = 0xA1,
  kPsxCardEntryFirst = 0x51,
  kPsxCardEntryMiddle = 0x52,
  // DIR-1a: two or more blocks. A one-block file's only entry keeps kPsxCardEntryFirst.
  kPsxCardEntryLast = 0x53,
  // DAPI-6: deleting sets bit 0x80 and keeps the rest, so the chain survives intact and
  // undelete is a pure state change. kPsxCardEntryDeleted is the head's.
  kPsxCardEntryDeletedMiddle = 0xA2,
  kPsxCardEntryDeletedLast = 0xA3,
};

// DIR-1. One frame holds one entry, so this is 0x20 of a 0x80-byte frame and the rest of
// the frame is not read.
struct PsxCardDirEntry {
  uint32_t state;                 // 0x00
  uint32_t size;                  // 0x04 -- in bytes
  uint16_t next;                  // 0x08 -- kPsxCardChainEnd ends the chain
  char name[kPsxCardNameBytes];   // 0x0A
};

// -- DIR-4: the five outcomes ----------------------------------------------------------

// The order is the A0 slots' own: A0(A7h), A0(A8h), A0(A9h), A0(AAh), A0(AEh).
enum PsxCardOutcome : int32_t {
  kPsxCardOutcomeDone = 0,
  kPsxCardOutcomeFailed = 1,
  kPsxCardOutcomeTimeout = 2,
  kPsxCardOutcomeNewCard = 3,
  kPsxCardOutcomeFifth = 4,
  kPsxCardOutcomeCount = 5,
};

// DIR-4d: the class this layer delivers on, which is NOT the class the transport uses.
inline constexpr int32_t kPsxCardBuEventClass = static_cast<int32_t>(0xF4000001);

// The five slots themselves. Each sets its flag and then runs the operation half
// (DIR-4e), which is what lets the channel be used again.
void psxCardCallbackDone();
void psxCardCallbackFailed();
void psxCardCallbackTimeout();
void psxCardCallbackNewCard();
void psxCardCallbackFifth();

// DIR-4b. psxCardWaitOutcome answers which flag; psxCardWaitOk answers whether it was
// the good one. Both consume the flags and reset the driver (DIR-4d), and neither
// returns until one arrives (DIR-4c).
int32_t psxCardWaitOutcome();
int32_t psxCardWaitOk();

// DIR-4d. Clears the five flags and undelivers four of this layer's own events.
void psxCardResetState();

// DIR-4e: the operation code a channel is running, 0 when idle. Set by the asynchronous
// A0-level API and cleared when an outcome arrives.
int32_t psxCardOperation(int32_t chan);

// FIO-7b: the driver forging an outcome, which DIR-4b's waits cannot tell apart from a
// real one. Exposed so a test can see that it happened.
void psxSetCardFlag(int32_t outcome, int32_t value);

// -- DIR-3: the frame checksum ---------------------------------------------------------

uint8_t psxCardFrameChecksum(const uint8_t* frame);
int32_t psxCardVerifyFrame(const uint8_t* frame);
void psxCardStampFrame(uint8_t* frame);

// -- DIR-5, DIR-6, DIR-8: the directory ------------------------------------------------

// DIR-5. Checks the header and reuses the cache; 1 on success.
int32_t psxCardReadDirectory(int32_t unit);

// DIR-6. Thirty-six transfers. 1 on success; 0 leaves the cache invalidated.
int32_t psxCardLoadDirectory(int32_t unit);

// DIR-8. `marks` is kPsxCardDirEntries bytes: kPsxCardEntryFirst on the head,
// kPsxCardEntryMiddle on each continuation block, 0 on everything untouched. Returns 0
// on success and 1 when a frame write failed.
int32_t psxCardWriteDirectory(int32_t unit, const uint8_t* marks);

// DIR-10. The index of the first entry at or after `start` whose name matches, or -1.
int32_t psxCardFindEntry(int32_t unit, int32_t start, const char* pattern);

// DIR-10a. 1 when they match; '?' in `pattern` matches any one character.
int32_t psxCardMatchName(const char* name, const char* pattern);

// A0(ADh). Stores and returns the previous value (DIR-5c).
int32_t psxCardAuto(int32_t flag);

// A0(ABh). Marks the channel busy and queues an info request; 1 when it was accepted.
int32_t psxCardInfoOperation(int32_t unit);

// -- AOP-5, AOP-6, AOP-7: the asynchronous A0-level API ---------------------------------
//
// Implements docs/spec/36-card-async-api.md. Each of these queues one request and returns;
// what happens next runs from the five outcome slots, which dispatch on the operation code
// the channel is left holding (AOP-1).

// A0(ACh). An asynchronous directory load -- DIR-6's thirty-six frames without a single
// blocking wait. 1 when the first request was accepted.
//
// AOP-5a: it is NOT DIR-6. A bad checksum is skipped rather than fatal, a collected entry
// keeps its chain, and the reachability pass frees every DELETED file -- so one of these
// leaves DAPI-8 nothing to recover.
int32_t psxCardStartLoad(int32_t unit);

// A0(AFh). Writes frame 0x3F from the channel's frame buffer, unstamped and with whatever
// the last transfer left in it (AOP-6). 1 when the request was accepted.
int32_t psxCardStartWriteTest(int32_t unit);

// A0(55h) and A0(70h), which are the same function. Resets the driver and loads both
// channels' directories SYNCHRONOUSLY: with no card in either port it does not return
// (AOP-7). Always 0.
int32_t psxCardLoadBothChannels();

// -- FIO-1, FIO-2, FIO-3: the data blocks ----------------------------------------------

inline constexpr int32_t kPsxCardFramesPerBlock = 0x40;
// FIO-1: block 0 is the directory's, so data block N starts here.
inline constexpr int32_t kPsxCardFrameDataBase = 0x40;
// FIO-3: slot i's replacement frame.
inline constexpr int32_t kPsxCardFrameSpareBase = 0x24;
// FIO-3a: neither can match a real sector.
inline constexpr uint32_t kPsxCardSpareUnused = 0xFFFFFFFFu;
inline constexpr uint32_t kPsxCardSpareDead = 0xFFFFFFFEu;

// FIO-2. The absolute frame a file offset names, or -1 past the end of the chain.
int32_t psxCardSectorOf(int32_t chan, int32_t entry, int32_t frame);

// FIO-3. The replacement frame for a retired one, or -1 when it is not retired.
int32_t psxCardBrokenSlot(int32_t chan, int32_t sector);

// -- DIR-9, DIR-11, DIR-12: the device -------------------------------------------------

int32_t psxCardDeviceOpen(PsxFileControlBlock* file, const char* name, uint32_t mode);
int32_t psxCardDeviceClose(PsxFileControlBlock* file);
// FIO-5. The byte count on success; FIO-6c's overloaded negative otherwise.
int32_t psxCardDeviceRead(PsxFileControlBlock* file, void* buffer, int32_t length);
int32_t psxCardDeviceWrite(PsxFileControlBlock* file, void* buffer, int32_t length);
void psxCardDeviceDeinit();

// DIR-9a: open's mode. The high half is a block count, so this is not a bit field alone.
inline constexpr uint32_t kPsxCardOpenCreate = 0x0200;
// FIO-5a: the same bit selects the asynchronous path on read and write. One bit, two
// unrelated meanings, on one word.
inline constexpr uint32_t kPsxCardOpenKeepCache = 0x8000;
inline constexpr uint32_t kPsxCardTransferAsync = 0x8000;

// DIR-9e.
inline constexpr int32_t kPsxCardErrorNotFound = 0x02;
inline constexpr int32_t kPsxCardErrorGeneric = 0x10;
inline constexpr int32_t kPsxCardErrorExists = 0x11;
inline constexpr int32_t kPsxCardErrorNoSpace = 0x1C;
// FIO-5: EINVAL -- a misaligned position, or one at or past the end of the file.
inline constexpr int32_t kPsxCardErrorInvalid = 0x16;

// A0(97h). Registers the "bu" device.
void psxAddMemCardDevice();

// DAPI-9. Thirty-six writes -- the header, the fifteen directory frames and the twenty
// broken-list frames -- and not one outcome is checked (DAPI-9a), so this reports success
// on a card that accepted every request and wrote nothing. Also reached from both
// directory reads when A0(ADh) has turned auto-format on (DIR-5c).
int32_t psxCardFormat(int32_t unit);

// -- DAPI-4 .. DAPI-9: the directory API -----------------------------------------------
//
// The device's +0x2C .. +0x44. Every one refuses a channel with an operation running and
// answers 0 for success, exactly as open and close do.

int32_t psxCardDeviceDelete(PsxFileControlBlock* file, const char* name);
int32_t psxCardDeviceUndelete(PsxFileControlBlock* file, const char* name);
// DAPI-4c: the find mode is NOT forced here, so a listing made after C0(1Ah) has been set
// enumerates deleted files. That is the only way to find a name for the undelete above.
PsxDirEntry* psxCardDeviceFirstFile(PsxFileControlBlock* file, const char* name,
                                    PsxDirEntry* entry);
PsxDirEntry* psxCardDeviceNextFile(PsxFileControlBlock* file, PsxDirEntry* entry);
int32_t psxCardDeviceFormat(PsxFileControlBlock* file, const char* name);
// DAPI-2: `file2` and `name2` are the destination's. Both are ignored -- the rename runs
// on `file`'s unit and `name2` is taken from the caller's second argument.
int32_t psxCardDeviceRename(PsxFileControlBlock* file, const char* name,
                            PsxFileControlBlock* file2, const char* name2);
// DAPI-10: the memory card declines +0x40 and +0x4C. The reference's stub returns its
// caller's $v0, which is always non-zero at these two dispatch sites; ours says so.
int32_t psxCardDeviceDecline(PsxFileControlBlock* file, const char* name);

// The cache, for tests and for group 3b.
PsxCardDirEntry* psxCardDirectory(int32_t chan);
uint32_t* psxCardBrokenList(int32_t chan);
// Zeroes every per-channel word and empties both caches. The reference's own state init.
void psxCardInitDirectoryState();

// -- Per-configuration ------------------------------------------------------------------
//
// DIR-13. The one thing tests/ cannot build: a call through the A0 vector.

// Calls one of the five slots by outcome. The reference's transport reaches them through
// A0, so a game that replaces a slot replaces what the waits see -- which is the whole
// point of their being slots. Same reasoning as psxInvokeEventCallback (DLV-7).
//
// Defined in src/kernel/card_shim.cpp: the caller is the transport, which is kernel
// code, so this crossing is the A0 vector and not the B0 one.
void psxInvokeCardCallback(int32_t outcome);

// DIR-12 in the other direction: A0(97h) is ROM-resident and kernel code cannot `jal`
// at it (SYS-11b), so it goes through the A0 vector. Same shape as
// psxVectorAddDummyTty. Defined in src/kernel/card_shim.cpp.
void psxVectorAddMemCardDevice();

// The transport as reached from ROM. Every one is a B-function, so SYS-11b forbids a
// direct call and these go through the B0 vector, as the reference's own thunks at
// 0xBFC0D970-0xBFC0DA40 do. Defined in src/boot/card_dir_rom_shim.cpp; tests/
// substitutes direct calls.
int32_t psxRomCardRead(int32_t port, int32_t sector, void* buffer);
int32_t psxRomCardWrite(int32_t port, int32_t sector, void* buffer);
int32_t psxRomCardInfo(int32_t port);
void psxRomNewCard();
int32_t psxRomCardPort();
// C0(1Ah) and C0(1Dh), which are C-functions and so kernel-resident. Declared in
// <psx/card.hpp>; the lookup re-reads the mode through this on every iteration.
int32_t psxRomSetCardFindMode(int32_t mode);
int32_t psxRomCardFindMode();
void psxRomDeliverEvent(int32_t class_, int32_t spec);
void psxRomUnDeliverEvent(int32_t class_, int32_t spec);

}  // extern "C"
