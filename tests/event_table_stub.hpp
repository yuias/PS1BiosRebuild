#pragma once

#include <psx/event.hpp>

inline constexpr uint32_t kTestEventCount = 4;

extern PsxEventDescriptor g_testEvents[kTestEventCount];

// Every func psxDeliverEvent called, in order. DLV-7: the target casts the address and
// calls it; here it is only recorded, which is what makes the walk host-testable.
inline constexpr uint32_t kMaxRecordedCallbacks = 8;

extern PsxTargetAddr g_invokedCallbacks[kMaxRecordedCallbacks];
extern uint32_t g_invokedCallbackCount;

// Sets the table to `count` usable descriptors, all free, and clears the callback
// record. `extra_bytes` adds a ragged tail so tests can check that a size which is not a
// whole multiple truncates.
void resetTestEvents(uint32_t count = kTestEventCount, uint32_t extra_bytes = 0);
