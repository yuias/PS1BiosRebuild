// Event descriptors: C0(04h), B0(07h), B0(08h), B0(09h), B0(0Bh), B0(0Ch), B0(0Dh).
//
// Implements docs/spec/11-event-descriptors.md and docs/spec/15-deliver-event.md.
//
// Portable: the low-memory table reads and the callback call live in
// src/kernel/event_table.cpp so tests/ can substitute its own (EVT-8, DLV-7). These are
// B/C-functions, so they belong in the relocated kernel -- no PSX_ROM_TEXT.

#include <psx/event.hpp>

namespace {

// EVT-5: only the low 16 bits are used, and the result is not bounds-checked. Matching
// the reference: validating here would reject handles the console accepted.
PsxEventDescriptor* descriptorFor(int32_t handle) {
  return &psxEventTable()[handle & 0xFFFF];
}

// EVT-2: the size is in bytes, so the count is divided out. A size that is not a whole
// multiple of the descriptor size truncates -- the trailing partial descriptor is
// unreachable rather than rounded up into existence.
uint32_t descriptorCount() {
  return psxEventTableBytes() / sizeof(PsxEventDescriptor);
}

}  // namespace

extern "C" {

int32_t psxFindFreeEvent() {
  const uint32_t count = descriptorCount();
  PsxEventDescriptor* table = psxEventTable();
  for (uint32_t i = 0; i < count; ++i) {
    if (table[i].status == kPsxEventFree) {
      return static_cast<int32_t>(i);
    }
  }
  return -1;
}

void psxDeliverEvent(int32_t class_, int32_t spec) {
  const uint32_t count = descriptorCount();
  // Resolved once, as the reference does: a callback that reopens the table is not
  // noticed by the walk it interrupted.
  PsxEventDescriptor* table = psxEventTable();

  // DLV-5: a broadcast. No early exit, so every matching descriptor fires and two
  // descriptors on the same class/spec both receive it.
  for (uint32_t i = 0; i < count; ++i) {
    PsxEventDescriptor* d = &table[i];

    // DLV-2: status first, which is what makes free, disabled and already-delivered
    // descriptors invisible. DLV-2a: skipping kPsxEventDelivered is why deliveries do
    // not queue -- psxTestEvent is the only way back to deliverable.
    if (d->status != kPsxEventEnabled || d->class_ != class_ || d->spec != spec) {
      continue;
    }

    // DLV-3: two modes and deliberately no default case. A descriptor with any other
    // mode has matched and is then left exactly as it was, with nothing reported.
    if (d->mode == kPsxEventModeNoCallback) {
      d->status = kPsxEventDelivered;
    } else if (d->mode == kPsxEventModeCallback && d->func != 0) {
      // DLV-4: no arguments, return value discarded, and status stays enabled -- so a
      // callback-mode descriptor is never visible to psxTestEvent.
      psxInvokeEventCallback(d->func);
    }
  }
}

int32_t psxWaitEvent(int32_t handle) {
  PsxEventDescriptor* d = descriptorFor(handle);
  // WAIT-3: every read goes through volatile. The loop below can only be ended by an
  // interrupt writing this word, so a load hoisted out of it would spin forever -- and
  // nothing in tests/ can catch that, which is why WAIT-3a decodes the built image.
  volatile uint32_t* status = &d->status;

  if (*status != kPsxEventDelivered) {
    // WAIT-2: free and disabled return 0 instead of blocking. Neither can ever be
    // delivered to, so waiting on one would be a guaranteed hang.
    if (*status != kPsxEventEnabled) {
      return 0;
    }
    // WAIT-4: a spin, not a scheduler call -- an interrupt is taken on this thread, a
    // verifier calls psxDeliverEvent, and ReturnFromException resumes here.
    // WAIT-5: mode is not checked, so an enabled callback-mode descriptor never leaves
    // this loop. Reproduced: checking it would return where the console hangs.
    while (*status != kPsxEventDelivered) {
    }
  }

  // The same consume step as psxTestEvent.
  *status = kPsxEventEnabled;
  return 1;
}

void psxUnDeliverEvent(int32_t class_, int32_t spec) {
  const uint32_t count = descriptorCount();
  PsxEventDescriptor* table = psxEventTable();

  // WAIT-6: psxDeliverEvent's walk with the status test and the store inverted, so it is
  // a broadcast with no early exit for the same reasons (DLV-5).
  for (uint32_t i = 0; i < count; ++i) {
    PsxEventDescriptor* d = &table[i];
    if (d->status != kPsxEventDelivered || d->class_ != class_ || d->spec != spec) {
      continue;
    }
    // Redundant -- psxDeliverEvent never puts a callback-mode descriptor into the
    // delivered state -- but the reference tests it, so it is not a second meaning for
    // the field and is kept rather than reasoned away.
    if (d->mode != kPsxEventModeNoCallback) {
      continue;
    }
    d->status = kPsxEventEnabled;
  }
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
