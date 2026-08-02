// A recording psxKernelPrintf for test_pad.

#include "pad_printf_stub.hpp"

#include <psx/stdio.hpp>

#include <cstdarg>
#include <cstdio>

char g_padPrintfText[kMaxPadPrintfText];
uint32_t g_padPrintfCalls = 0;
long g_padPrintfFirstArg = 0;
uint32_t g_padPrintfArgs = 0;

void resetTestPad() {
  g_padPrintfText[0] = '\0';
  g_padPrintfCalls = 0;
  g_padPrintfFirstArg = 0;
  g_padPrintfArgs = 0;
}

extern "C" {

// PRN-11: printf_stub.cpp's, replaced here so the arguments can be read back.
void psxRomPutchar(int32_t c) { psxPutchar(c); }

int32_t psxKernelPrintf(const char* fmt, ...) {
  ++g_padPrintfCalls;
  std::snprintf(g_padPrintfText, sizeof(g_padPrintfText), "%s", fmt);

  // Enough of the conversion set for the two shapes the pad prints: "%s\n" applied to a
  // banner, and one "%d". This is not a printf -- PRN-* owns that, and test_printf covers
  // it; all this needs to report is how many arguments were consumed and what the first
  // one was.
  g_padPrintfArgs = 0;
  va_list args;
  va_start(args, fmt);
  for (const char* p = fmt; *p != '\0'; ++p) {
    if (*p != '%' || p[1] == '\0') {
      continue;
    }
    ++p;
    const long value = *p == 's' ? reinterpret_cast<long>(va_arg(args, const char*))
                                 : static_cast<long>(va_arg(args, int));
    if (g_padPrintfArgs == 0) {
      g_padPrintfFirstArg = value;
    }
    ++g_padPrintfArgs;
  }
  va_end(args);
  return 0;
}

}  // extern "C"
