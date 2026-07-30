// Host-side definitions of the device table's two target-only calls.
//
// See DEV-7. The target flushes through the A0 vector and casts a bare address into a
// call (src/kernel/device_shim.cpp); here both are recorded instead.

#include "device_stub.hpp"

PsxTargetAddr g_invokedHooks[kMaxRecordedHooks];
uint32_t g_invokedHookCount = 0;
uint32_t g_flushCount = 0;

namespace {
constexpr uint32_t kMaxNames = 32;
const char* g_names[kMaxNames];
uint32_t g_nameCount = 0;
}  // namespace

PsxTargetAddr testName(const char* text) {
  // 1-based, so 0 keeps meaning "free slot".
  g_names[g_nameCount] = text;
  return ++g_nameCount;
}

extern "C" const char* psxDeviceNameText(PsxTargetAddr name) {
  // Null for 0, as the target's cast gives -- PrintInstalledDevices reads a device's
  // description this way and a device need not have one, in which case printf's %s
  // prints "(null)" (PRN-7).
  return name == 0 ? nullptr : g_names[name - 1];
}

extern "C" void psxDeviceFlushCache() { ++g_flushCount; }

extern "C" void psxInvokeDeviceHook(PsxTargetAddr hook) {
  // Overflow is counted but not stored, so a test expecting N calls still fails loudly
  // if the walk runs away.
  if (g_invokedHookCount < kMaxRecordedHooks) {
    g_invokedHooks[g_invokedHookCount] = hook;
  }
  ++g_invokedHookCount;
}

void resetTestDevices() {
  PsxDevice* table = psxDeviceTable();
  for (uint32_t i = 0; i < kPsxDeviceCount; ++i) {
    table[i] = PsxDevice{};
  }
  for (auto& hook : g_invokedHooks) {
    hook = 0;
  }
  g_invokedHookCount = 0;
  g_flushCount = 0;
  g_nameCount = 0;
}
