#pragma once

#include <psx/event.hpp>

inline constexpr uint32_t kTestEventCount = 4;

extern PsxEventDescriptor g_testEvents[kTestEventCount];

// Sets the table to `count` usable descriptors, all free. `extra_bytes` adds a ragged
// tail so tests can check that a size which is not a whole multiple truncates.
void resetTestEvents(uint32_t count = kTestEventCount, uint32_t extra_bytes = 0);
