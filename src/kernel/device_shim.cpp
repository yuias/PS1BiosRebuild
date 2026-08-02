// The device table's two target-only calls.
//
// Implements docs/spec/20-device-table.md, DEV-4a and DEV-7.
//
// Separated from src/lib/device.cpp for the usual reason: one of these reaches ROM and
// the other casts a bare address into a call, and tests/ can do neither.

#include <psx/device.hpp>

#include <psx/hardware.inc>

extern "C" {

void psxDeviceFlushCache() {
  // SYS-11b: through the A0 vector, not by name. flushCache is ROM-resident and must
  // stay there to run uncached (SYS-10), while this is kernel code -- a `jal` cannot
  // cross that boundary and the linker would silently wrap it.
  //
  // Same route the reference takes, which reaches it through a cross-vector thunk
  // (DEV-8). $t0 and $t1 are the dispatcher's scratch (SYS-4), so they are the inputs.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x44;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

void psxInvokeDeviceHook(PsxTargetAddr hook) {
  // DEV-3 leaves both hooks as bare target addresses, so calling one is a cast. Unlike
  // psxInvokeEventCallback there is no null check: the reference calls whatever the
  // descriptor holds, and a device with no init is the caller's mistake.
  reinterpret_cast<void (*)()>(hook)();
}

const char* psxDeviceNameText(PsxTargetAddr name) {
  return reinterpret_cast<const char*>(name);
}

}  // extern "C"
