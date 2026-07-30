#pragma once

// Thread control blocks: C0(05h), B0(0Eh), B0(0Fh).
//
// Implements docs/spec/12-threads.md.
//
// A TCB is not a separate structure from the exception save area -- it contains it. The
// handler writes the interrupted thread's registers into TCB + 8, which is what makes a
// switch possible: repoint the process control block and let ReturnFromException restore
// from a different TCB.
//
// Two traps:
//
//   * A free TCB has status 0x1000, NOT zero. Zeroing the table leaves it with no free
//     entries and psxOpenTh returns -1 forever. Event descriptors use the opposite
//     convention.
//   * psxChangeTh is deliberately absent. It works by raising a syscall, which nothing
//     handles yet, so calling it would hang rather than fail. See THR-7.

#include <psx/event.hpp>  // PsxTargetAddr

#include <stdint.h>

extern "C" {

enum PsxThreadStatus : uint32_t {
  kPsxThreadFree = 0x1000,
  kPsxThreadAllocated = 0x4000,
};

// 0xC0 bytes. Offsets are observable -- the exception handler and software both index
// this.
struct PsxThreadControlBlock {
  uint32_t status;
  // Unestablished. OpenTh writes 0x1000; nothing analysed so far reads it.
  uint32_t field04;
  // The EXC-3 save area: reg[N] is register N, so reg[0] is $zero's unused slot.
  uint32_t reg[32];
  uint32_t epc;
  uint32_t hi;
  uint32_t lo;
  uint32_t sr;
  uint32_t cause;
  uint32_t unused[9];
};

inline constexpr int32_t kPsxThreadHandleTag = 0xFF000000;

// Register indices worth naming, for the four slots OpenTh writes.
inline constexpr int kPsxRegGp = 28;
inline constexpr int kPsxRegSp = 29;
inline constexpr int kPsxRegFp = 30;

// First TCB whose status is kPsxThreadFree, or -1.
int32_t psxFindFreeThread();

// Allocates a TCB and sets its $gp, $sp, $fp and EPC. Every other register slot keeps
// whatever the previous owner left -- this interface passes no arguments to the entry
// point. Returns `index | kPsxThreadHandleTag`, or -1 when the table is full.
int32_t psxOpenTh(PsxTargetAddr pc, PsxTargetAddr sp, PsxTargetAddr gp);

// Marks the TCB free. Always returns 1; nothing else is cleared.
int32_t psxCloseTh(int32_t handle);

// B0(10h). Switches to the named thread by raising a syscall -- the exception path does
// the work. Target-only: it contains a `syscall` instruction.
//
// Returns the resuming thread's saved $v0, which for the thread that issued the switch is
// the 1 the syscall verifier wrote.
#if defined(PSX_TARGET)
int32_t psxChangeTh(int32_t handle);
#endif

// Resolves the table out of low memory. Defined per-configuration -- see THR-8.
PsxThreadControlBlock* psxThreadTable();
uint32_t psxThreadTableBytes();

}  // extern "C"
