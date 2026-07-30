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

// FILE-8c. The host cannot take a breakpoint, so this counts instead -- and the stub
// aborts, because the caller's next act would be the division the trap exists to stop.
extern uint32_t g_zeroBlockTraps;

// Register a buffer address a test can recognise coming back out.
PsxTargetAddr testBuffer(const void* pointer);

void resetTestFileOps();
