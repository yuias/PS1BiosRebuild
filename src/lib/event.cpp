// Event descriptors: C0(04h), B0(08h), B0(09h), B0(0Bh), B0(0Ch), B0(0Dh).
//
// Implements docs/spec/11-event-descriptors.md.
//
// Portable: the low-memory table reads live in src/kernel/event_table.cpp so tests/ can
// substitute its own table (EVT-8). These are B/C-functions, so they belong in the
// relocated kernel -- no PSX_ROM_TEXT.

#include <psx/event.hpp>

namespace {

// EVT-5: only the low 16 bits are used, and the result is not bounds-checked. Matching
// the reference: validating here would reject handles the console accepted.
PsxEventDescriptor* descriptorFor(int32_t handle) {
  return &psxEventTable()[handle & 0xFFFF];
}

}  // namespace

extern "C" {

int32_t psxFindFreeEvent() {
  // EVT-2: the size is in bytes, so the count is divided out. A size that is not a whole
  // multiple of the descriptor size truncates -- the trailing partial descriptor is
  // unreachable rather than rounded up into existence.
  const uint32_t count = psxEventTableBytes() / sizeof(PsxEventDescriptor);
  PsxEventDescriptor* table = psxEventTable();
  for (uint32_t i = 0; i < count; ++i) {
    if (table[i].status == kPsxEventFree) {
      return static_cast<int32_t>(i);
    }
  }
  return -1;
}

int32_t psxOpenEvent(int32_t class_, int32_t spec, int32_t mode,
                     PsxTargetAddr func) {
  const int32_t index = psxFindFreeEvent();
  if (index < 0) {
    return -1;
  }
  PsxEventDescriptor* d = &psxEventTable()[index];
  d->class_ = class_;
  d->spec = spec;
  d->mode = mode;
  d->func = func;
  // EVT-4: disabled, not enabled. Nothing fires until psxEnableEvent.
  d->status = kPsxEventDisabled;
  // reserved[] is deliberately not cleared, matching the reference.
  return index | kPsxEventHandleTag;
}

int32_t psxCloseEvent(int32_t handle) {
  descriptorFor(handle)->status = kPsxEventFree;
  // EVT-6: always 1. There is no failure to report and nothing checks this.
  return 1;
}

int32_t psxTestEvent(int32_t handle) {
  PsxEventDescriptor* d = descriptorFor(handle);
  // Equality, not a bit test: a descriptor in any other state -- including free --
  // reports 0 and is left alone.
  if (d->status != kPsxEventDelivered) {
    return 0;
  }
  d->status = kPsxEventEnabled;
  return 1;
}

int32_t psxEnableEvent(int32_t handle) {
  PsxEventDescriptor* d = descriptorFor(handle);
  if (d->status != kPsxEventFree) {
    // Unconditional, so a delivered-but-unconsumed event is discarded here. Falls out of
    // the reference's assignment rather than being deliberate, but it is observable.
    d->status = kPsxEventEnabled;
  }
  return 1;
}

int32_t psxDisableEvent(int32_t handle) {
  PsxEventDescriptor* d = descriptorFor(handle);
  if (d->status != kPsxEventFree) {
    d->status = kPsxEventDisabled;
  }
  return 1;
}

}  // extern "C"
