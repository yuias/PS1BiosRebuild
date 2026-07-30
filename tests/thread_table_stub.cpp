// Host-side definitions of the TCB table accessors. See THR-8.

#include "thread_table_stub.hpp"

PsxThreadControlBlock g_testThreads[kTestThreadCount];

namespace {
uint32_t g_reportedBytes = sizeof(g_testThreads);
}

extern "C" PsxThreadControlBlock* psxThreadTable() { return g_testThreads; }
extern "C" uint32_t psxThreadTableBytes() { return g_reportedBytes; }

void resetTestThreads(uint32_t count, uint32_t extra_bytes) {
  for (auto& thread : g_testThreads) {
    thread = PsxThreadControlBlock{};
    // THR-4/THR-6: free is 0x1000. Zeroing would leave no free entries.
    thread.status = kPsxThreadFree;
  }
  g_reportedBytes = count * sizeof(PsxThreadControlBlock) + extra_bytes;
}
