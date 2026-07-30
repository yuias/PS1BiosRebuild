// Tests for docs/spec/14-interrupt-nodes.md.
//
// Covers the decision core. The register access is in the target shim (IRQ-8) -- but the
// acknowledge *word* is computed here, which is the part most worth testing away from
// hardware: the intuitive version of it clears the wrong bits.

#include <psx/interrupt.hpp>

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

void expectEq(unsigned long actual, unsigned long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %#lx, want %#lx)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

// -- IRQ-3: the source table --------------------------------------------------

void testSourceTable() {
  expectEq(psxIrqBit(kPsxIrqTimer0), 0x10, "IRQ-3: timer 0 is bit 4");
  expectEq(psxIrqBit(kPsxIrqTimer1), 0x20, "IRQ-3: timer 1 is bit 5");
  expectEq(psxIrqBit(kPsxIrqTimer2), 0x40, "IRQ-3: timer 2 is bit 6");
  expectEq(psxIrqBit(kPsxIrqVblank), 0x01, "IRQ-3: VBLANK is bit 0");

  // The bits C0(00h) masks off are exactly the union of these four.
  uint32_t all = 0;
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    all |= psxIrqBit(static_cast<PsxIrqSource>(i));
  }
  expectEq(all, 0x71, "IRQ-4: the four sources are the 0x71 the reference masks");

  expectEq(static_cast<uint32_t>(psxIrqEventClass(kPsxIrqTimer0)), 0xF2000000,
           "IRQ-3: timer 0 class");
  expectEq(static_cast<uint32_t>(psxIrqEventClass(kPsxIrqTimer2)), 0xF2000002,
           "IRQ-3: timer 2 class");
  // VBLANK gets the fourth root counter's class rather than one of its own.
  expectEq(static_cast<uint32_t>(psxIrqEventClass(kPsxIrqVblank)), 0xF2000003,
           "IRQ-3: VBLANK is reported as root counter 3");
}

// -- IRQ-6a: the acknowledge word ---------------------------------------------

void testAcknowledgeWord() {
  // I_STAT bits clear on a written 0 and are preserved by a written 1. So acknowledging
  // one source means writing the complement of its bit.
  expectEq(psxIrqAckWord(kPsxIrqTimer0), 0xFFFFFFEF, "IRQ-6a: timer 0 ack word");
  expectEq(psxIrqAckWord(kPsxIrqTimer1), 0xFFFFFFDF, "IRQ-6a: timer 1 ack word");
  expectEq(psxIrqAckWord(kPsxIrqTimer2), 0xFFFFFFBF, "IRQ-6a: timer 2 ack word");
  expectEq(psxIrqAckWord(kPsxIrqVblank), 0xFFFFFFFE, "IRQ-6a: VBLANK ack word");

  // Spelled out as the effect on a register, because this is the mistake that costs the
  // most: writing the bit itself clears every OTHER pending source.
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    const auto source = static_cast<PsxIrqSource>(i);
    const uint32_t bit = psxIrqBit(source);
    const uint32_t all_pending = 0x71;
    const uint32_t after = all_pending & psxIrqAckWord(source);

    expect((after & bit) == 0, "IRQ-6a: the acknowledged source is cleared");
    expectEq(after, all_pending & ~bit,
             "IRQ-6a: every other pending source survives the acknowledge");
    // The wrong version, for contrast.
    expect((all_pending & bit) != (all_pending & ~bit),
           "IRQ-6a: writing the bit itself would not be equivalent");
  }
}

// -- IRQ-5: both I_MASK and I_STAT ---------------------------------------------

void testPendingRequiresBoth() {
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    const auto source = static_cast<PsxIrqSource>(i);
    const uint32_t bit = psxIrqBit(source);

    expect(psxIrqPending(source, bit, bit),
           "IRQ-5: unmasked and pending is claimed");
    expect(!psxIrqPending(source, bit, 0),
           "IRQ-5: pending but masked is not claimed");
    expect(!psxIrqPending(source, 0, bit),
           "IRQ-5: unmasked but not pending is not claimed");
    expect(!psxIrqPending(source, 0, 0), "IRQ-5: neither is not claimed");
  }
}

void testPendingIgnoresOtherSources() {
  // The case that makes the I_MASK test necessary: another source has raised the line, so
  // I_STAT has bits set, but this source is masked.
  const uint32_t others = 0x71 & ~psxIrqBit(kPsxIrqVblank);
  expect(!psxIrqPending(kPsxIrqVblank, /*i_stat=*/0x71, /*i_mask=*/others),
         "IRQ-5: a masked source is not claimed when others are pending");

  // And a source is not confused by a neighbour's bit.
  expect(!psxIrqPending(kPsxIrqTimer0, /*i_stat=*/0x20, /*i_mask=*/0x71),
         "IRQ-5: timer 0 does not claim timer 1's interrupt");
}

}  // namespace

int main() {
  testSourceTable();
  testAcknowledgeWord();
  testPendingRequiresBoth();
  testPendingIgnoresOtherSources();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all interrupt node checks passed\n");
  return 0;
}
