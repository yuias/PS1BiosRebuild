// Tests for docs/spec/20-device-table.md.

#include "device_stub.hpp"

#include <psx/device.hpp>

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

constexpr PsxTargetAddr kInit = 0x80030000;
constexpr PsxTargetAddr kDeinit = 0x80040000;

PsxDevice makeDevice(const char* name, PsxTargetAddr init = kInit,
                     PsxTargetAddr deinit = kDeinit) {
  PsxDevice d{};
  d.name = testName(name);
  d.init = init;
  d.deinit = deinit;
  return d;
}

// -- DEV-3: layout --------------------------------------------------------------

void testDescriptorLayout() {
  // Observable: a device is supplied by the caller, so the layout is an interface.
  expectEq(static_cast<long>(sizeof(PsxDevice)), 0x50, "DEV-3: a descriptor is 0x50 bytes");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, name)), 0x00, "DEV-3: name at 0x00");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, init)), 0x10, "DEV-3: init at 0x10");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, deinit)), 0x48, "DEV-3: deinit at 0x48");
}

// -- DEV-4: AddDevice -----------------------------------------------------------

void testAddDeviceCopiesAndInitialises() {
  resetTestDevices();

  PsxDevice dev = makeDevice("tty");
  expectEq(psxAddDevice(&dev), 1, "DEV-6: AddDevice returns 1 on success");
  expect(psxDeviceTable()[0].name == dev.name, "the slot takes the lowest free index");
  expect(psxDeviceTable()[0].init == kInit, "DEV-4: the whole descriptor is copied");
  expect(psxDeviceTable()[0].deinit == kDeinit, "DEV-4: ...including the far field");

  expectEq(static_cast<long>(g_flushCount), 1, "DEV-4a: the cache flush is kept");
  expectEq(static_cast<long>(g_invokedHookCount), 1, "DEV-4: init is called");
  expect(g_invokedHooks[0] == kInit, "DEV-4: ...and it is the descriptor's own init");
}

void testAddDeviceCopiesRatherThanLinks() {
  resetTestDevices();

  PsxDevice dev = makeDevice("tty");
  psxAddDevice(&dev);

  // DEV-4: the table holds a copy, so editing the caller's struct afterwards must not
  // reach it. Storing the pointer instead would be a smaller implementation and a
  // different interface.
  dev.init = 0xDEADBEEF;
  expect(psxDeviceTable()[0].init == kInit,
         "DEV-4: the table is unaffected by later edits to the caller's struct");
}

void testAddDeviceExhaustion() {
  resetTestDevices();

  for (uint32_t i = 0; i < kPsxDeviceCount; ++i) {
    PsxDevice d = makeDevice("dev");
    expectEq(psxAddDevice(&d), 1, "adds succeed while slots remain");
  }
  PsxDevice extra = makeDevice("one-too-many");
  expectEq(psxAddDevice(&extra), 0, "DEV-6: AddDevice returns 0 when the table is full");
  expectEq(static_cast<long>(g_invokedHookCount), kPsxDeviceCount,
           "DEV-4: the rejected device's init is not called");
}

// -- DEV-5: RemoveDevice --------------------------------------------------------

void testRemoveDeviceMatchesByText() {
  resetTestDevices();

  PsxDevice dev = makeDevice("bu");
  psxAddDevice(&dev);
  g_invokedHookCount = 0;

  // A different buffer holding the same text, which is the whole point of DEV-5.
  char other[] = {'b', 'u', '\0'};
  expectEq(psxRemoveDevice(other), 1, "DEV-5: matched by string comparison");
  expectEq(static_cast<long>(g_invokedHookCount), 1, "DEV-5: deinit is called");
  expect(g_invokedHooks[0] == kDeinit, "DEV-5: ...and it is the descriptor's own deinit");
  expectEq(psxDeviceTable()[0].name, 0, "DEV-5: the slot is freed");
  expect(psxDeviceTable()[0].deinit == kDeinit,
         "DEV-5: only the name is cleared; the hooks survive for the next AddDevice");
}

void testRemoveDeviceRejects() {
  resetTestDevices();

  PsxDevice dev = makeDevice("bu");
  psxAddDevice(&dev);
  g_invokedHookCount = 0;

  expectEq(psxRemoveDevice("cdrom"), 0, "DEV-6: an unknown name returns 0");
  expectEq(psxRemoveDevice("b"), 0, "DEV-5: a prefix is not a match");
  expectEq(psxRemoveDevice("bus"), 0, "DEV-5: nor is a longer name");
  expectEq(static_cast<long>(g_invokedHookCount), 0, "DEV-5: no deinit for a non-match");
  expect(psxDeviceTable()[0].name != 0, "DEV-5: ...and the slot is untouched");
}

void testFreedSlotIsReused() {
  resetTestDevices();

  PsxDevice a = makeDevice("tty");
  PsxDevice b = makeDevice("bu");
  psxAddDevice(&a);
  psxAddDevice(&b);
  psxRemoveDevice("tty");

  PsxDevice c = makeDevice("cdrom");
  expectEq(psxAddDevice(&c), 1, "a freed slot is available again");
  expect(psxDeviceTable()[0].name == c.name, "DEV-2: and it is the lowest free one");
  expect(psxDeviceTable()[1].name == b.name, "the other slot is undisturbed");
}

}  // namespace

int main() {
  testDescriptorLayout();
  testAddDeviceCopiesAndInitialises();
  testAddDeviceCopiesRatherThanLinks();
  testAddDeviceExhaustion();
  testRemoveDeviceMatchesByText();
  testRemoveDeviceRejects();
  testFreedSlotIsReused();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all device table checks passed\n");
  return 0;
}
