// Tests for docs/spec/43-program-loader.md.
//
// LOAD-5a: psxExec itself is assembly and cannot run here. What of it is logic --
// psxExecZeroBss -- is covered; psxLoadExec is not called either, because LOAD-6d says it
// never returns.

#include "loader_stub.hpp"

#include <psx/loader.hpp>

#include <sys/mman.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

void expectName(const char* actual, const char* expected, std::string_view what) {
  if (std::strcmp(actual, expected) != 0) {
    std::printf("FAIL: %.*s (got \"%s\", want \"%s\")\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

// Where a test's "program" lands, so LOAD-4's unvalidated destination has somewhere real.
uint8_t g_destination[512];

// LOAD-2's header holds 32-bit target addresses, and psxExecZeroBss dereferences one. On
// a 64-bit host an ordinary buffer's address does not survive the round trip, so the BSS
// tests get a page mapped low enough to.
uint8_t* g_lowBuffer = nullptr;
inline constexpr uint32_t kLowBufferSize = 4096;

bool mapLowBuffer() {
  void* p = mmap(reinterpret_cast<void*>(0x10000000), kLowBufferSize,
                 PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (p == MAP_FAILED) {
    return false;
  }
  g_lowBuffer = static_cast<uint8_t*>(p);
  return reinterpret_cast<uintptr_t>(g_lowBuffer) <= 0xFFFFFFFFu;
}

// LOAD-2: the sixty-byte structure, as fifteen words.
void buildHeader(uint32_t* words, uint32_t textAddr, uint32_t textSize) {
  std::memset(words, 0, static_cast<size_t>(kPsxExecHeaderBytes));
  words[0] = 0xDEADBEEF;                 // pc0
  words[1] = 0x11112222;                 // gp0
  words[2] = textAddr;
  words[3] = textSize;
}

// -- LOAD-3: the header ------------------------------------------------------------------

void testLoadHeaderReadsOneSectorForSixtyBytes() {
  resetTestLoader();
  uint32_t header[15];
  buildHeader(header, 0, 0);
  testLoaderFile(kPsxExecSectorBytes, header, 0);

  PsxExecHeader exec;
  expectEq(psxLoadHeader("cdrom:\\X.EXE", &exec), 1, "LOAD-3: it succeeds");
  expectEq(g_loaderReads, 1, "LOAD-3: one read");
  expectEq(g_loaderLastReadLength, kPsxExecSectorBytes, "LOAD-3: of a whole sector");
  expectEq(exec.pc0, 0xDEADBEEF, "LOAD-3: the structure came from offset 0x10");
  expectEq(exec.gp0, 0x11112222, "LOAD-3: all of it");
  expectEq(g_loaderCloses, 1, "LOAD-3: and the descriptor was closed");
  // LOAD-3: mode 1, the bit nothing anywhere tests.
  expectEq(g_loaderLastOpenMode, 1, "LOAD-3: opened with mode 1");
}

void testLoadHeaderIgnoresTheSignature() {
  resetTestLoader();
  uint32_t header[15];
  buildHeader(header, 0, 0);
  testLoaderFile(kPsxExecSectorBytes, header, 0);
  // LOAD-3: there is no signature check at all, so a sector of anything is a header.
  std::memset(g_loaderFile, 0x5A, kPsxExecHeaderOffset);
  PsxExecHeader exec;
  expectEq(psxLoadHeader("x", &exec), 1, "LOAD-3: any sector is accepted");
}

void testAShortFileFails() {
  resetTestLoader();
  uint32_t header[15];
  buildHeader(header, 0, 0);
  // LOAD-3: one byte short of a sector.
  testLoaderFile(kPsxExecSectorBytes - 1, header, 0);
  PsxExecHeader exec;
  expectEq(psxLoadHeader("x", &exec), 0, "LOAD-3: a short read fails");
  expectEq(g_loaderCloses, 1, "LOAD-3: and it still closes");
}

void testAFailedOpenFails() {
  resetTestLoader();
  g_loaderOpenFails = true;
  PsxExecHeader exec;
  expectEq(psxLoadHeader("x", &exec), 0, "LOAD-3: a failed open fails");
  expectEq(g_loaderReads, 0, "LOAD-3: without reading");
  expectEq(g_loaderCloses, 0, "LOAD-3: or closing");
}

// -- LOAD-4: the program --------------------------------------------------------------

void testLoadReadsTheBodyWhereTheFileSaysTo() {
  resetTestLoader();
  uint32_t header[15];
  // A target address, not a host one: LOAD-4's point is that whatever the file says is
  // obeyed, and the stub redirects the bytes somewhere this process owns.
  buildHeader(header, 0x80010000, 64);
  testLoaderFile(kPsxExecSectorBytes, header, 64);
  for (uint32_t i = 0; i < 64; ++i) {
    g_loaderFile[kPsxExecSectorBytes + i] = static_cast<uint8_t>(i + 1);
  }
  std::memset(g_destination, 0, sizeof(g_destination));
  g_loaderBodyDestination = g_destination;

  PsxExecHeader exec;
  expectEq(psxLoad("x", &exec), 1, "LOAD-4: it succeeds");
  expectEq(g_loaderReads, 2, "LOAD-4: two reads");
  // LOAD-4: the destination and the length come straight out of the file.
  expectEq(g_loaderLastReadAddr, 0x80010000, "LOAD-4: to the file's own address");
  expectEq(g_loaderLastReadLength, 64, "LOAD-4: for the file's own length");
  expectEq(g_destination[0], 1, "LOAD-4: and the body arrived");
  expectEq(g_destination[63], 64, "LOAD-4: all of it");
  // LOAD-4: after the read, before the return.
  expectEq(g_loaderFlushes, 1, "LOAD-4: the cache was flushed");
  expectEq(g_loaderFlushAfterReads, 2, "LOAD-4: after the second read, not before");
}

void testLoadAnswersOneEvenWhenTheBodyIsShort() {
  resetTestLoader();
  uint32_t header[15];
  buildHeader(header, 0x80010000, 256);
  // LOAD-4: the header is whole and the body is not.
  testLoaderFile(kPsxExecSectorBytes, header, 4);
  g_loaderBodyDestination = g_destination;

  PsxExecHeader exec;
  expectEq(psxLoad("x", &exec), 1, "LOAD-4: a partial load still answers 1");
  expectEq(g_loaderFlushes, 1, "LOAD-4: and still flushes");
}

void testLoadFailsOnlyOnTheHeader() {
  resetTestLoader();
  uint32_t header[15];
  buildHeader(header, 0, 0);
  testLoaderFile(kPsxExecSectorBytes - 1, header, 0);
  PsxExecHeader exec;
  expectEq(psxLoad("x", &exec), 0, "LOAD-4: only the header's failure is reported");
  expectEq(g_loaderReads, 1, "LOAD-4: and the body is not attempted");
  expectEq(g_loaderFlushes, 0, "LOAD-4: nor the flush");
}

// -- LOAD-3a: one buffer --------------------------------------------------------------

void testTwoLoadsShareOneSectorBuffer() {
  resetTestLoader();
  uint32_t first[15];
  buildHeader(first, 0, 0);
  first[0] = 0xAAAAAAAA;
  testLoaderFile(kPsxExecSectorBytes, first, 0);
  PsxExecHeader a;
  psxLoadHeader("a", &a);

  uint32_t second[15];
  buildHeader(second, 0, 0);
  second[0] = 0xBBBBBBBB;
  testLoaderFile(kPsxExecSectorBytes, second, 0);
  PsxExecHeader b;
  psxLoadHeader("b", &b);

  // LOAD-3a: the structures are the caller's, so both survive -- what is shared is the
  // sector underneath, which only matters to a caller that overlaps two loads.
  expectEq(a.pc0, 0xAAAAAAAA, "LOAD-3a: the first caller's copy is its own");
  expectEq(b.pc0, 0xBBBBBBBB, "LOAD-3a: and the second's is too");
}

// -- LOAD-5: the BSS ---------------------------------------------------------------------

void zeroBss(uint32_t size) {
  std::memset(g_lowBuffer, 0xFF, kLowBufferSize);
  PsxExecHeader exec;
  std::memset(&exec, 0, sizeof(exec));
  exec.bss_addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_lowBuffer));
  exec.bss_size = size;
  psxExecZeroBss(&exec);
}

void testBssIsZeroedByWords() {
  zeroBss(16);
  expectEq(g_lowBuffer[15], 0, "LOAD-5: sixteen bytes cleared");
  expectEq(g_lowBuffer[16], 0xFF, "LOAD-5: and not one more");
}

void testAnUnalignedBssSizeOverruns() {
  // LOAD-5: by words, and no alignment check -- 13 bytes clears 16.
  zeroBss(13);
  expectEq(g_lowBuffer[12], 0, "LOAD-5: the asked-for bytes are cleared");
  expectEq(g_lowBuffer[15], 0, "LOAD-5: and three past the end are too");
  expectEq(g_lowBuffer[16], 0xFF, "LOAD-5: but the next word is not touched");
}

void testAZeroBssIsSkipped() {
  zeroBss(0);
  expectEq(g_lowBuffer[0], 0xFF, "LOAD-5: a zero b_size clears nothing");
}

// -- LOAD-6a: the name -------------------------------------------------------------------

void testTheNameIsUppercasedAfterThePrefix() {
  char out[128];
  psxLoadExecNormaliseName("cdrom:\\dir\\prog.exe", out);
  // LOAD-6a: the prefix is verbatim, the rest is uppercased, and ";1" is appended.
  expectName(out, "cdrom:\\DIR\\PROG.EXE;1", "LOAD-6a: prefix kept, rest uppercased");
}

void testAnExistingVersionSuffixIsLeftAlone() {
  char out[128];
  psxLoadExecNormaliseName("cdrom:PROG.EXE;2", out);
  expectName(out, "cdrom:PROG.EXE;2", "LOAD-6a: an existing ';' stops the append");
}

void testANameWithNoPrefixIsNotUppercasedAtAll() {
  char out[128];
  psxLoadExecNormaliseName("prog.exe", out);
  // LOAD-6a: the prefix copy stops on the character *after* the one it stored, so with no
  // ':' anywhere it swallows the whole name and the toupper loop gets only the
  // terminator. The version suffix is still appended.
  expectName(out, "prog.exe;1", "LOAD-6a: no prefix means nothing is uppercased");
}

void testANameStartingWithAColon() {
  char out[128];
  psxLoadExecNormaliseName(":prog.exe", out);
  expectName(out, ":PROG.EXE;1", "LOAD-6a: a leading ':' skips the prefix copy");
}

void testAnEmptyName() {
  char out[128];
  psxLoadExecNormaliseName("", out);
  // LOAD-6a: nothing to uppercase, no ';' anywhere, so the suffix is all there is.
  expectName(out, ";1", "LOAD-6a: an empty name becomes the suffix alone");
}

void testAMemoryCardPathGetsOneToo() {
  char out[128];
  psxLoadExecNormaliseName("bu00:SAVE", out);
  // LOAD-6a: applied whatever the device is, and DIR-9's names are patterns, so this is
  // a literal ';' in a name that cannot contain one.
  expectName(out, "bu00:SAVE;1", "LOAD-6a: a card path gets a version suffix");
}

}  // namespace

int main() {
  if (!mapLowBuffer()) {
    std::printf("test_loader: could not map a buffer below 4 GiB\n");
    return 1;
  }

  testLoadHeaderReadsOneSectorForSixtyBytes();
  testLoadHeaderIgnoresTheSignature();
  testAShortFileFails();
  testAFailedOpenFails();

  testLoadReadsTheBodyWhereTheFileSaysTo();
  testLoadAnswersOneEvenWhenTheBodyIsShort();
  testLoadFailsOnlyOnTheHeader();
  testTwoLoadsShareOneSectorBuffer();

  testBssIsZeroedByWords();
  testAnUnalignedBssSizeOverruns();
  testAZeroBssIsSkipped();

  testTheNameIsUppercasedAfterThePrefix();
  testAnExistingVersionSuffixIsLeftAlone();
  testANameWithNoPrefixIsNotUppercasedAtAll();
  testANameStartingWithAColon();
  testAnEmptyName();
  testAMemoryCardPathGetsOneToo();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all loader tests passed\n");
  return 0;
}
