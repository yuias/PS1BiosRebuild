#pragma once

// Host-side substitutes for the GPU's seven registers (GPU-1a), plus a recording printf
// so a test can see GPU-4's and GPU-7a's diagnostics.

#include <stdint.h>

// GPUSTAT, as a variable. Tests set the bits they want the driver to see.
extern uint32_t g_gpuStat;
extern uint32_t g_gpuChcr;
extern uint32_t g_gpuMadr;
extern uint32_t g_gpuBcr;
extern uint32_t g_gpuDpcr;
extern uint32_t g_gpuDicr;
// GPU-7b: set when psxGpuClearDicr ran, so "it wrote zero" is distinguishable from
// "DICR was already zero".
extern bool g_gpuDicrCleared;

// GPU-2, GPU-5: the two waits spin until a bit appears, so a test that wants one to
// finish arms a countdown here. Zero means the bit never appears -- which is only safe
// for a bit whose wait is bounded.
extern uint32_t g_gpuReadyAfter;
extern uint32_t g_gpuReadyBit;
extern uint32_t g_gpuBusyClearsAfter;

// Every GP0 and GP1 word, in order, so a test reads the command stream rather than a
// final register value.
inline constexpr uint32_t kMaxGpuWords = 256;
extern uint32_t g_gp0[kMaxGpuWords];
extern uint32_t g_gp0Count;
extern uint32_t g_gp1[kMaxGpuWords];
extern uint32_t g_gp1Count;

// GPU-4a, GPU-7a: how many diagnostics were printed and what the last one's first
// argument was.
extern uint32_t g_gpuPrintfCalls;
extern long g_gpuPrintfFirstArg;

void resetTestGpu();
