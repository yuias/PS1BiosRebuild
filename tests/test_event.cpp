// Tests for docs/spec/11-event-descriptors.md and docs/spec/15-deliver-event.md.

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

// Stand-in addresses. The stub records them rather than calling them (DLV-7).
constexpr PsxTargetAddr kCallback = 0x80010000;
constexpr PsxTargetAddr kOtherCallback = 0x80020000;

// Opens a descriptor and arms it, which OpenEvent alone does not do (EVT-4).
int32_t openEnabled(int32_t class_, int32_t spec, int32_t mode, PsxTargetAddr func) {
  const int32_t handle = psxOpenEvent(class_, spec, mode, func);
  psxEnableEvent(handle);
  return handle;
}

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

  // Set the state directly rather than going through psxDeliverEvent, so this stays a
  // test of TestEvent alone.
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

// -- DLV-3: the two modes -------------------------------------------------------

void testDeliverNoCallbackMode() {
  resetTestEvents();

  const int32_t handle = openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  psxDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDelivered,
           "DLV-3: mode 0x2000 marks the descriptor delivered");
  expectEq(static_cast<long>(g_invokedCallbackCount), 0,
           "DLV-3: ...and calls nothing, even though func is set");
  expectEq(psxTestEvent(handle), 1, "the delivery is visible to TestEvent");
}

void testDeliverCallbackMode() {
  resetTestEvents();

  const int32_t handle = openEnabled(7, 3, kPsxEventModeCallback, kCallback);
  psxDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_invokedCallbackCount), 1,
           "DLV-3: mode 0x1000 calls func");
  expect(g_invokedCallbacks[0] == kCallback, "DLV-4: with the descriptor's own func");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "DLV-4: status stays enabled, so the callback event never latches");
  expectEq(psxTestEvent(handle), 0,
           "DLV-4: ...and TestEvent never reports a callback-mode event");
}

void testDeliverSkipsNullCallback() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeCallback, 0);
  psxDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_invokedCallbackCount), 0,
           "DLV-4: a null func is skipped, not jumped to");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "DLV-4: ...and the descriptor is left alone");
}

void testDeliverIgnoresUnknownMode() {
  resetTestEvents();

  openEnabled(7, 3, 0, kCallback);
  openEnabled(7, 3, 0x3000, kCallback);
  psxDeliverEvent(7, 3);

  // DLV-3: matched on status, class and spec, then silently dropped. No status change,
  // no call, nothing to notice.
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "DLV-3: mode 0 matches and is then ignored");
  expectEq(static_cast<long>(g_testEvents[1].status), kPsxEventEnabled,
           "DLV-3: so is any other unrecognised mode");
  expectEq(static_cast<long>(g_invokedCallbackCount), 0,
           "DLV-3: an unrecognised mode calls nothing");
}

// -- DLV-2: what counts as a match -----------------------------------------------

void testDeliverNeedsClassAndSpec() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);

  psxDeliverEvent(7, 4);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "DLV-2: a matching class with the wrong spec does not deliver");

  psxDeliverEvent(8, 3);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "DLV-2: nor a matching spec with the wrong class");
}

void testDeliverNeedsEnabled() {
  resetTestEvents();

  // Index 0 disabled, index 1 free but still carrying a matching class and spec.
  psxOpenEvent(7, 3, kPsxEventModeNoCallback, kCallback);
  const int32_t closed = openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  psxCloseEvent(closed);

  psxDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDisabled,
           "DLV-2: a disabled descriptor is not delivered to");
  expectEq(static_cast<long>(g_testEvents[1].status), kPsxEventFree,
           "DLV-2: nor a free one whose class and spec still match");
}

void testDeliverDoesNotQueue() {
  resetTestEvents();

  // A callback-mode descriptor makes the status gate observable: if 0x4000 did not block
  // the match, this would fire.
  openEnabled(7, 3, kPsxEventModeCallback, kCallback);
  g_testEvents[0].status = kPsxEventDelivered;

  psxDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_invokedCallbackCount), 0,
           "DLV-2a: an already-delivered descriptor is skipped entirely");

  // TestEvent is the only way back to deliverable.
  expectEq(psxTestEvent(0), 1, "TestEvent consumes it");
  psxDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_invokedCallbackCount), 1,
           "DLV-2a: ...and only then does the next delivery land");
}

// -- DLV-5: broadcast --------------------------------------------------------------

void testDeliverIsBroadcast() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  openEnabled(7, 3, kPsxEventModeCallback, kOtherCallback);
  openEnabled(7, 9, kPsxEventModeCallback, kCallback);   // wrong spec

  psxDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDelivered,
           "DLV-5: every match fires, whatever its mode");
  expectEq(static_cast<long>(g_invokedCallbackCount), 1,
           "DLV-5: there is no early exit after the first match");
  expect(g_invokedCallbacks[0] == kOtherCallback,
         "DLV-5: the second descriptor's callback is the one that ran");
  expectEq(static_cast<long>(g_testEvents[2].status), kPsxEventEnabled,
           "DLV-5: a non-matching descriptor is untouched");
}

// -- DLV-6: the reserved words -----------------------------------------------------

void testDeliverLeavesReservedWords() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  g_testEvents[0].reserved[0] = 0xDEADBEEF;
  g_testEvents[0].reserved[1] = 0xCAFEBABE;

  psxDeliverEvent(7, 3);

  expect(g_testEvents[0].reserved[0] == 0xDEADBEEF &&
             g_testEvents[0].reserved[1] == 0xCAFEBABE,
         "DLV-6: DeliverEvent does not use the reserved words");
}

// -- DLV-2: the walk uses EVT-2's sizing -------------------------------------------

void testDeliverRespectsTableSize() {
  resetTestEvents(/*count=*/3, /*extra_bytes=*/sizeof(PsxEventDescriptor) / 2);

  // Configure the truncated-away descriptor by hand -- OpenEvent cannot reach it.
  g_testEvents[3].class_ = 7;
  g_testEvents[3].spec = 3;
  g_testEvents[3].mode = kPsxEventModeNoCallback;
  g_testEvents[3].status = kPsxEventEnabled;

  psxDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_testEvents[3].status), kPsxEventEnabled,
           "DLV-2: a descriptor past the reported size is not delivered to");

  resetTestEvents(/*count=*/0);
  g_testEvents[0].class_ = 7;
  g_testEvents[0].spec = 3;
  g_testEvents[0].mode = kPsxEventModeCallback;
  g_testEvents[0].status = kPsxEventEnabled;

  psxDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_invokedCallbackCount), 0,
           "DLV-2: an empty table delivers nothing");
}

// -- WAIT-2: WaitEvent's non-blocking cases --------------------------------------
//
// Only these are reachable. An enabled descriptor makes psxWaitEvent spin until an
// interrupt delivers to it, which nothing here can do -- WAIT-3a covers the loop by
// decoding the built image instead. Do not call psxWaitEvent on an enabled descriptor.

void testWaitEventAlreadyDelivered() {
  resetTestEvents();

  const int32_t handle = openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  psxDeliverEvent(7, 3);

  expectEq(psxWaitEvent(handle), 1,
           "WAIT-2: a delivered event returns 1 without waiting");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "WAIT-2: ...and is consumed, exactly as TestEvent does");
  expectEq(psxTestEvent(handle), 0, "WAIT-2: ...so TestEvent no longer sees it");
}

void testWaitEventRefusesUnwaitable() {
  resetTestEvents();

  const int32_t handle = psxOpenEvent(7, 3, kPsxEventModeNoCallback, kCallback);
  // Disabled: OpenEvent leaves it that way (EVT-4).
  expectEq(psxWaitEvent(handle), 0,
           "WAIT-2: a disabled descriptor returns 0 rather than blocking");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDisabled,
           "WAIT-2: ...and is left alone");

  psxCloseEvent(handle);
  expectEq(psxWaitEvent(handle), 0, "WAIT-2: a free descriptor returns 0 too");
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventFree,
           "WAIT-2: ...and stays free");
}

// -- WAIT-6: UnDeliverEvent ---------------------------------------------------------

void testUnDeliverEventCancels() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  psxDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDelivered,
           "delivered first");

  psxUnDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "WAIT-6: the unconsumed delivery is cancelled");
  expectEq(psxTestEvent(0), 0, "WAIT-6: ...so nothing is left to consume");
}

void testUnDeliverEventNeedsDelivered() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);   // enabled, not delivered
  psxOpenEvent(7, 3, kPsxEventModeNoCallback, kCallback);  // disabled

  psxUnDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "WAIT-6: an enabled descriptor is not touched");
  expectEq(static_cast<long>(g_testEvents[1].status), kPsxEventDisabled,
           "WAIT-6: nor a disabled one");
}

void testUnDeliverEventNeedsClassSpecAndMode() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  psxDeliverEvent(7, 3);

  psxUnDeliverEvent(7, 4);
  psxUnDeliverEvent(8, 3);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDelivered,
           "WAIT-6: class and spec must both match");

  // The mode test is redundant -- DeliverEvent never leaves a callback-mode descriptor
  // delivered -- so it takes a hand-set state to reach it at all.
  g_testEvents[0].mode = kPsxEventModeCallback;
  psxUnDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventDelivered,
           "WAIT-6: a mode other than 0x2000 is skipped");

  g_testEvents[0].mode = kPsxEventModeNoCallback;
  psxUnDeliverEvent(7, 3);
  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "WAIT-6: ...and cancelled once the mode matches");
}

void testUnDeliverEventIsBroadcast() {
  resetTestEvents();

  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  openEnabled(7, 3, kPsxEventModeNoCallback, kCallback);
  openEnabled(7, 9, kPsxEventModeNoCallback, kCallback);
  psxDeliverEvent(7, 3);
  psxDeliverEvent(7, 9);

  psxUnDeliverEvent(7, 3);

  expectEq(static_cast<long>(g_testEvents[0].status), kPsxEventEnabled,
           "WAIT-6: every match is cancelled, not just the first");
  expectEq(static_cast<long>(g_testEvents[1].status), kPsxEventEnabled,
           "WAIT-6: ...including the second");
  expectEq(static_cast<long>(g_testEvents[2].status), kPsxEventDelivered,
           "WAIT-6: a non-matching delivery survives");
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

  testDeliverNoCallbackMode();
  testDeliverCallbackMode();
  testDeliverSkipsNullCallback();
  testDeliverIgnoresUnknownMode();
  testDeliverNeedsClassAndSpec();
  testDeliverNeedsEnabled();
  testDeliverDoesNotQueue();
  testDeliverIsBroadcast();
  testDeliverLeavesReservedWords();
  testDeliverRespectsTableSize();

  testWaitEventAlreadyDelivered();
  testWaitEventRefusesUnwaitable();
  testUnDeliverEventCancels();
  testUnDeliverEventNeedsDelivered();
  testUnDeliverEventNeedsClassSpecAndMode();
  testUnDeliverEventIsBroadcast();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all event descriptor and delivery checks passed\n");
  return 0;
}
