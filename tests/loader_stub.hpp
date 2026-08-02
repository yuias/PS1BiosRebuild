#pragma once

// Host-side substitutes for the loader's four vector calls (LOAD-1a), plus a scriptable
// file so a test can drive psxLoad without a device.

#include <stdint.h>

// The file the next psxOpen answers with. `bytes`/`count` is what read serves, in order,
// and `openFails` makes open answer -1.
inline constexpr uint32_t kMaxLoaderFile = 4096;
extern uint8_t g_loaderFile[kMaxLoaderFile];
extern uint32_t g_loaderFileSize;
extern uint32_t g_loaderFilePos;
extern bool g_loaderOpenFails;

// What the loader asked for, so a test reads the calls rather than only their effect.
extern uint32_t g_loaderOpens;
extern uint32_t g_loaderCloses;
extern int32_t g_loaderLastOpenMode;
extern char g_loaderLastOpenName[128];
// LOAD-4: the second read's destination and length, which come out of the file. The
// address is recorded as the 32-bit word the loader passed -- on a 64-bit host it is not
// a pointer that can be written through, which is the whole reason for the redirect
// below.
extern uint32_t g_loaderLastReadAddr;
extern int32_t g_loaderLastReadLength;
extern uint32_t g_loaderReads;

// Where reads after the first put their bytes. The header read goes to the loader's own
// buffer and is left alone; the body read's destination came out of the file, so a test
// points it somewhere real and checks g_loaderLastReadAddr for what was asked for.
extern void* g_loaderBodyDestination;

// LOAD-6b: how many times an unpaired ExitCriticalSection went out.
extern uint32_t g_loaderExitCriticalSections;
// LOAD-4: whether flushCache ran, and after how many reads.
extern uint32_t g_loaderFlushes;
extern uint32_t g_loaderFlushAfterReads;

// LOAD-7: the diagnostics, counted.
extern uint32_t g_loaderPrintfCalls;

void resetTestLoader();

// Builds a plausible PS-EXE in g_loaderFile: `sectorBytes` of header sector, with the
// sixty-byte structure written at offset 0x10, followed by `bodyBytes` of body.
void testLoaderFile(uint32_t sectorBytes, const uint32_t* header, uint32_t bodyBytes);
