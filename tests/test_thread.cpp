// Tests for docs/spec/12-threads.md.

#include "thread_table_stub.hpp"

#include <psx/thread.hpp>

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

constexpr PsxTargetAddr kEntry = 0x80010000;
constexpr PsxTargetAddr kStack = 0x801FFF00;
constexpr PsxTargetAddr kGlobal = 0x80020000;

// -- THR-3: the TCB contains the exception save area --------------------------

void testLayout() {
  expectEq(static_cast<long>(sizeof(PsxThreadControlBlock)), 0xC0,
           "THR-3: a TCB is 0xC0 bytes");

  // The handler uses $k0 = TCB + 8 and stores register N at N * 4. These offsets are what
  // makes a TCB and a saved thread the same object, so they are checked explicitly rather
  // than trusted to struct layout.
  const PsxThreadControlBlock t{};
  const auto base = reinterpret_cast<const unsigned char*>(&t);
  auto offsetOf = [&](const void* p) {
    return static_cast<long>(reinterpret_cast<const unsigned char*>(p) - base);
  };
  expectEq(offsetOf(&t.reg[0]), 0x08, "THR-3: the register area starts at +0x08");
  expectEq(offsetOf(&t.reg[kPsxRegGp]), 0x08 + 28 * 4, "THR-3: $gp at +0x78");
  expectEq(offsetOf(&t.reg[kPsxRegSp]), 0x08 + 29 * 4, "THR-3: $sp at +0x7C");
  expectEq(offsetOf(&t.reg[kPsxRegFp]), 0x08 + 30 * 4, "THR-3: $fp at +0x80");
  expectEq(offsetOf(&t.epc), 0x88, "THR-3: EPC at +0x88");
  expectEq(offsetOf(&t.hi), 0x8C, "THR-3: $hi at +0x8C");
  expectEq(offsetOf(&t.lo), 0x90, "THR-3: $lo at +0x90");
  expectEq(offsetOf(&t.sr), 0x94, "THR-3: Status at +0x94");
  expectEq(offsetOf(&t.cause), 0x98, "THR-3: Cause at +0x98");
}

// -- THR-4: free is 0x1000, not zero ------------------------------------------

void testFreeIsNotZero() {
  // A zeroed table must report no free entries. This is the trap THR-4 exists for: using
  // the event convention here makes psxOpenTh fail for every call.
  for (auto& thread : g_testThreads) {
    thread = PsxThreadControlBlock{};
  }
  expectEq(psxFindFreeThread(), -1,
           "THR-4: a zeroed table has no free TCBs");
  expectEq(psxOpenTh(kEntry, kStack, kGlobal), -1,
           "THR-4: ...so OpenTh fails on one");

  resetTestThreads();
  expectEq(psxFindFreeThread(), 0,
           "THR-4: a table initialised to 0x1000 has free TCBs");
}

// -- THR-5: OpenTh ------------------------------------------------------------

void testOpenTh() {
  resetTestThreads();

  const int32_t handle = psxOpenTh(kEntry, kStack, kGlobal);
  expectEq(handle, 0 | kPsxThreadHandleTag,
           "THR-5: the handle is index | 0xFF000000");
  // Distinct from the event tag, so a handle from one cannot be mistaken for the other.
  expect(kPsxThreadHandleTag != kPsxEventHandleTag,
         "THR-5: the thread and event handle tags differ");

  const PsxThreadControlBlock& t = g_testThreads[0];
  expectEq(static_cast<long>(t.status), kPsxThreadAllocated,
           "THR-5: the TCB is marked allocated");
  expectEq(t.epc, kEntry, "THR-5: EPC is the entry point");
  expectEq(t.reg[kPsxRegSp], kStack, "THR-5: $sp is set");
  expectEq(t.reg[kPsxRegFp], kStack, "THR-5: $fp starts equal to $sp");
  expectEq(t.reg[kPsxRegGp], kGlobal, "THR-5: $gp is set");
}

void testOpenThLeavesOtherRegistersAlone() {
  resetTestThreads();

  // Dirty every slot OpenTh should not touch.
  for (int i = 0; i < 32; ++i) {
    g_testThreads[0].reg[i] = 0xAAAA0000u + static_cast<uint32_t>(i);
  }
  g_testThreads[0].hi = 0xDEADBEEF;
  g_testThreads[0].sr = 0xC0FFEE;

  psxOpenTh(kEntry, kStack, kGlobal);

  // THR-5: only four slots are written. Inherited values are deliberate -- the interface
  // passes no arguments to the entry point.
  expectEq(g_testThreads[0].reg[4], 0xAAAA0004u,
           "THR-5: $a0 keeps the previous owner's value");
  expectEq(g_testThreads[0].reg[16], 0xAAAA0010u,
           "THR-5: $s0 keeps the previous owner's value");
  expectEq(g_testThreads[0].hi, 0xDEADBEEFu, "THR-5: $hi is not cleared");
  expectEq(g_testThreads[0].sr, 0xC0FFEEu, "THR-5: Status is not cleared");
}

void testOpenThAllocationOrder() {
  resetTestThreads();

  for (uint32_t i = 0; i < kTestThreadCount; ++i) {
    const int32_t handle = psxOpenTh(kEntry, kStack, kGlobal);
    expectEq(handle, static_cast<int32_t>(i) | kPsxThreadHandleTag,
             "TCBs are allocated in index order");
  }
  expectEq(psxOpenTh(kEntry, kStack, kGlobal), -1,
           "THR-5: OpenTh returns -1 when the table is full");
}

// -- THR-5: CloseTh -----------------------------------------------------------

void testCloseTh() {
  resetTestThreads();

  const int32_t handle = psxOpenTh(kEntry, kStack, kGlobal);
  expectEq(psxCloseTh(handle), 1, "THR-5: CloseTh always returns 1");
  expectEq(static_cast<long>(g_testThreads[0].status), kPsxThreadFree,
           "CloseTh frees the TCB");
  expectEq(g_testThreads[0].epc, kEntry,
           "THR-5: CloseTh clears nothing but the status");

  // The slot is reusable.
  expectEq(psxOpenTh(0x1234, kStack, kGlobal), 0 | kPsxThreadHandleTag,
           "a closed TCB is reused");
  expectEq(g_testThreads[0].epc, 0x1234u, "...with the new entry point");

  // Closing a free TCB is harmless and still reports success.
  psxCloseTh(handle);
  expectEq(psxCloseTh(handle), 1, "CloseTh on an already-free TCB returns 1");
}

void testHandleTagIgnored() {
  resetTestThreads();

  psxOpenTh(kEntry, kStack, kGlobal);
  // THR-5: the tag is not validated, so a bare index works.
  psxCloseTh(0);
  expectEq(static_cast<long>(g_testThreads[0].status), kPsxThreadFree,
           "THR-5: a handle without the tag works the same");
}

// -- THR-2: ragged size -------------------------------------------------------

void testRaggedTableSize() {
  resetTestThreads(/*count=*/2,
                   /*extra_bytes=*/sizeof(PsxThreadControlBlock) / 2);

  expect(psxOpenTh(kEntry, kStack, kGlobal) != -1, "first open succeeds");
  expect(psxOpenTh(kEntry, kStack, kGlobal) != -1, "second open succeeds");
  expectEq(psxOpenTh(kEntry, kStack, kGlobal), -1,
           "THR-2: a ragged size truncates rather than rounding up");
  expectEq(static_cast<long>(g_testThreads[2].status), kPsxThreadFree,
           "THR-2: ...and the partial TCB is untouched");
}

}  // namespace

int main() {
  testLayout();
  testFreeIsNotZero();
  testOpenTh();
  testOpenThLeavesOtherRegistersAlone();
  testOpenThAllocationOrder();
  testCloseTh();
  testHandleTagIgnored();
  testRaggedTableSize();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all thread control block checks passed\n");
  return 0;
}
