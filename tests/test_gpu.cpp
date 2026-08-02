// Tests for docs/spec/42-gpu.md.

#include "gpu_stub.hpp"

#include <psx/gpu.hpp>

#include <cstdint>
#include <cstdio>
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

uint32_t g_payload[64];

void fillPayload() {
  for (uint32_t i = 0; i < 64; ++i) {
    g_payload[i] = 0x1000 + i;
  }
}

// -- GPU-2: the sync's two shapes -------------------------------------------------------

void testSyncReturnsWhenTheCommandBitIsAlreadySet() {
  resetTestGpu();
  g_gpuStat = kPsxGpuStatReadyCommand;
  expectEq(psxGpuSync(), 0, "GPU-2: no direction selected and ready");
  // GPU-2: the first path leaves GP1 alone -- only the DMA path clears the direction.
  expectEq(g_gp1Count, 0, "GPU-2: and it writes nothing");
}

void testSyncWaitsForTheCommandBit() {
  resetTestGpu();
  g_gpuStat = 0;
  g_gpuReadyBit = kPsxGpuStatReadyCommand;
  g_gpuReadyAfter = 5;
  expectEq(psxGpuSync(), 0, "GPU-2: it waits and then succeeds");
  expectEq(g_gpuPrintfCalls, 0, "GPU-2: with no diagnostic");
}

void testSyncTimesOutOnTheCommandBit() {
  resetTestGpu();
  g_gpuStat = 0;
  // GPU-2a: the bound is the reference's, so this really does poll 0x10000000 times.
  expectEq(psxGpuSync(), -1, "GPU-2: the bounded wait can fail");
  // GPU-4: it printed and it aborted.
  expectEq(g_gpuPrintfCalls, 1, "GPU-4: one diagnostic");
  expectEq(g_gpuChcr, 0x00000401, "GPU-4: and the abort ran");
}

void testSyncTakesTheDmaPathAndClearsTheDirection() {
  resetTestGpu();
  g_gpuStat = kPsxGpuStatDmaDirection | kPsxGpuStatReadyDma;
  g_gpuChcr = 0;
  expectEq(psxGpuSync(), 0, "GPU-2: the DMA path");
  expectEq(g_gp1Count, 1, "GPU-2: one GP1 write");
  expectEq(g_gp1[0], 0x04000000, "GPU-2: the direction is turned off");
}

void testSyncWaitsForTheChannel() {
  resetTestGpu();
  g_gpuStat = kPsxGpuStatDmaDirection | kPsxGpuStatReadyDma;
  g_gpuChcr = kPsxGpuChcrBusy;
  g_gpuBusyClearsAfter = 4;
  expectEq(psxGpuSync(), 0, "GPU-2: it waits for channel 2");
  expectEq(g_gpuPrintfCalls, 0, "GPU-2: and says nothing");
}

void testSyncTimesOutOnTheChannel() {
  resetTestGpu();
  g_gpuStat = kPsxGpuStatDmaDirection | kPsxGpuStatReadyDma;
  g_gpuChcr = kPsxGpuChcrBusy;
  expectEq(psxGpuSync(), -1, "GPU-2: a channel that never stops fails");
  expectEq(g_gpuPrintfCalls, 1, "GPU-4: one diagnostic");
  // GPU-4: the abort overwrote CHCR, which is also how the busy bit went away.
  expectEq(g_gpuChcr, 0x00000401, "GPU-4: and the abort ran");
}

// GPU-3: the third wait has no bound, so a test can only prove it ends when the bit
// appears -- there is no failing case to test, which is the requirement.
void testTheThirdWaitEndsOnlyWhenTheBitAppears() {
  resetTestGpu();
  g_gpuStat = kPsxGpuStatDmaDirection;
  g_gpuChcr = 0;
  g_gpuReadyBit = kPsxGpuStatReadyDma;
  g_gpuReadyAfter = 9;
  expectEq(psxGpuSync(), 0, "GPU-3: it ends when the GPU becomes ready");
  // GPU-3: and never reports. The reference's report here is unreachable and ours is not
  // written, so a diagnostic appearing would mean one had been invented.
  expectEq(g_gpuPrintfCalls, 0, "GPU-3: with no diagnostic, reachable or otherwise");
}

// -- GPU-5: the rectangle, by CPU --------------------------------------------------------

void testWriteRectSendsTheCommandAndThePayload() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyDma;
  psxGpuWriteRect(0x10, 0x20, 4, 2, g_payload);

  expectEq(g_gp0Count, 3 + 4, "GPU-5: three command words and (4*2)/2 payload words");
  expectEq(g_gp0[0], 0xA0000000, "GPU-5: copy rectangle, CPU to VRAM");
  expectEq(g_gp0[1], 0x00200010, "GPU-5: (ydst << 16) | xdst");
  expectEq(g_gp0[2], 0x00020004, "GPU-5: (ysiz << 16) | xsiz");
  expectEq(g_gp0[3], 0x1000, "GPU-5: then the payload");
  expectEq(g_gp0[6], 0x1003, "GPU-5: to the last word");
}

void testWriteRectDropsAnOddPixel() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyDma;
  psxGpuWriteRect(0, 0, 3, 1, g_payload);
  // GPU-5: one word per two pixels, truncating.
  expectEq(g_gp0Count, 3 + 1, "GPU-5: three pixels are one word, not two");
}

void testWriteRectReportsAndKeepsWaiting() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = 0;
  // GPU-3: the bound is 0x100000 and reaching it does NOT end the wait -- the reference
  // reports and falls back into the loop. So the bit has to appear for this to return,
  // and it appears well after the report.
  g_gpuReadyBit = kPsxGpuStatReadyDma;
  g_gpuReadyAfter = kPsxGpuWriteRectPolls + 8;
  psxGpuWriteRect(0, 0, 2, 1, g_payload);
  expectEq(g_gpuPrintfCalls, 1, "GPU-3: it reported once");
  expectEq(g_gp0Count, 3 + 1, "GPU-3: and then carried on and did the transfer");
}

void testWriteRectLeaksTheAdvancedPointer() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyDma;
  // GPU-8a: not a result -- what the reference leaves in $v0.
  const int32_t answer = psxGpuWriteRect(0, 0, 4, 2, g_payload);
  expectEq(answer, static_cast<int32_t>(reinterpret_cast<uintptr_t>(g_payload + 4)),
           "GPU-8a: the advanced source pointer");

  resetTestGpu();
  g_gpuStat = kPsxGpuStatReadyDma;
  expectEq(psxGpuWriteRect(0, 0, 0, 0, g_payload), 0, "GPU-8a: and 0 for an empty one");
}

// -- GPU-6: the rectangle, by DMA --------------------------------------------------------

void testSendDmaArmsChannelTwo() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  psxGpuSendDma(0x10, 0x20, 8, 8, g_payload);

  expectEq(g_gp0Count, 3, "GPU-6: three command words and no payload");
  expectEq(g_gp1[g_gp1Count - 1], 0x04000002, "GPU-6: direction CPU to GPU");
  expectEq(g_gpuDpcr & kPsxGpuDpcrChannel2, kPsxGpuDpcrChannel2, "GPU-6: channel enabled");
  expectEq(g_gpuMadr, static_cast<long>(reinterpret_cast<uintptr_t>(g_payload)) & 0xFFFFFFFF,
           "GPU-6: MADR is the source");
  // (8*8)/2 = 32 words = 2 blocks of 16.
  expectEq(g_gpuBcr, 0x00020010, "GPU-6: two blocks of sixteen");
  expectEq(g_gpuChcr, 0x01000201, "GPU-6: started, sync mode 1, from RAM");
}

void testSendDmaTruncatesTheBlockCount() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  // (12*4)/2 = 24 words, which is one and a half blocks.
  psxGpuSendDma(0, 0, 12, 4, g_payload);
  // GPU-6a: one block. Eight words are silently not moved, and nothing reports it.
  expectEq(g_gpuBcr, 0x00010010, "GPU-6a: 24 words become one block of sixteen");
}

void testSendDmaIgnoresAFailedSync() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = 0;
  // GPU-6: the sync times out, and the transfer is queued anyway.
  psxGpuSendDma(0, 0, 2, 1, g_payload);
  expectEq(g_gpuPrintfCalls, 1, "GPU-6: the sync reported");
  expectEq(g_gpuChcr, 0x01000201, "GPU-6: and the channel was started regardless");
}

void testSendDmaLeaksTheGp0Address() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  // GPU-8a.
  expectEq(psxGpuSendDma(0, 0, 2, 1, g_payload), 0x1F801810, "GPU-8a: GP0's own address");
}

// -- GPU-7: the linked list ---------------------------------------------------------------

void testSendListArmsTheChannelAndClearsDicr() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  g_gpuDicr = 0x00880000;
  psxGpuSendList(g_payload);

  expectEq(g_gp1[g_gp1Count - 1], 0x04000002, "GPU-7: direction CPU to GPU");
  // GPU-7b: the whole register, so every other channel's interrupt goes with it.
  expect(g_gpuDicrCleared, "GPU-7b: DICR was written");
  expectEq(g_gpuDicr, 0, "GPU-7b: and written with zero, not masked");
  expectEq(g_gpuBcr, 0, "GPU-7: BCR is zero for a linked list");
  expectEq(g_gpuChcr, 0x01000401, "GPU-7: started, sync mode 2");
}

void testSendListPrintsThreeLines() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  psxGpuSendList(g_payload);
  // GPU-7a: unconditional, on every call. Tracing that shipped.
  expectEq(g_gpuPrintfCalls, 3, "GPU-7a: three lines on stdout");
}

void testSendListCarriesTheListPointer() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  g_gpuPrintfFirstArg = 0;
  psxGpuSendList(g_payload);
  // GPU-7a: only the first of the three carries an argument, so the recorded value is
  // still the first message's after all three have run.
  expectEq(g_gpuPrintfFirstArg,
           static_cast<long>(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_payload))),
           "GPU-7a: the first line carries the list pointer");
}

// -- GPU-8: the small ones -----------------------------------------------------------------

void testControlDoesNotSync() {
  resetTestGpu();
  // GPU-8: no sync, so a GPU that is not ready still takes the command. A sync here would
  // hang on GPU-3's unbounded wait, which is what makes this observable at all.
  g_gpuStat = 0;
  psxGpuControl(0x08000000);
  expectEq(g_gp1Count, 1, "GPU-8: one GP1 write");
  expectEq(g_gp1[0], 0x08000000, "GPU-8: the caller's command");
  expectEq(g_gpuPrintfCalls, 0, "GPU-8: and no wait happened");
}

void testCommandSyncsAndLeaksTheResult() {
  resetTestGpu();
  g_gpuStat = kPsxGpuStatReadyCommand;
  expectEq(psxGpuCommand(0xE1000400), 0, "GPU-8a: the sync's result");
  expectEq(g_gp0[0], 0xE1000400, "GPU-8: and the command reached GP0");

  resetTestGpu();
  g_gpuStat = 0;
  // GPU-8a: -1 is the only way a caller of this entry point learns the sync timed out.
  expectEq(psxGpuCommand(0xE1000400), -1, "GPU-8a: and its failure");
  expectEq(g_gp0Count, 1, "GPU-8: the command is written even so");
}

void testCommandWordsAlwaysAnswersZero() {
  resetTestGpu();
  fillPayload();
  g_gpuStat = kPsxGpuStatReadyCommand;
  expectEq(psxGpuCommandWords(g_payload, 5), 0, "GPU-8a: 0, always");
  expectEq(g_gp0Count, 5, "GPU-8: five words");
  expectEq(g_gp0[4], 0x1004, "GPU-8: in order");

  resetTestGpu();
  g_gpuStat = 0;
  // GPU-8a: 0 even when the sync failed, so the failure is invisible here.
  expectEq(psxGpuCommandWords(g_payload, 1), 0, "GPU-8a: including after a timeout");
}

void testAbortDoesNotResetTheGpu() {
  resetTestGpu();
  psxGpuAbort();
  expectEq(g_gpuChcr, 0x00000401, "GPU-8: the channel is stopped");
  expectEq(g_gp1Count, 3, "GPU-8: three GP1 commands");
  expectEq(g_gp1[0], 0x04000000, "GPU-8: direction off");
  expectEq(g_gp1[1], 0x02000000, "GPU-8: acknowledge the GPU's interrupt");
  expectEq(g_gp1[2], 0x01000000, "GPU-8: reset the command buffer");
  // GPU-8: there is no GP1(00), so the display survives an abort.
  for (uint32_t i = 0; i < g_gp1Count; ++i) {
    expect(g_gp1[i] != 0x00000000, "GPU-8: and no GP1(00) reset");
  }
}

void testStatusIsTheOnlyHonestReader() {
  resetTestGpu();
  g_gpuStat = 0x1C000000;
  expectEq(psxGpuStatus(), 0x1C000000, "GPU-8: GPUSTAT, unmodified");
}

}  // namespace

int main() {
  testSyncReturnsWhenTheCommandBitIsAlreadySet();
  testSyncWaitsForTheCommandBit();
  testSyncTimesOutOnTheCommandBit();
  testSyncTakesTheDmaPathAndClearsTheDirection();
  testSyncWaitsForTheChannel();
  testSyncTimesOutOnTheChannel();
  testTheThirdWaitEndsOnlyWhenTheBitAppears();

  testWriteRectSendsTheCommandAndThePayload();
  testWriteRectDropsAnOddPixel();
  testWriteRectReportsAndKeepsWaiting();
  testWriteRectLeaksTheAdvancedPointer();

  testSendDmaArmsChannelTwo();
  testSendDmaTruncatesTheBlockCount();
  testSendDmaIgnoresAFailedSync();
  testSendDmaLeaksTheGp0Address();

  testSendListArmsTheChannelAndClearsDicr();
  testSendListPrintsThreeLines();
  testSendListCarriesTheListPointer();

  testControlDoesNotSync();
  testCommandSyncsAndLeaksTheResult();
  testCommandWordsAlwaysAnswersZero();
  testAbortDoesNotResetTheGpu();
  testStatusIsTheOnlyHonestReader();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all gpu tests passed\n");
  return 0;
}
