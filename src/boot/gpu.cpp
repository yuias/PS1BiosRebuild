// The GPU.
//
// Implements docs/spec/42-gpu.md.
//
// A-functions, so ROM-resident (SYS-10). psxPrintf is ROM-resident too, so the
// diagnostics are direct calls and SYS-11 does not apply.

#include <psx/gpu.hpp>

#include <psx/hardware.inc>
#include <psx/printf.hpp>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// GPU-4a: the calls are reproduced with their argument lists, because that is what
// reaches stdout and what a caller who replaced printf observes. The words are ours
// (docs/clean-room-policy.md rule 3, PAD-4a's precedent).
const char kTimeoutFormat[] = "gpu: %s did not become ready (stat=%08x)\n";
const char kNameSync[] = "sync";
const char kNameSyncChannel[] = "sync/channel";
const char kNameWriteRect[] = "write-rect";
// GPU-7a: three unconditional lines on every linked-list transfer.
const char kListStart[] = "gpu: list %08x\n";
const char kListArmed[] = "gpu: list armed\n";
const char kListRunning[] = "gpu: list running\n";

// GPU-4: print, abort, and return -- and the return is what lets GPU-5's wait carry on.
void report(const char* name) {
  // Sampled here rather than inside the call, as the reference has it, so what prints is
  // the value at the moment of the report.
  const uint32_t status = psxGpuReadStat();
  psxPrintf(kTimeoutFormat, name, status);
  psxGpuAbort();
}

// GPU-5, GPU-6: the two coordinate words, packed the same way by both.
uint32_t packWords(int32_t low, int32_t high) {
  return (static_cast<uint32_t>(high) << 16) | (static_cast<uint32_t>(low) & 0xFFFF);
}

// GPU-5, GPU-6: one 32-bit word per two pixels, and the division truncates -- an odd
// pixel count drops the last one. Unsigned, so a product with the top bit set is not
// treated as negative.
uint32_t rectWords(int32_t xsiz, int32_t ysiz) {
  return (static_cast<uint32_t>(xsiz) * static_cast<uint32_t>(ysiz)) >> 1;
}

}  // namespace

extern "C" {

// -- GPU-2, GPU-3: the sync --------------------------------------------------------------

int32_t psxGpuSync() {
  if ((psxGpuReadStat() & kPsxGpuStatDmaDirection) == 0) {
    // No DMA direction selected: wait for the command bit and leave GP1 alone. The two
    // paths are not interchangeable -- only the other one clears the direction.
    if ((psxGpuReadStat() & kPsxGpuStatReadyCommand) != 0) {
      return 0;
    }
    for (uint32_t polls = kPsxGpuSyncPolls; polls != 0; polls -= 1) {
      if ((psxGpuReadStat() & kPsxGpuStatReadyCommand) != 0) {
        return 0;
      }
    }
    report(kNameSync);
    return -1;
  }

  if ((psxGpuReadChcr() & kPsxGpuChcrBusy) != 0) {
    uint32_t polls = kPsxGpuSyncPolls;
    while (polls != 0 && (psxGpuReadChcr() & kPsxGpuChcrBusy) != 0) {
      polls -= 1;
    }
    if (polls == 0) {
      report(kNameSyncChannel);
      return -1;
    }
  }

  // GPU-3: no counter. The reference's is assigned in a branch delay slot on both paths
  // into the test that follows, so the test always passes and the report after it is
  // unreachable -- which is why there is no report here. A GPU that never asserts the bit
  // hangs, silently, and that is reproduced rather than defended against.
  while ((psxGpuReadStat() & kPsxGpuStatReadyDma) == 0) {
  }
  psxGpuWriteGp1(0x04000000);
  return 0;
}

// -- GPU-5: the rectangle, by CPU ----------------------------------------------------

int32_t psxGpuWriteRect(int32_t xdst, int32_t ydst, int32_t xsiz, int32_t ysiz,
                        const uint32_t* src) {
  if ((psxGpuReadStat() & kPsxGpuStatReadyDma) == 0) {
    // GPU-3: the report does not end the wait -- the reference falls back into the loop,
    // and its counter then wraps, so a second report is 2^32 iterations away.
    uint32_t polls = kPsxGpuWriteRectPolls;
    while ((psxGpuReadStat() & kPsxGpuStatReadyDma) == 0) {
      if (polls == 0) {
        report(kNameWriteRect);
      }
      polls -= 1;
    }
  }

  psxGpuWriteGp0(0xA0000000);
  psxGpuWriteGp0(packWords(xdst, ydst));
  psxGpuWriteGp0(packWords(xsiz, ysiz));

  const uint32_t words = rectWords(xsiz, ysiz);
  const uint32_t* cursor = src;
  for (uint32_t i = 0; i < words; i += 1) {
    psxGpuWriteGp0(*cursor);
    cursor += 1;
  }
  // GPU-8a: the advanced pointer, or 0 for an empty rectangle -- what the reference
  // leaves in $v0 rather than a result it means to give.
  return words != 0 ? static_cast<int32_t>(reinterpret_cast<uintptr_t>(cursor)) : 0;
}

// -- GPU-6: the rectangle, by DMA ------------------------------------------------------

int32_t psxGpuSendDma(int32_t xdst, int32_t ydst, int32_t xsiz, int32_t ysiz,
                      const uint32_t* src) {
  // GPU-6: the -1 is discarded, so a timed-out GPU still gets a transfer queued at it.
  (void)psxGpuSync();

  psxGpuWriteGp0(0xA0000000);
  psxGpuWriteGp0(packWords(xdst, ydst));
  psxGpuWriteGp0(packWords(xsiz, ysiz));

  psxGpuWriteGp1(0x04000002);
  psxGpuEnableChannel();
  psxGpuWriteMadr(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(src)));
  // GPU-6a: truncating, so a word count that is not a multiple of sixteen moves less than
  // it was asked to and reports nothing. psxGpuWriteRect moves all of it.
  psxGpuWriteBcr(((rectWords(xsiz, ysiz) / 16) << 16) | 0x10);
  psxGpuWriteChcr(0x01000201);
  // GPU-6: it does not wait for completion. The next call's psxGpuSync is what waits.
  // GPU-8a: GP0's own address is what the reference leaves in $v0 here.
  return static_cast<int32_t>(PSX_GPU_GP0);
}

// -- GPU-7: the linked list --------------------------------------------------------------

void psxGpuSendList(const uint32_t* list) {
  const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(list));
  // GPU-7a: unconditional, on every call.
  psxPrintf(kListStart, address);
  (void)psxGpuSync();

  psxGpuWriteGp1(0x04000002);
  // GPU-7b: the whole register, not channel 2's part of it -- so this disables every
  // other channel's DMA interrupt, the CD-ROM's included.
  psxGpuClearDicr();
  psxGpuEnableChannel();
  psxGpuWriteMadr(address);
  // GPU-7a: the reference writes BCR and CHCR in the two printf calls' branch delay
  // slots, so each register is written before the message that follows it.
  psxGpuWriteBcr(0);
  psxPrintf(kListArmed);
  psxGpuWriteChcr(0x01000401);
  psxPrintf(kListRunning);
  // GPU-8a: void. The reference leaks printf's character count, which depends on the text
  // GPU-4a makes ours, so it is not a value that can be reproduced faithfully.
}

// -- GPU-8: the small ones ---------------------------------------------------------------

void psxGpuControl(uint32_t cmd) {
  // GPU-8: no sync. GP1 is the control port and takes commands whatever the drawing side
  // is doing, so this is the only one of the nine that does not depend on psxGpuSync.
  psxGpuWriteGp1(cmd);
}

int32_t psxGpuCommand(uint32_t cmd) {
  const int32_t synced = psxGpuSync();
  psxGpuWriteGp0(cmd);
  // GPU-8a: the sync's result, which the reference leaves behind rather than returns --
  // and which is the only way a caller of this entry point learns the sync timed out.
  return synced;
}

int32_t psxGpuCommandWords(const uint32_t* src, int32_t n) {
  (void)psxGpuSync();
  const uint32_t* cursor = src;
  for (int32_t i = 0; i < n; i += 1) {
    psxGpuWriteGp0(*cursor);
    cursor += 1;
  }
  // GPU-8a: 0, always -- the reference's loop counter is what ends up in $v0.
  return 0;
}

void psxGpuAbort() {
  psxGpuWriteChcr(0x00000401);
  psxGpuWriteGp1(0x04000000);
  psxGpuWriteGp1(0x02000000);
  psxGpuWriteGp1(0x01000000);
  // GPU-8: there is no GP1(00) here, so the display mode, the drawing area and the
  // display range all survive an abort.
}

uint32_t psxGpuStatus() { return psxGpuReadStat(); }

}  // extern "C"
