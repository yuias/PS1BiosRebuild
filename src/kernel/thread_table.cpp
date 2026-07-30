// The thread control block table, for the target build.
//
// Implements docs/spec/12-threads.md, THR-2, THR-6 and THR-8.
//
// Also owns the process control block, because the running thread's TCB has to be one of
// this table's entries -- the exception handler reaches it as **(0x108) and has no
// fallback if that is null.

#include <psx/thread.hpp>

#include <psx/hardware.inc>

namespace psx {
namespace {

// Our choice, as with the event count. Four is enough for the kernel's own thread plus a
// driver or two; nothing observable depends on the number beyond how many psxOpenTh calls
// succeed.
constexpr uint32_t kThreadCount = 4;

PsxThreadControlBlock g_threads[kThreadCount];

// First word points at the running TCB. A switch is a store to this word.
uint32_t g_processControlBlock[1];

void writeWord(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(address) = value;
}

}  // namespace

void initThreadTable() {
  // THR-6: zeroing is not enough. A free TCB is 0x1000, so a cleared table would have no
  // free entries and psxOpenTh would return -1 forever.
  for (auto& thread : g_threads) {
    thread.status = kPsxThreadFree;
  }

  // The running thread occupies slot 0. The exception handler dereferences the process
  // control block on entry, so this has to be valid before the vectors go live.
  g_threads[0].status = kPsxThreadAllocated;
  g_processControlBlock[0] = reinterpret_cast<uint32_t>(&g_threads[0]);

  writeWord(PSX_EXC_PCB_PTR, reinterpret_cast<uint32_t>(g_processControlBlock));
  writeWord(PSX_THREAD_TABLE_PTR, reinterpret_cast<uint32_t>(g_threads));
  // THR-2: a byte count, not a thread count.
  writeWord(PSX_THREAD_TABLE_BYTES_PTR, sizeof(g_threads));
}

}  // namespace psx

extern "C" {

PsxThreadControlBlock* psxThreadTable() {
  auto* slot = reinterpret_cast<PsxThreadControlBlock* volatile*>(
      PSX_KSEG1_BASE + PSX_THREAD_TABLE_PTR);
  return const_cast<PsxThreadControlBlock*>(*slot);
}

uint32_t psxThreadTableBytes() {
  return *reinterpret_cast<volatile uint32_t*>(PSX_KSEG1_BASE +
                                              PSX_THREAD_TABLE_BYTES_PTR);
}

}  // extern "C"
