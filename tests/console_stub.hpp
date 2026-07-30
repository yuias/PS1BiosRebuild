#pragma once

// Host-side substitutes for the console's target-only calls (CON-9).

#include <psx/console.hpp>

// How many times psxInitConsole reached A0(99h). CON-4a's selectors leave it at 0.
extern uint32_t g_addDummyTtyCalls;

// Resolve the registry entries psxDeviceTextAddr and psxDeviceOpAddr hand out, so a test
// can check what a descriptor actually holds rather than only that it is non-zero.
const char* testDeviceText(PsxTargetAddr address);
int32_t (*testDeviceOp(PsxTargetAddr address))();

void resetTestConsole();
