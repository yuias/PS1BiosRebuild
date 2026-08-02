// The GPU's target-only calls.
//
// Implements docs/spec/42-gpu.md, GPU-1a.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/gpu.cpp calls into this, and a `jal`
// cannot cross between ROM and the relocated kernel.
//
// The reference reaches all seven registers through a pointer table in ROM data at
// 0xBFC0DE90. Ours are constants, which is CDI-2's arrangement for the same reason: one
// point of substitution, one instruction shorter, and tests/ replaces these accessors
// rather than a table.

#include <psx/gpu.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

volatile uint32_t* reg(uint32_t address) {
  return reinterpret_cast<volatile uint32_t*>(address);
}

}  // namespace

extern "C" {

void psxGpuWriteGp0(uint32_t value) { *reg(PSX_GPU_GP0) = value; }
void psxGpuWriteGp1(uint32_t value) { *reg(PSX_GPU_GP1) = value; }

// GP1 reads back as GPUSTAT; the same address is a command port written and a status
// register read.
uint32_t psxGpuReadStat() { return *reg(PSX_GPU_GP1); }

uint32_t psxGpuReadChcr() { return *reg(PSX_DMA2_CHCR); }
void psxGpuWriteChcr(uint32_t value) { *reg(PSX_DMA2_CHCR) = value; }
void psxGpuWriteMadr(uint32_t value) { *reg(PSX_DMA2_MADR) = value; }
void psxGpuWriteBcr(uint32_t value) { *reg(PSX_DMA2_BCR) = value; }

// GPU-6: read-modify-write, because DPCR holds every channel's priority and enable in one
// word (CDC-13's reason, one channel along).
void psxGpuEnableChannel() { *reg(PSX_DPCR) |= kPsxGpuDpcrChannel2; }

// GPU-7b: a whole-register store, which is what makes it every channel's business.
void psxGpuClearDicr() { *reg(PSX_DICR) = 0; }

}  // extern "C"
