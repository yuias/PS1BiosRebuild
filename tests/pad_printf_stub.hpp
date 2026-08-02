#pragma once

// A recording psxKernelPrintf, so a test can check PAD-4a's shape and PAD-7a's argument.
//
// Its own file because it replaces printf_stub.cpp's definition: test_pad therefore links
// the io stubs individually rather than taking the object library whole.

#include <stdint.h>

inline constexpr uint32_t kMaxPadPrintfText = 256;
extern char g_padPrintfText[kMaxPadPrintfText];
extern uint32_t g_padPrintfCalls;
// The first argument the format consumed, and how many it consumed -- enough to tell
// "printed with a number" from "printed without one".
extern long g_padPrintfFirstArg;
extern uint32_t g_padPrintfArgs;

void resetTestPad();
