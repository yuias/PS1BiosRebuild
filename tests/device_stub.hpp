#pragma once

#include <psx/device.hpp>

// Every hook psxAddDevice / psxRemoveDevice invoked, in order, and how many times the
// cache flush was asked for. The target casts and calls; here they are only recorded,
// which is what makes the table walk host-testable (DEV-7).
inline constexpr uint32_t kMaxRecordedHooks = 8;

extern PsxTargetAddr g_invokedHooks[kMaxRecordedHooks];
extern uint32_t g_invokedHookCount;
extern uint32_t g_flushCount;

// A stand-in for a name's target address. The struct stores 32 bits, which a host
// pointer does not fit in, so the tests keep the strings here and hand out indices.
PsxTargetAddr testName(const char* text);

// Frees every slot and clears the record.
void resetTestDevices();
