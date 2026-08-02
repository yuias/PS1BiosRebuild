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

// STD-5: how many times C0(12h) reached A0(96h) and A0(97h). Counted rather than
// performed, unlike the dummy tty: CON-5 opens descriptors on the console, so that one
// has to be real, while nothing in this group's tests opens a file on "cdrom" or "bu".
extern uint32_t g_addCdRomCalls;
extern uint32_t g_addMemCardCalls;

// STD-4: how many times C0(12h) reset the card's find mode.
extern uint32_t g_resetFindModeCalls;

// STD-7a: A0(3Ah), and the code psxExit passed it. In the reference it does not return.
extern uint32_t g_systemError3ACalls;
extern int32_t g_lastExitCode;

void resetTestConsole();

// ABORT-5: the host substitute for A0(B2h). Nothing here can longjmp out of a frame the
// test does not own, so a test arms its own buffer and testAborts() reports whether the
// body reached the abort.
extern uint32_t g_ioAborts;

// Runs `body` and returns true if it aborted. False means it returned normally, which for
// every ABORT-3a site is the failure being looked for.
bool testAborts(void (*body)());
