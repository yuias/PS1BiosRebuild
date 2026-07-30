// Host-side definitions of the event table accessors and the callback call.
//
// The target reads these out of low memory and casts func to a function pointer
// (src/kernel/event_table.cpp); here the table is a local array whose reported size the
// tests can vary, and a call is recorded rather than made. See EVT-8 and DLV-7.

#include "event_table_stub.hpp"

PsxEventDescriptor g_testEvents[kTestEventCount];

PsxTargetAddr g_invokedCallbacks[kMaxRecordedCallbacks];
uint32_t g_invokedCallbackCount = 0;

namespace {
uint32_t g_reportedBytes = sizeof(g_testEvents);
}

extern "C" PsxEventDescriptor* psxEventTable() { return g_testEvents; }
extern "C" uint32_t psxEventTableBytes() { return g_reportedBytes; }

extern "C" void psxInvokeEventCallback(PsxTargetAddr func) {
  // Overflow is counted but not stored, so a test that expects N calls still fails
  // loudly if the walk runs away.
  if (g_invokedCallbackCount < kMaxRecordedCallbacks) {
    g_invokedCallbacks[g_invokedCallbackCount] = func;
  }
  ++g_invokedCallbackCount;
}

void resetTestEvents(uint32_t count, uint32_t extra_bytes) {
  for (auto& event : g_testEvents) {
    event = PsxEventDescriptor{};
    event.status = kPsxEventFree;
  }
  for (auto& invoked : g_invokedCallbacks) {
    invoked = 0;
  }
  g_invokedCallbackCount = 0;
  g_reportedBytes = count * sizeof(PsxEventDescriptor) + extra_bytes;
}
