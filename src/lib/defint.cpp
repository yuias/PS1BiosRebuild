// The default interrupt node's decision logic and its auto-acknowledge flags.
//
// Implements docs/spec/19-default-interrupts.md, DEFI-3, DEFI-5, DEFI-6 and DEFI-8.
//
// Portable and host-tested; the register access and the node itself live in
// src/kernel/defint_shim.cpp. The acknowledge word is the part worth testing away from
// hardware: with no flags set it is 0xFFFFFFFF, which clears nothing, and that is easy to
// get backwards.

#include <psx/defint.hpp>

namespace {

// DEFI-3: order, not bit order. Preserved because it decides the sequence of deliveries
// when several sources are pending in one exception, which software can observe.
struct Source {
  uint32_t bit;
  int32_t class_;
};

constexpr Source kSources[kPsxDefIntSourceCount] = {
    {1u << 2, static_cast<int32_t>(0xF0000003)},   // CD-ROM
    {1u << 9, static_cast<int32_t>(0xF0000009)},   // SPU
    {1u << 1, static_cast<int32_t>(0xF0000002)},   // GPU
    {1u << 10, static_cast<int32_t>(0xF000000A)},  // PIO
    {1u << 8, static_cast<int32_t>(0xF000000B)},   // SIO
    {1u << 0, static_cast<int32_t>(0xF0000001)},   // VBLANK
    {1u << 4, static_cast<int32_t>(0xF0000005)},   // Timer 0
    {1u << 5, static_cast<int32_t>(0xF0000006)},   // Timer 1
    // DEFI-3a: Timer 1's class again, not 0xF0000007. Identical in all three reference
    // images, and the effect is observable -- an event on 0xF0000006 sees two timers and
    // one on 0xF0000007 sees none -- so HEAP-0 says reproduce it.
    {1u << 6, static_cast<int32_t>(0xF0000006)},   // Timer 2
    {1u << 7, static_cast<int32_t>(0xF0000008)},   // controller / memory card
    {1u << 3, static_cast<int32_t>(0xF0000004)},   // DMA
};

// DEFI-2: zeroed by psxInitDefInt, which is what makes the default acknowledge a no-op.
int32_t g_autoAck[kPsxDefIntSourceCount];

}  // namespace

extern "C" {

uint32_t psxDefIntBit(uint32_t order) { return kSources[order].bit; }

int32_t psxDefIntEventClass(uint32_t order) { return kSources[order].class_; }

bool psxDefIntPending(uint32_t order, uint32_t i_stat, uint32_t i_mask) {
  const uint32_t bit = kSources[order].bit;
  // Both, as in IRQ-5.
  return (i_mask & bit) != 0 && (i_stat & bit) != 0;
}

void psxSetIrqAutoAck(int32_t spec, int32_t flag) {
  if (spec < 0 || static_cast<uint32_t>(spec) >= kPsxDefIntSourceCount) {
    // DEFI-6: the reference writes past its table. HEAP-0 -- undefined behaviour, not an
    // observable result, so it is bounded rather than copied. Same call as RCNT-8.
    return;
  }
  g_autoAck[spec] = flag;
}

uint32_t psxDefIntAckWord() {
  uint32_t mask = 0;
  // Indexed by I_STAT bit number, not by the order above.
  for (uint32_t bit = 0; bit < kPsxDefIntSourceCount; ++bit) {
    if (g_autoAck[bit] != 0) {
      mask |= 1u << bit;
    }
  }
  // DEFI-5: I_STAT bits are cleared by a written 0 and preserved by a written 1
  // (IRQ-6a), so this clears exactly the opted-in sources. With no flags set it is
  // 0xFFFFFFFF and clears nothing at all, which is the state InitDefInt leaves behind.
  return ~mask;
}

void psxClearIrqAutoAck() {
  for (auto& flag : g_autoAck) {
    flag = 0;
  }
}

}  // extern "C"
