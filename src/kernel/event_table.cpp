// The event descriptor table and the callback call, for the target build.
//
// Implements docs/spec/11-event-descriptors.md, EVT-2, EVT-7 and EVT-8, and
// docs/spec/15-deliver-event.md, DLV-7.
//
// Separated from the descriptor logic in src/lib/event.cpp so that file stays portable;
// tests/ links its own definitions of these three.

#include <psx/event.hpp>

#include <psx/hardware.inc>

namespace psx {
namespace {

// EVT-7: our choice. The reference's count is established at runtime, so the image does
// not fix one; 16 covers the driver set and nothing observable depends on the number
// beyond how many OpenEvent calls succeed.
constexpr uint32_t kEventCount = 16;

PsxEventDescriptor g_events[kEventCount];

void writeWord(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(address) = value;
}

}  // namespace

// Called from kernelInit. The pointers are ABI-visible: software reads them to walk the
// table itself.
void initEventTable() {
  for (auto& event : g_events) {
    event.status = kPsxEventFree;
  }
  writeWord(PSX_EVENT_TABLE_PTR, reinterpret_cast<uint32_t>(g_events));
  // EVT-2: a byte count, not a descriptor count.
  writeWord(PSX_EVENT_TABLE_BYTES_PTR, sizeof(g_events));
}

}  // namespace psx

extern "C" {

PsxEventDescriptor* psxEventTable() {
  auto* slot = reinterpret_cast<PsxEventDescriptor* volatile*>(
      PSX_KSEG1_BASE + PSX_EVENT_TABLE_PTR);
  return const_cast<PsxEventDescriptor*>(*slot);
}

uint32_t psxEventTableBytes() {
  return *reinterpret_cast<volatile uint32_t*>(PSX_KSEG1_BASE +
                                              PSX_EVENT_TABLE_BYTES_PTR);
}

void psxInvokeEventCallback(PsxTargetAddr func) {
  // DLV-4: no arguments and no return value. The reference sets neither up -- $a0/$a1
  // still hold class and spec at the first call only because nothing overwrote them,
  // which a callback must not rely on.
  reinterpret_cast<void (*)()>(func)();
}

}  // extern "C"
