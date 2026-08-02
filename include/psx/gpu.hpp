#pragma once

// The GPU: A0(46h)-A0(4Eh).
//
// Implements docs/spec/42-gpu.md.
//
// Nine entry points, one sync everything funnels through, and no state at all -- what the
// driver knows it reads back out of GPUSTAT every time.
//
// Two things catch callers out:
//
//   * Neither of the two waits for the ready bit can fail (GPU-3). A GPU that never
//     reports ready hangs the machine, and on the psxGpuSync path it does so silently.
//   * psxGpuSendDma's block count truncates, so it can move less than it was asked to and
//     say nothing (GPU-6a). psxGpuWriteRect, doing the same job, moves all of it.

#include <stdint.h>

extern "C" {

// GPU-2: GPUSTAT's bits this group tests.
inline constexpr uint32_t kPsxGpuStatDmaDirection = 0x60000000;
inline constexpr uint32_t kPsxGpuStatReadyCommand = 0x10000000;
inline constexpr uint32_t kPsxGpuStatReadyDma = 0x04000000;
// DMA channel 2's busy bit, and the DPCR bit that enables the channel at all.
inline constexpr uint32_t kPsxGpuChcrBusy = 0x01000000;
inline constexpr uint32_t kPsxGpuDpcrChannel2 = 0x800;

// GPU-2a: the reference's bound, and GPU-5's shorter one.
inline constexpr uint32_t kPsxGpuSyncPolls = 0x10000000;
inline constexpr uint32_t kPsxGpuWriteRectPolls = 0x100000;

// A0(46h)-A0(4Eh). GPU-8a: only the last two answer anything meant as a result; four of
// the others reproduce a value the reference leaves in $v0 without meaning to.
int32_t psxGpuWriteRect(int32_t xdst, int32_t ydst, int32_t xsiz, int32_t ysiz,
                        const uint32_t* src);
int32_t psxGpuSendDma(int32_t xdst, int32_t ydst, int32_t xsiz, int32_t ysiz,
                      const uint32_t* src);
void psxGpuControl(uint32_t cmd);
int32_t psxGpuCommand(uint32_t cmd);
int32_t psxGpuCommandWords(const uint32_t* src, int32_t n);
void psxGpuSendList(const uint32_t* list);
void psxGpuAbort();
uint32_t psxGpuStatus();
int32_t psxGpuSync();

// -- Per-configuration ------------------------------------------------------------------
//
// GPU-1a. The seven registers, as constants in src/boot/gpu_rom_shim.cpp -- CDI-2's
// arrangement, for the same reason. tests/ substitutes these and nothing else.

void psxGpuWriteGp0(uint32_t value);
void psxGpuWriteGp1(uint32_t value);
uint32_t psxGpuReadStat();
uint32_t psxGpuReadChcr();
void psxGpuWriteChcr(uint32_t value);
void psxGpuWriteMadr(uint32_t value);
void psxGpuWriteBcr(uint32_t value);
// GPU-7b: read-modify-write for DPCR, and a whole-register store for DICR.
void psxGpuEnableChannel();
void psxGpuClearDicr();

}  // extern "C"
