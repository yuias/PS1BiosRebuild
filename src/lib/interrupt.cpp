// The interrupt nodes' decision logic.
//
// Implements docs/spec/14-interrupt-nodes.md, IRQ-3, IRQ-5 and IRQ-6a.
//
// Portable and host-tested; the register access lives in src/kernel/interrupt_shim.cpp
// (IRQ-8). The acknowledge word in particular is worth testing away from hardware -- the
// intuitive version of it clears the wrong bits.

#include <psx/interrupt.hpp>

namespace {

// IRQ-3. VBLANK is bit 0, the timers are bits 4..6, and the array order is the order
// C0(00h) registers them in.
constexpr uint32_t kBits[kPsxIrqSourceCount] = {0x10, 0x20, 0x40, 0x01};

constexpr int32_t kClasses[kPsxIrqSourceCount] = {
    static_cast<int32_t>(0xF2000000),
    static_cast<int32_t>(0xF2000001),
    static_cast<int32_t>(0xF2000002),
    static_cast<int32_t>(0xF2000003),
};

}  // namespace

extern "C" {

uint32_t psxIrqBit(PsxIrqSource source) { return kBits[source]; }

int32_t psxIrqEventClass(PsxIrqSource source) { return kClasses[source]; }

bool psxIrqPending(PsxIrqSource source, uint32_t i_stat, uint32_t i_mask) {
  const uint32_t bit = kBits[source];
  // IRQ-5: both, and I_MASK first as the reference does. Testing only I_STAT would service
  // a masked source whenever some other source raised the interrupt line.
  return (i_mask & bit) != 0 && (i_stat & bit) != 0;
}

uint32_t psxIrqAckWord(PsxIrqSource source) {
  // IRQ-6a: I_STAT bits clear on a written 0 and are preserved by a written 1, so the
  // acknowledge is the complement of this source's bit. Writing the bit itself would clear
  // every other pending source.
  return ~kBits[source];
}

}  // extern "C"
