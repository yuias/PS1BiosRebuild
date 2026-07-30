// Tests for docs/spec/11-event-descriptors.md.

#include "event_table_stub.hpp"

#include <psx/event.hpp>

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

// A stand-in address. Never called -- the descriptor only stores it.
constexpr PsxTargetAddr kCallback = 0x80010000;

// -- EVT-3: descriptor size ---------------------------------------------------

void testDescriptorSize() {
  // Observable: software indexes the table itself, so 0x1C is a requirement.
  expectEq(static_cast<long>(sizeof(PsxEventDescriptor)), 0x1C,
           "EVT-3: a descriptor is 0x1C bytes");
}

// -- EVT-4/EVT-5: open leaves the event disabled ------------------------------

void testOpenLeavesDisabled() {
  resetTestEvents();

  const int32_t handle = psxOpenEvent(static_cast<int32_t>(0xF0000011), 0x1000, 0x2000, kCallback);
  expect(handle >= 0 || handle == (0 | kPsxEventHandleTag),
         "OpenEvent succeeds on an empty table");
  expectEq(handle, 0 | kPsxEventHandleTag,
           "EVT-5: the handle is index | 0xF1000000");

  const PsxEventDescriptor& d = g_testEvents[0];
  expectEq(static_cast<long>(d.status), kPsxEventDisabled,
           "EVT-4: a freshly opened event is DISABLED, not enabled");
  expectEq(d.class_, static_cast<int32_t>(0xF0000011), "class is stored");
  expectEq(d.spec, 0x1000, "spec is stored");
  expectEq(d.mode, 0x2000, "mode is stored");
  expect(d.func == kCallback, "func is stored");
}

void testOpenUsesLowestFreeSlot() {
  resetTestEvents();

  const int32_t a = psxOpenEvent(1, 0, 0, kCallback);
  const int32_t b = psxOpenEvent(2, 0, 0, kCallback);
  expectEq(a & 0xFFFF, 0, "first open takes index 0");
  expectEq(b & 0xFFFF, 1, "second open takes index 1");

  // Closing the first makes it the lowest free slot again.
  psxCloseEvent(a);
  const int32_t c = psxOpenEvent(3, 0, 0, kCallback);
  expectEq(c & 0xFFFF, 0, "a reopened slot is the lowest free one");
  expectEq(g_testEvents[0].class_, 3, "the slot is reused with the new class");
}

void testOpenExhaustion() {
  resetTestEvents();

  for (uint32_t i = 0; i < kTestEventCount; ++i) {
    const int32_t handle = psxOpenEvent(1, 0, 0, kCallback);
    expectEq(handle, static_cast<int32_t>(i) | kPsxEventHandleTag,
             "opens succeed while slots remain, in index order");
  }
  expectEq(psxOpenEvent(1, 0, 0, kCallback), -1,
           "EVT-6: OpenEvent returns -1 when the table is full");
  expectEq(psxFindFreeEvent(), -1, "findFree agrees the table is full");
}

// -- EVT-3: reserved words survive open and close -----------------------------

void testReservedWordsUntouched() {
  resetTestEvents();

  g_testEvents[0].reserved[0] = 0xDEADBEEF;
  g_testEvents[0].reserved[1] = 0xCAFEBABE;

  const int32_t handle = psxOpenEvent(1, 0, 0, kCallback);
  expect(g_testEvents[0].reserved[0] == 0xDEADBEEF &&
             g_testEvents[0].reserved[1] == 0xCAFEBABE,
         "EVT-3: OpenEvent does not clear the reserved words");

  psxCloseEvent(handle);
  expect(g_testEvents[0].reserved[0] == 0xDEADBEEF,
         "EVT-3: CloseEvent does not clear them either");
}

void testCloseLeavesOtherFieldsAlone() {
  resetTestEvents();

  const int32_t handle = psxOpenEvent(0x1234, 5, 6, kCallback);
  expectEq(psxCloseEvent(handle), 1, "EVT-6: CloseEvent always returns 1");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventFree,
           "CloseEvent frees the slot");
  expectEq(g_testEvents[0].class_, 0x1234,
           "CloseEvent leaves the other fields as they were");
}

// -- EVT-6: state transitions --------------------------------------------------

void testEnableDisable() {
  resetTestEvents();

  const int32_t handle = psxOpenEvent(1, 0, 0, kCallback);
  expectEq(psxEnableEvent(handle), 1, "EnableEvent returns 1");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "EnableEvent arms the event");
  expectEq(psxDisableEvent(handle), 1, "DisableEvent returns 1");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDisabled,
           "DisableEvent disarms it");

  // Neither may resurrect a free descriptor, but both still report success.
  psxCloseEvent(handle);
  expectEq(psxEnableEvent(handle), 1,
           "EVT-6: EnableEvent returns 1 even for a free descriptor");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventFree,
           "EVT-6: ...and leaves it free");
  expectEq(psxDisableEvent(handle), 1,
           "EVT-6: DisableEvent returns 1 for a free descriptor too");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventFree,
           "EVT-6: ...and leaves it free");
}

void testTestEvent() {
  resetTestEvents();

  const int32_t handle = psxOpenEvent(1, 0, 0, kCallback);
  psxEnableEvent(handle);

  // Not delivered yet.
  expectEq(psxTestEvent(handle), 0, "TestEvent on an enabled event returns 0");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "...and leaves the state alone");

  // Simulate a delivery, since DeliverEvent belongs to the next group.
  g_testEvents[0].status = kPsxEventDelivered;
  expectEq(psxTestEvent(handle), 1, "TestEvent consumes a delivered event");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "EVT-6: consuming re-arms the event");
  expectEq(psxTestEvent(handle), 0, "a second TestEvent returns 0");

  // Equality, not a bit test: a free descriptor is never "delivered".
  psxCloseEvent(handle);
  expectEq(psxTestEvent(handle), 0, "TestEvent on a free descriptor returns 0");
}

void testEnableDiscardsDelivery() {
  resetTestEvents();

  const int32_t handle = psxOpenEvent(1, 0, 0, kCallback);
  g_testEvents[0].status = kPsxEventDelivered;

  psxEnableEvent(handle);
  // EVT-6: the assignment is unconditional, so an unconsumed delivery is lost.
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "EVT-6: EnableEvent discards an unconsumed delivery");
  expectEq(psxTestEvent(handle), 0,
           "EVT-6: ...so TestEvent no longer sees it");
}

// -- EVT-5: the handle tag is decorative ---------------------------------------

void testHandleTagIgnored() {
  resetTestEvents();

  psxOpenEvent(1, 0, 0, kCallback);
  psxEnableEvent(0);   // bare index, no tag
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "EVT-5: a handle without the tag works the same");

  psxDisableEvent(static_cast<int32_t>(0xABCD0000));
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDisabled,
           "EVT-5: the tag bits are not validated");
}

// -- EVT-2: the size is in bytes and truncates ---------------------------------

void testRaggedTableSize() {
  // Report three whole descriptors plus a partial one. The partial must be unreachable.
  resetTestEvents(/*count=*/3, /*extra_bytes=*/sizeof(PsxEventDescriptor) / 2);

  for (int i = 0; i < 3; ++i) {
    expect(psxOpenEvent(1, 0, 0, kCallback) != -1, "three opens succeed");
  }
  expectEq(psxOpenEvent(1, 0, 0, kCallback), -1,
           "EVT-2: a ragged size truncates rather than rounding up");
  expectEq(static_cast<long>(g_testEvents[3].status), kPsxEventFree,
           "EVT-2: ...and the partial descriptor is untouched");
}

void testEmptyTable() {
  resetTestEvents(/*count=*/0);
  expectEq(psxFindFreeEvent(), -1, "an empty table has no free slot");
  expectEq(psxOpenEvent(1, 0, 0, kCallback), -1, "OpenEvent fails on an empty table");
}

}  // namespace

int main() {
  testDescriptorSize();
  testOpenLeavesDisabled();
  testOpenUsesLowestFreeSlot();
  testOpenExhaustion();
  testReservedWordsUntouched();
  testCloseLeavesOtherFieldsAlone();
  testEnableDisable();
  testTestEvent();
  testEnableDiscardsDelivery();
  testHandleTagIgnored();
  testRaggedTableSize();
  testEmptyTable();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all event descriptor checks passed\n");
  return 0;
}
