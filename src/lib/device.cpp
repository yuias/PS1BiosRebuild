// The device table: B0(47h), B0(48h).
//
// Implements docs/spec/20-device-table.md.
//
// Portable apart from two accessors (DEV-7): the cache flush, which must reach ROM
// through the A0 vector, and the descriptor's init/deinit hooks. These are B-functions,
// so kernel-resident -- no PSX_ROM_UNIT.

#include <psx/device.hpp>

#include <psx/console_ring.hpp>
#include <psx/printf.hpp>

namespace {

PsxDevice g_devices[kPsxDeviceCount];

// DEV-4: the reference calls memcpy and strcmp through the A0 vector, because kernel
// code cannot jal into ROM (SYS-11, DEV-8). Both are done locally instead: for a fixed
// 0x50-byte aligned copy and an equality test the results are identical, and a local
// version costs no vector round trip. flushCache cannot be treated the same way -- it
// must run uncached from ROM (SYS-10), so it keeps its accessor.
void copyDescriptor(PsxDevice* dst, const PsxDevice* src) {
  auto* to = reinterpret_cast<uint32_t*>(dst);
  const auto* from = reinterpret_cast<const uint32_t*>(src);
  for (uint32_t i = 0; i < sizeof(PsxDevice) / sizeof(uint32_t); ++i) {
    to[i] = from[i];
  }
}

bool nameEquals(const char* a, const char* b) {
  while (*a != '\0' && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

}  // namespace

extern "C" {

PsxDevice* psxDeviceTable() { return g_devices; }

int32_t psxAddDevice(const PsxDevice* device) {
  for (auto& slot : g_devices) {
    // DEV-2: free means a null name.
    if (slot.name != 0) {
      continue;
    }
    // DEV-4: copied, not linked. The caller's struct may go out of scope afterwards.
    copyDescriptor(&slot, device);
    // DEV-4a: does nothing useful, and is kept because it is observable rather than
    // undefined (HEAP-0).
    psxDeviceFlushCache();
    // After the copy, so init sees the table's copy as the live one.
    psxInvokeDeviceHook(slot.init);
    return 1;
  }
  return 0;
}

void psxPrintInstalledDevices() {
  for (auto& slot : g_devices) {
    if (slot.name != 0) {
      psxKernelPrintf("\t%s:\t%s\n", psxDeviceNameText(slot.name),
                      psxDeviceNameText(slot.description));
    }
  }
}

PsxDevice* psxFindDevice(const char* name) {
  for (auto& slot : g_devices) {
    if (slot.name != 0 && nameEquals(name, psxDeviceNameText(slot.name))) {
      return &slot;
    }
  }
  // RING-7: the reference's second clear of the flow-control switch, on this path and
  // no other. Why a failed lookup should re-enable flow control is not established.
  psxSetIgnoreFlowControl(0);
  psxKernelPrintf("%s is not known device\n", name);
  psxKernelPrintf("Known devices are:\n");
  psxPrintInstalledDevices();
  return nullptr;
}

int32_t psxRemoveDevice(const char* name) {
  for (auto& slot : g_devices) {
    // DEV-5: string comparison, not pointer identity -- a caller may pass a different
    // buffer holding the same text.
    if (slot.name == 0 || !nameEquals(name, psxDeviceNameText(slot.name))) {
      continue;
    }
    psxInvokeDeviceHook(slot.deinit);
    // Only the name. The rest of the slot, both hooks included, is left for the next
    // psxAddDevice to overwrite -- the same convention as psxCloseEvent (EVT-6).
    slot.name = 0;
    return 1;
  }
  return 0;
}

}  // extern "C"
