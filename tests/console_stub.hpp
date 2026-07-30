#pragma once

// Host-side substitutes for the console's target-only calls (CON-9).

#include <psx/console.hpp>

// How many times psxInitConsole reached A0(99h). CON-4a's selectors leave it at 0.
extern uint32_t g_addDummyTtyCalls;

// Resolve the registry entries psxDeviceTextAddr and psxDeviceOpAddr hand out, so a test
// can check what a descriptor actually holds rather than only that it is non-zero.
const char* testDeviceText(PsxTargetAddr address);
int32_t (*testDeviceOp(PsxTargetAddr address))();

// The same registry, for an entry point whose signature is not the stub's -- a test
// compares the address it gets back, never calls through it.
const void* testDeviceEntry(PsxTargetAddr address);

void resetTestConsole();
