// Host-side substitutes for the GPU's registers (GPU-1a).

#include "gpu_stub.hpp"

#include <psx/gpu.hpp>
#include <psx/printf.hpp>

#include <cstdarg>

uint32_t g_gpuStat = 0;
uint32_t g_gpuChcr = 0;
uint32_t g_gpuMadr = 0;
uint32_t g_gpuBcr = 0;
uint32_t g_gpuDpcr = 0;
uint32_t g_gpuDicr = 0;
bool g_gpuDicrCleared = false;
uint32_t g_gpuReadyAfter = 0;
uint32_t g_gpuReadyBit = 0;
uint32_t g_gpuBusyClearsAfter = 0;
uint32_t g_gp0[kMaxGpuWords];
uint32_t g_gp0Count = 0;
uint32_t g_gp1[kMaxGpuWords];
uint32_t g_gp1Count = 0;
uint32_t g_gpuPrintfCalls = 0;
long g_gpuPrintfFirstArg = 0;

void resetTestGpu() {
  g_gpuStat = 0;
  g_gpuChcr = 0;
  g_gpuMadr = 0;
  g_gpuBcr = 0;
  g_gpuDpcr = 0;
  g_gpuDicr = 0;
  g_gpuDicrCleared = false;
  g_gpuReadyAfter = 0;
  g_gpuReadyBit = 0;
  g_gpuBusyClearsAfter = 0;
  g_gp0Count = 0;
  g_gp1Count = 0;
  g_gpuPrintfCalls = 0;
  g_gpuPrintfFirstArg = 0;
}

extern "C" {

uint32_t psxGpuReadStat() {
  // A GPU that becomes ready after so many polls. The driver reads GPUSTAT once per
  // iteration, so the count is the number of polls a test wants the wait to take.
  if (g_gpuReadyBit != 0) {
    if (g_gpuReadyAfter == 0) {
      g_gpuStat |= g_gpuReadyBit;
      g_gpuReadyBit = 0;
    } else {
      g_gpuReadyAfter -= 1;
    }
  }
  return g_gpuStat;
}

uint32_t psxGpuReadChcr() {
  if ((g_gpuChcr & kPsxGpuChcrBusy) != 0 && g_gpuBusyClearsAfter != 0) {
    g_gpuBusyClearsAfter -= 1;
    if (g_gpuBusyClearsAfter == 0) {
      g_gpuChcr &= ~kPsxGpuChcrBusy;
    }
  }
  return g_gpuChcr;
}

void psxGpuWriteGp0(uint32_t value) {
  if (g_gp0Count < kMaxGpuWords) {
    g_gp0[g_gp0Count] = value;
  }
  g_gp0Count += 1;
}

void psxGpuWriteGp1(uint32_t value) {
  if (g_gp1Count < kMaxGpuWords) {
    g_gp1[g_gp1Count] = value;
  }
  g_gp1Count += 1;
}

void psxGpuWriteChcr(uint32_t value) { g_gpuChcr = value; }
void psxGpuWriteMadr(uint32_t value) { g_gpuMadr = value; }
void psxGpuWriteBcr(uint32_t value) { g_gpuBcr = value; }
void psxGpuEnableChannel() { g_gpuDpcr |= kPsxGpuDpcrChannel2; }

void psxGpuClearDicr() {
  g_gpuDicr = 0;
  g_gpuDicrCleared = true;
}

// GPU-4a, GPU-7a: recorded rather than printed. Only the count and the first argument
// matter -- what the text says is ours (GPU-4a) and nothing branches on it.
int32_t psxPrintf(const char* fmt, ...) {
  g_gpuPrintfCalls += 1;
  va_list args;
  va_start(args, fmt);
  bool first = true;
  for (const char* p = fmt; *p != '\0'; ++p) {
    if (*p != '%' || p[1] == '\0') {
      continue;
    }
    ++p;
    const long value = *p == 's' ? reinterpret_cast<long>(va_arg(args, const char*))
                                 : static_cast<long>(va_arg(args, unsigned int));
    if (first) {
      g_gpuPrintfFirstArg = value;
      first = false;
    }
  }
  va_end(args);
  return 0;
}

}  // extern "C"
