// Host-side definitions of the event table accessors.
//
// The target reads these out of low memory (src/kernel/event_table.cpp); here they come
// from a local array whose reported size the tests can vary. See EVT-8.

#include "event_table_stub.hpp"

PsxEventDescriptor g_testEvents[kTestEventCount];

namespace {
uint32_t g_reportedBytes = sizeof(g_testEvents);
}

extern "C" PsxEventDescriptor* psxEventTable() { return g_testEvents; }
extern "C" uint32_t psxEventTableBytes() { return g_reportedBytes; }

void resetTestEvents(uint32_t count, uint32_t extra_bytes) {
  for (auto& event : g_testEvents) {
    event = PsxEventDescriptor{};
    event.status = kPsxEventFree;
  }
  g_reportedBytes = count * sizeof(PsxEventDescriptor) + extra_bytes;
}
