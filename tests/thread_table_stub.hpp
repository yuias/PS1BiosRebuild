#pragma once

#include <psx/thread.hpp>

inline constexpr uint32_t kTestThreadCount = 4;

extern PsxThreadControlBlock g_testThreads[kTestThreadCount];

// Marks `count` TCBs free, as init does on the target. `extra_bytes` adds a ragged tail so
// tests can check that a size which is not a whole multiple truncates.
void resetTestThreads(uint32_t count = kTestThreadCount, uint32_t extra_bytes = 0);
