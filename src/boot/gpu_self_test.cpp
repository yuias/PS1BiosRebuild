// The GPU's self-test step.
//
// Implements docs/spec/42-gpu.md GPU-10, as docs/spec/18-boot-self-test.md's step 20.
//
// SELF-10: ROM-resident, and alone among the self-test's steps in that. The relocated
// kernel ends a few bytes below the kernel heap (TAIL-9), so a step that grows has
// nowhere to grow -- and this is the one step whose whole subject is in ROM already.
//
// SYS-11a: ROM-resident by the file, so the vector helpers below are covered too.

#if defined(PSX_SELF_TEST)

#include <psx/gpu.hpp>
#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

#include <stdint.h>

PSX_ROM_UNIT

namespace {

// The vector helpers, in the shape src/kernel/self_test.cpp has them. Duplicated rather
// than shared because SYS-11a makes residency a property of the file: a helper called
// from both sides would have to live on one of them, and the call from the other would be
// the crossing SYS-11 forbids.
//
// SELF-9a: every argument register is "+r". The vector clobbers $t0 and $t1 (SYS-4) and
// a dispatched function is free to write its own arguments, so a register the compiler
// still believes holds a value is how a stale $a0 reached the next call.
int32_t callA0NoArgs(int32_t number) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  __asm__ volatile("jalr %[vector]"
                   : "=r"(v0), "+r"(vector), "+r"(function)
                   : [vector] "r"(vector)
                   : "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  return v0;
}

int32_t callA0OneArg(int32_t number, uint32_t arg) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  register uint32_t a0 __asm__("$4") = arg;
  __asm__ volatile("jalr %[vector]"
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return v0;
}

// The two transfer paths take five and one arguments, and the vector helpers above are
// register-only by construction -- a fifth argument goes on the stack, which inline
// assembly cannot set up without owning the frame. So these two are called through the
// installed A0 table instead, which is where the dispatcher lands anyway, and the
// compiler gets to handle the ABI.
using DmaFn = int32_t (*)(int32_t, int32_t, int32_t, int32_t, const uint32_t*);
using ListFn = void (*)(const uint32_t*);

const uint32_t* a0Table() { return reinterpret_cast<const uint32_t*>(PSX_A0_TABLE); }

// Channel 2's address register, read straight. The GPU group publishes a writer for it
// and no reader, and a diagnostic is not a reason to widen a driver's interface.
uint32_t dma2Madr() { return *reinterpret_cast<volatile uint32_t*>(PSX_DMA2_MADR); }

uint32_t asWord(const void* p) {
  return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
}

// GPU-6a: the block count truncates, so a rectangle of fewer than sixteen words would
// leave BCR's count at zero -- which the channel reads as its maximum, not as nothing.
// Sixteen words is 16x2 pixels and exactly one block, so the transfer is the whole
// rectangle and the step measures the path rather than that arithmetic.
constexpr int32_t kDmaWidth = 16;
constexpr int32_t kDmaHeight = 2;
constexpr uint32_t kDmaWords = 16;

// GPU-7: a linked list is terminated by a node whose header says "no words, no next".
// The channel follows that pointer like any other, so the terminator is also what MADR
// holds once the list is walked -- masked to the 24 bits MADR keeps, which is the same
// value again.
constexpr uint32_t kListTerminator = 0x00FFFFFF;

}  // namespace

extern "C" {

// `scratch` is a caller's RAM buffer of at least kDmaWords + 1 words. It has to be RAM:
// MADR addresses main memory, so ROM data is not a transfer source, and this file has no
// .bss of its own to offer.
int32_t psxSelfTestGpu(uint32_t* scratch) {
  // GP1(00): reset. It is the one command that needs no functioning GPU state.
  callA0OneArg(0x48, 0x00000000);
  const uint32_t stat = static_cast<uint32_t>(callA0NoArgs(0x4D));
  // After a reset the part is ready for a command and no DMA direction is selected,
  // which is exactly the case A0(4Eh)'s first path is written for.
  if ((stat & kPsxGpuStatReadyCommand) == 0) {
    return -1;
  }
  if ((stat & kPsxGpuStatDmaDirection) != 0) {
    return -1;
  }
  if (callA0NoArgs(0x4E) != 0) {
    return -1;
  }
  // GPU-8a: A0(49h) leaks the sync's result, so a 0 here is both "the command went out"
  // and "the sync agreed" -- and GP0(E3) sets a drawing area, which is inert.
  if (callA0OneArg(0x49, 0xE3000000) != 0) {
    return -1;
  }

  // A0(47h): the rectangle by DMA. The destination is the top-left of the framebuffer,
  // which the boot screen clears afterwards, so nothing survives the step to be seen.
  for (uint32_t i = 0; i < kDmaWords; i += 1) {
    scratch[i] = 0;
  }
  (void)reinterpret_cast<DmaFn>(a0Table()[0x47])(0, 0, kDmaWidth, kDmaHeight, scratch);
  // GPU-6: A0(47h) does not wait for the channel, so this sync is the completion check
  // as well as a step -- and it is A0(4Eh)'s *second* shape, the one that waits on the
  // channel and then clears the direction. Nothing had reached it on a CPU before.
  if (callA0NoArgs(0x4E) != 0) {
    return -1;
  }
  // ...and MADR is what says the block actually moved rather than the call merely
  // returning. A channel that was never started leaves it at the address it was given;
  // one that ran leaves it past the block. Without this the step passes with CHCR's start
  // bit cleared, which was measured before it was assumed.
  if (dma2Madr() != asWord(scratch) + kDmaWords * 4) {
    return -1;
  }

  // A0(4Bh): the linked list. One node, empty, which is the shortest list a channel in
  // list mode will accept.
  scratch[kDmaWords] = kListTerminator;
  reinterpret_cast<ListFn>(a0Table()[0x4B])(scratch + kDmaWords);
  // GPU-7 does not wait either, and GPU-7b has just zeroed DICR on the way past: every
  // other channel's DMA interrupt is off from here on. Nothing in the boot depends on
  // one surviving -- CDC-13's psxCdStartDma sets the CD-ROM's enable again on every
  // transfer, which is what puts the disc back within reach of the boot tail.
  if (callA0NoArgs(0x4E) != 0) {
    return -1;
  }
  // The same evidence, in the shape a list leaves it: the channel walked to the
  // terminator and stopped there.
  if (dma2Madr() != kListTerminator) {
    return -1;
  }
  return 0;
}

}  // extern "C"

#endif  // PSX_SELF_TEST
