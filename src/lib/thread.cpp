// Thread control blocks: C0(05h), B0(0Eh), B0(0Fh).
//
// Implements docs/spec/12-threads.md.
//
// Portable; the low-memory reads live in src/kernel/thread_table.cpp (THR-8). These are
// B/C-functions, so kernel-resident -- no PSX_ROM_TEXT.

#include <psx/thread.hpp>

extern "C" {

int32_t psxFindFreeThread() {
  // THR-2: a byte count, so the descriptor count is divided out and a ragged tail is
  // unreachable rather than rounded up.
  const uint32_t count =
      psxThreadTableBytes() / sizeof(PsxThreadControlBlock);
  PsxThreadControlBlock* table = psxThreadTable();
  for (uint32_t i = 0; i < count; ++i) {
    // THR-4: free is 0x1000, not zero. The opposite of the event convention, and the
    // reason a zeroed table has no free entries at all.
    if (table[i].status == kPsxThreadFree) {
      return static_cast<int32_t>(i);
    }
  }
  return -1;
}

int32_t psxOpenTh(PsxTargetAddr pc, PsxTargetAddr sp, PsxTargetAddr gp) {
  const int32_t index = psxFindFreeThread();
  if (index < 0) {
    return -1;
  }
  PsxThreadControlBlock* t = &psxThreadTable()[index];
  t->status = kPsxThreadAllocated;
  t->field04 = 0x1000;
  t->reg[kPsxRegGp] = gp;
  t->reg[kPsxRegSp] = sp;
  // $fp starts equal to $sp, which is the right state for a function entered at pc.
  t->reg[kPsxRegFp] = sp;
  t->epc = pc;
  // THR-5: only those four slots. The rest of the save area keeps the previous owner's
  // values, deliberately -- this interface passes no arguments to the entry point.
  return index | kPsxThreadHandleTag;
}

int32_t psxCloseTh(int32_t handle) {
  // No validation and no bounds check, as everywhere else in this ABI.
  psxThreadTable()[handle & 0xFFFF].status = kPsxThreadFree;
  return 1;
}

}  // extern "C"

// B0(10h) ChangeTh. Raises a syscall so the exception path performs the switch: the
// handler saves this thread, the syscall verifier repoints the process control block, and
// ReturnFromException restores from the new TCB. No register shuffling here.
//
// Only implementable now that a chain handler advances EPC past the `syscall` -- see
// THR-7 and SYSC-11.
#if defined(PSX_TARGET)
extern "C" int32_t psxChangeTh(int32_t handle) {
  PsxThreadControlBlock* target = &psxThreadTable()[handle & 0xFFFF];
  // Pinned registers rather than a move sequence: $a0 = 3 selects the thread switch and
  // $a1 carries the TCB, and binding them directly avoids naming $v0 as both an output
  // and a clobber.
  //
  // The value that comes back is the saved $v0 of whichever thread resumes here, which
  // for the thread that issued the switch is the 1 the verifier wrote.
  register int32_t v0 __asm__("$2");
  register int32_t a0 __asm__("$4") = 3;
  register PsxThreadControlBlock* a1 __asm__("$5") = target;
  __asm__ volatile("syscall" : "=r"(v0) : "r"(a0), "r"(a1) : "memory");
  return v0;
}
#endif
