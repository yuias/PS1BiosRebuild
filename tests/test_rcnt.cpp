// Tests for docs/spec/16-root-counters.md.
//
// Only the portable half is reachable here: the five B0 entry points touch the counter
// registers and I_MASK and live in src/kernel/rcnt_shim.cpp (RCNT-10). What is tested is
// every decision those entry points make -- the mask, the range checks, the mask-bit
// lookup and the mode-word mapping -- plus ChangeClearRCnt in full.

#include <psx/rcnt.hpp>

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

// -- RCNT-3: the 0xFFFF mask ------------------------------------------------------

void testSpecMask() {
  expectEq(psxRcntIndex(1), 1, "a bare counter number passes through");
  expectEq(psxRcntIndex(static_cast<int32_t>(0xF2000001)), 1,
           "RCNT-3: an event class masks down to its counter number");
  expectEq(psxRcntIndex(static_cast<int32_t>(0xFFFF0002)), 2,
           "RCNT-3: only the low 16 bits are used");
  // Sixteen, not eight: bits 8..15 survive the mask and so still fail the range check.
  expectEq(psxRcntIndex(0x0102), 0x102, "RCNT-3: the mask keeps bits 8..15");
  expect(!psxRcntSpecValid(0x0102),
         "RCNT-3: ...so a spec with them set names no counter");

  expect(psxRcntSpecValid(0) && psxRcntSpecValid(1) && psxRcntSpecValid(2),
         "there are three counters");
  expect(!psxRcntSpecValid(3), "RCNT-5: spec 3 names no counter");
  expect(psxRcntSpecValid(static_cast<int32_t>(0xF2000002)),
         "RCNT-3: the class form is accepted by the range check too");
  expect(!psxRcntSpecValid(static_cast<int32_t>(0xF2000003)),
         "RCNT-3: ...and rejected the same way when it names no counter");
}

// -- RCNT-6/RCNT-7: the I_MASK bit table ------------------------------------------

void testMaskBits() {
  expectEq(static_cast<long>(psxRcntMaskBit(0)), 0x10, "timer 0 is I_MASK bit 4");
  expectEq(static_cast<long>(psxRcntMaskBit(1)), 0x20, "timer 1 is bit 5");
  expectEq(static_cast<long>(psxRcntMaskBit(2)), 0x40, "timer 2 is bit 6");
  expectEq(static_cast<long>(psxRcntMaskBit(3)), 0x01,
           "RCNT-6: the table has a fourth entry, and it is VBLANK");
  expectEq(static_cast<long>(psxRcntMaskBit(static_cast<int32_t>(0xF2000003))), 0x01,
           "RCNT-3: the class form reaches it too");

  // The quirk, stated as one assertion: the operation succeeds and the result says it
  // failed. StartRCnt(3) therefore unmasks VBLANK and returns 0.
  expect(psxRcntMaskBit(3) != 0 && !psxRcntSpecValid(3),
         "RCNT-6: spec 3 has a mask bit but fails the range check");

  expectEq(static_cast<long>(psxRcntMaskBit(4)), 0,
           "RCNT-8: past the four-entry table the lookup is bounded, not read on");
  expectEq(static_cast<long>(psxRcntMaskBit(0xFFFF)), 0,
           "RCNT-8: ...however far past");
}

// -- RCNT-4a: the mode word --------------------------------------------------------

void testModeWord() {
  // The base is always present, and 0x0001 is the bit that acts when CLEAR -- so a mode
  // of 0 is not "no options", it is the one that adds 0x100.
  expectEq(psxRcntModeWord(0x0000), 0x148,
           "RCNT-4a: mode 0 gives base 0x48 plus 0x100");
  expectEq(psxRcntModeWord(0x0001), 0x048,
           "RCNT-4a: setting 0x1 removes 0x100");
  expectEq(psxRcntModeWord(0x0010), 0x149,
           "RCNT-4a: 0x10 changes the base to 0x49");
  expectEq(psxRcntModeWord(0x0011), 0x049, "RCNT-4a: both together");
  expectEq(psxRcntModeWord(0x1000), 0x158, "RCNT-4a: 0x1000 adds 0x10");
  expectEq(psxRcntModeWord(0x1011), 0x059, "RCNT-4a: all three");

  // Everything else in the argument is ignored.
  expectEq(psxRcntModeWord(0x0002), 0x148, "RCNT-4a: 0x2 is not read");
  expectEq(psxRcntModeWord(static_cast<int32_t>(0xFFFF0000)), 0x148,
           "RCNT-4a: nor anything above bit 12");
  // 0x0FEE is every bit below 12 except the three that are read.
  expectEq(psxRcntModeWord(0x1011 | 0x0FEE), psxRcntModeWord(0x1011),
           "RCNT-4a: only the three bits decide the result");
}

// -- RCNT-9: ChangeClearRCnt -------------------------------------------------------

void testChangeClearRCnt() {
  // The flags are kernel state with no reset hook -- ChangeClearRCnt is the only way in,
  // so each test sets what it needs.
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    psxChangeClearRCnt(i, 1);
  }
  expect(psxRcntClearEnabled(kPsxIrqTimer0) && psxRcntClearEnabled(kPsxIrqVblank),
         "IRQ-4 initialises every flag to 1");

  expectEq(psxChangeClearRCnt(kPsxIrqTimer1, 0), 1,
           "RCNT-9: the previous value is returned");
  expect(!psxRcntClearEnabled(kPsxIrqTimer1), "RCNT-9: ...and the new one is stored");
  expect(psxRcntClearEnabled(kPsxIrqTimer0),
         "RCNT-9: the other sources are untouched");

  expectEq(psxChangeClearRCnt(kPsxIrqTimer1, 1), 0,
           "RCNT-9: and again on the way back");

  // Covers VBLANK, unlike the three functions that address a counter.
  expectEq(psxChangeClearRCnt(3, 0), 1, "RCNT-9: spec 3 is a real flag");
  expect(!psxRcntClearEnabled(kPsxIrqVblank), "RCNT-9: ...and it is VBLANK's");
  psxChangeClearRCnt(3, 1);
}

void testChangeClearRCntOutOfRange() {
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    psxChangeClearRCnt(i, 1);
  }

  // RCNT-8: the reference indexes its table raw here, with no mask and no check. Bounded
  // instead, per HEAP-0 -- an out-of-bounds write is undefined behaviour, not a result.
  expectEq(psxChangeClearRCnt(4, 0), 0, "RCNT-8: out of range returns 0");
  expectEq(psxChangeClearRCnt(-1, 0), 0, "RCNT-8: a negative spec too");
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    expect(psxRcntClearEnabled(static_cast<PsxIrqSource>(i)),
           "RCNT-8: ...and writes nothing");
  }

  // RCNT-3: no 0xFFFF mask here, so the class form is NOT accepted -- unlike every B0
  // function in the group.
  expectEq(psxChangeClearRCnt(static_cast<int32_t>(0xF2000001), 0), 0,
           "RCNT-3: ChangeClearRCnt does not mask, so a class is out of range");
  expect(psxRcntClearEnabled(kPsxIrqTimer1),
         "RCNT-3: ...and the flag it would have named is untouched");
}

}  // namespace

int main() {
  testSpecMask();
  testMaskBits();
  testModeWord();
  testChangeClearRCnt();
  testChangeClearRCntOutOfRange();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all root counter checks passed\n");
  return 0;
}
