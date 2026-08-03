// Host-side substitutes for the loader's four vector calls (LOAD-1a).

#include "loader_stub.hpp"

#include <psx/loader.hpp>
#include <psx/printf.hpp>

#include <cstdarg>
#include <cstdio>
#include <cstring>

uint8_t g_loaderFile[kMaxLoaderFile];
uint32_t g_loaderFileSize = 0;
uint32_t g_loaderFilePos = 0;
bool g_loaderOpenFails = false;
uint32_t g_loaderOpens = 0;
uint32_t g_loaderCloses = 0;
int32_t g_loaderLastOpenMode = 0;
char g_loaderLastOpenName[128];
uint32_t g_loaderLastReadAddr = 0;
void* g_loaderBodyDestination = nullptr;
int32_t g_loaderLastReadLength = 0;
uint32_t g_loaderReads = 0;
uint32_t g_loaderExitCriticalSections = 0;
uint32_t g_loaderFlushes = 0;
uint32_t g_loaderFlushAfterReads = 0;
uint32_t g_loaderPrintfCalls = 0;

void resetTestLoader() {
  g_loaderFileSize = 0;
  g_loaderFilePos = 0;
  g_loaderOpenFails = false;
  g_loaderOpens = 0;
  g_loaderCloses = 0;
  g_loaderLastOpenMode = 0;
  g_loaderLastOpenName[0] = '\0';
  g_loaderLastReadAddr = 0;
  g_loaderBodyDestination = nullptr;
  g_loaderLastReadLength = 0;
  g_loaderReads = 0;
  g_loaderExitCriticalSections = 0;
  g_loaderFlushes = 0;
  g_loaderFlushAfterReads = 0;
  g_loaderPrintfCalls = 0;
  std::memset(g_loaderFile, 0, sizeof(g_loaderFile));
}

void testLoaderFile(uint32_t sectorBytes, const uint32_t* header, uint32_t bodyBytes) {
  std::memset(g_loaderFile, 0, sizeof(g_loaderFile));
  if (header != nullptr) {
    std::memcpy(g_loaderFile + kPsxExecHeaderOffset, header,
                static_cast<size_t>(kPsxExecHeaderBytes));
  }
  g_loaderFileSize = sectorBytes + bodyBytes;
  g_loaderFilePos = 0;
}

extern "C" {

int32_t psxVectorOpen(const char* name, int32_t mode) {
  g_loaderOpens += 1;
  g_loaderLastOpenMode = mode;
  std::snprintf(g_loaderLastOpenName, sizeof(g_loaderLastOpenName), "%s", name);
  g_loaderFilePos = 0;
  return g_loaderOpenFails ? -1 : 3;
}

// FILE-*: read serves what is left and reports how much it moved, which is what makes
// LOAD-3's ">= 0x800" test the whole of the header check.
int32_t psxVectorRead(int32_t, void* buffer, int32_t length) {
  g_loaderReads += 1;
  g_loaderLastReadAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buffer));
  g_loaderLastReadLength = length;
  // LOAD-4: the body's destination is a 32-bit address out of the file, which on this
  // host is not a pointer. Everything after the header read lands where the test says.
  if (g_loaderReads > 1 && g_loaderBodyDestination != nullptr) {
    buffer = g_loaderBodyDestination;
  }
  if (length <= 0) {
    return 0;
  }
  uint32_t available = g_loaderFileSize > g_loaderFilePos
                           ? g_loaderFileSize - g_loaderFilePos
                           : 0;
  if (available > static_cast<uint32_t>(length)) {
    available = static_cast<uint32_t>(length);
  }
  if (available != 0 && buffer != nullptr) {
    std::memcpy(buffer, g_loaderFile + g_loaderFilePos, available);
  }
  g_loaderFilePos += available;
  return static_cast<int32_t>(available);
}

int32_t psxVectorClose(int32_t) {
  g_loaderCloses += 1;
  return 0;
}

void psxVectorExitCriticalSection() { g_loaderExitCriticalSections += 1; }

// SYS-10 on the target; a counter here, so LOAD-4's ordering is checkable.
void flushCache() {
  g_loaderFlushes += 1;
  g_loaderFlushAfterReads = g_loaderReads;
}

// LOAD-5a: the real one is assembly and is not built here. This exists so loader.cpp
// links -- psxLoadExec references it, and psxLoadExec is in the same translation unit as
// the two loads. No test calls psxLoadExec: LOAD-6d says it never returns.
int32_t psxExec(PsxExecHeader*, int32_t, int32_t) { return 1; }

int32_t psxPrintf(const char*, ...) {
  g_loaderPrintfCalls += 1;
  return 0;
}

// TAIL-16: the real one returns the boot tail's persist buffer, which is not built
// here. Empty keeps LOAD-6c's fallback inert, as it was before the tail existed.
const char* psxBootFileName() { return ""; }

}  // extern "C"
