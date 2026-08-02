#pragma once

// Host-side substitutes for the file functions' target-only calls (FILE-13).
//
// The target casts bare addresses into calls and into pointers; here every dispatch is
// recorded and every address is an index into a registry, so a 64-bit host pointer never
// has to survive a 32-bit round trip.

#include <psx/file.hpp>

inline constexpr uint32_t kMaxRecordedOps = 32;

// What a device entry point was called with. `op` is the entry point's own address, so a
// test can tell which of the sixteen ran.
struct RecordedOp {
  PsxTargetAddr op;
  PsxFileControlBlock* file;
  int32_t a1;
  int32_t a2;
  const char* name;  // only for open
};

extern RecordedOp g_ops[kMaxRecordedOps];
extern uint32_t g_opCount;

// What every dispatch returns. Tests set it to drive the failure paths.
extern int32_t g_opResult;

// DAPI-3: what the two listing dispatches return, which is a pointer rather than a
// status. Null by default, so a test opts into a successful listing.
extern PsxDirEntry* g_listResult;
// The second control block a rename dispatch was given, so a test can see it aliasing the
// first (DAPI-2).
extern PsxFileControlBlock* g_renameSecondFile;
extern const char* g_renameSecondName;

// FILE-8c. The host cannot take a breakpoint, so this counts instead -- and the stub
// aborts, because the caller's next act would be the division the trap exists to stop.
extern uint32_t g_zeroBlockTraps;

// Register a buffer address a test can recognise coming back out.
PsxTargetAddr testBuffer(const void* pointer);

// The reverse: what psxBufferAddr was given for this address. Null if it was never
// registered.
//
// Only valid DURING a dispatch. Callers like psxPutchar hand psxWrite the address of a
// local, so by the time a test inspects the recorded op that pointer is dangling -- which
// is why the bytes are captured below at dispatch time instead.
const void* testBufferPointer(PsxTargetAddr address);

// Bytes a write dispatch was actually carrying, copied while the caller's buffer is still
// alive. This is what makes CHR-3's tab expansion and CRLF observable without a target.
// Off by default. A test may pass a length that does not describe a real buffer --
// read and write never touch the bytes (FILE-8a), so test_file deliberately does -- and
// capturing would then read past it. Only a test whose lengths are honest turns it on.
extern bool g_captureWrites;

inline constexpr uint32_t kMaxWrittenBytes = 256;
extern char g_writtenBytes[kMaxWrittenBytes];
extern uint32_t g_writtenCount;
extern int32_t g_lastWriteFd;

// STD-2: bytes a READ dispatch delivers, one per call, so a test can type a line at
// psxGets. Null by default, in which case a read fills nothing and getchar keeps
// answering 0 -- which is CHR-5's own test and has to keep working.
extern const char* g_readScript;
extern uint32_t g_readIndex;

void resetTestFileOps();
