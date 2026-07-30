// Tests for docs/spec/19-default-interrupts.md.
//
// The node itself reads I_STAT and I_MASK and lives in src/kernel/defint_shim.cpp
// (DEFI-8). What is reachable here is every decision it makes: which source is examined
// when, what class it reports, whether it is pending, and the single acknowledge word the
// flags produce.

#include <psx/defint.hpp>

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
    std::printf("FAIL: %.*s (got %#lx, want %#lx)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

// DEFI-3, in the reference's test order rather than bit order.
struct Expected {
  uint32_t bit;
  int32_t class_;
};

constexpr Expected kExpected[kPsxDefIntSourceCount] = {
    {2, static_cast<int32_t>(0xF0000003)},   // CD-ROM
    {9, static_cast<int32_t>(0xF0000009)},   // SPU
    {1, static_cast<int32_t>(0xF0000002)},   // GPU
    {10, static_cast<int32_t>(0xF000000A)},  // PIO
    {8, static_cast<int32_t>(0xF000000B)},   // SIO
    {0, static_cast<int32_t>(0xF0000001)},   // VBLANK
    {4, static_cast<int32_t>(0xF0000005)},   // Timer 0
    {5, static_cast<int32_t>(0xF0000006)},   // Timer 1
    {6, static_cast<int32_t>(0xF0000006)},   // Timer 2 -- DEFI-3a
    {7, static_cast<int32_t>(0xF0000008)},   // controller / memory card
    {3, static_cast<int32_t>(0xF0000004)},   // DMA
};

void clearFlags() { psxClearIrqAutoAck(); }

// -- DEFI-3: the source table --------------------------------------------------

void testSourceTable() {
  for (uint32_t order = 0; order < kPsxDefIntSourceCount; ++order) {
    expectEq(static_cast<long>(psxDefIntBit(order)),
             static_cast<long>(1u << kExpected[order].bit),
             "DEFI-3: the source examined at this position");
    expectEq(psxDefIntEventClass(order), kExpected[order].class_,
             "DEFI-3: ...and the class it reports under");
  }

  // Every I_STAT bit 0..10 is covered exactly once.
  uint32_t seen = 0;
  for (uint32_t order = 0; order < kPsxDefIntSourceCount; ++order) {
    seen |= psxDefIntBit(order);
  }
  expectEq(static_cast<long>(seen), 0x7FF, "DEFI-3: all eleven bits, no duplicates");
}

void testTimerTwoSharesTimerOnesClass() {
  // DEFI-3a. Stated on its own because it looks exactly like a typo to fix.
  expectEq(psxDefIntEventClass(7), psxDefIntEventClass(8),
           "DEFI-3a: Timer 2 reports under Timer 1's class");
  expectEq(psxDefIntEventClass(8), static_cast<int32_t>(0xF0000006),
           "DEFI-3a: ...which is 0xF0000006, not 0xF0000007");

  for (uint32_t order = 0; order < kPsxDefIntSourceCount; ++order) {
    expect(psxDefIntEventClass(order) != static_cast<int32_t>(0xF0000007),
           "DEFI-3a: nothing ever delivers 0xF0000007");
  }
}

// -- DEFI-3: both masks --------------------------------------------------------

void testPendingNeedsBoth() {
  // Order 6 is Timer 0, I_STAT bit 4.
  expect(psxDefIntPending(6, 0x10, 0x10), "pending and unmasked is reported");
  expect(!psxDefIntPending(6, 0x10, 0x00), "pending but masked is not");
  expect(!psxDefIntPending(6, 0x00, 0x10), "unmasked but not pending is not");
  expect(!psxDefIntPending(6, 0x00, 0x00), "neither is not");

  // Another source's bits must not leak in.
  expect(!psxDefIntPending(6, 0x20, 0x20), "a different source does not match");
}

// -- DEFI-5: the acknowledge word ----------------------------------------------

void testAckWordClearsNothingByDefault() {
  clearFlags();
  // The state InitDefInt leaves behind. I_STAT bits are preserved by a written 1
  // (IRQ-6a), so this store clears nothing at all -- the single most surprising thing in
  // the group.
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(0xFFFFFFFF),
           "DEFI-5: with no flags set the acknowledge clears nothing");
}

void testAckWordOptIn() {
  clearFlags();

  psxSetIrqAutoAck(2, 1);   // CD-ROM
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(~0x4u),
           "DEFI-5: an opted-in source is the only bit cleared");

  psxSetIrqAutoAck(7, 1);   // controller / memory card
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(~0x84u),
           "DEFI-5: opting a second one in clears both");

  psxSetIrqAutoAck(2, 0);
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(~0x80u),
           "DEFI-5: ...and opting out again stops clearing it");

  // Indexed by I_STAT bit, not by the table's test order: order 2 is GPU, bit 1.
  clearFlags();
  psxSetIrqAutoAck(1, 1);
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(~0x2u),
           "DEFI-6: the flags are indexed by I_STAT bit, not by test order");
}

void testAckWordOutOfRange() {
  clearFlags();

  // DEFI-6: the reference writes past its eleven-word table. Bounded per HEAP-0.
  psxSetIrqAutoAck(11, 1);
  psxSetIrqAutoAck(-1, 1);
  psxSetIrqAutoAck(0x7FFFFFFF, 1);
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(0xFFFFFFFF),
           "DEFI-6: an out-of-range spec changes nothing");
}

void testClearFlagsIsWhatInitDoes() {
  psxSetIrqAutoAck(0, 1);
  psxSetIrqAutoAck(10, 1);
  psxClearIrqAutoAck();
  expectEq(static_cast<long>(psxDefIntAckWord()), static_cast<long>(0xFFFFFFFF),
           "DEFI-2: InitDefInt's zeroing puts every flag back");
}

}  // namespace

int main() {
  testSourceTable();
  testTimerTwoSharesTimerOnesClass();
  testPendingNeedsBoth();
  testAckWordClearsNothingByDefault();
  testAckWordOptIn();
  testAckWordOutOfRange();
  testClearFlagsIsWhatInitDoes();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all default interrupt checks passed\n");
  return 0;
}
