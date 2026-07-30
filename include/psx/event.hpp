#pragma once

// Event descriptors: C0(04h), B0(07h), B0(08h), B0(09h), B0(0Bh), B0(0Ch), B0(0Dh).
//
// Implements docs/spec/11-event-descriptors.md and docs/spec/15-deliver-event.md.
//
// WaitEvent is not here -- it blocks, so it is specified with the thread layer.
//
// Three things that catch callers out:
//
//   * OpenEvent leaves the event DISABLED. Nothing fires until psxEnableEvent.
//   * psxEnableEvent on a delivered event discards the undelivered notification,
//     because it assigns the enabled state unconditionally.
//   * Deliveries do not queue. A descriptor already at kPsxEventDelivered is skipped,
//     so five ticks and one tick are indistinguishable.

#include <stdint.h>

extern "C" {

// A 32-bit address in the target's address space.
//
// Deliberately not a host function pointer: the descriptor must be 0x1C bytes, and a
// function pointer is 8 bytes on a 64-bit host, which would silently change the layout
// off-target. The ABI is unaffected -- the reference passes this value in $a3 either way.
using PsxTargetAddr = uint32_t;

// Descriptor status. Compared for equality, never masked.
enum PsxEventStatus : uint32_t {
  kPsxEventFree = 0x0000,
  kPsxEventDisabled = 0x1000,
  kPsxEventEnabled = 0x2000,
  kPsxEventDelivered = 0x4000,
};

// Descriptor mode -- what DeliverEvent does with a match (DLV-3). Only these two values
// mean anything; a descriptor holding any other one matches and is then ignored.
//
// The values collide numerically with kPsxEventDisabled and kPsxEventEnabled. The
// meanings are unrelated, so the constants are kept separate on purpose.
enum PsxEventMode : int32_t {
  kPsxEventModeCallback = 0x1000,
  kPsxEventModeNoCallback = 0x2000,
};

// 0x1C bytes. Layout is observable -- software indexes the table itself.
struct PsxEventDescriptor {
  int32_t class_;
  uint32_t status;
  int32_t spec;
  int32_t mode;
  PsxTargetAddr func;
  // Reserved. DLV-6: nothing in the reference's event group -- DeliverEvent included --
  // reads or writes these, and OpenEvent does not clear them, so a reused descriptor
  // inherits the previous owner's values.
  uint32_t reserved[2];
};

// The tag OpenEvent puts in the handle. Not validated by anything.
inline constexpr int32_t kPsxEventHandleTag = 0xF1000000;

// First free descriptor index, or -1 when the table is full.
int32_t psxFindFreeEvent();

// Allocates a descriptor. Returns `index | kPsxEventHandleTag`, or -1 if the table is
// full. The descriptor is left DISABLED.
int32_t psxOpenEvent(int32_t class_, int32_t spec, int32_t mode,
                     PsxTargetAddr func);

// Marks the descriptor free. Always returns 1; the other fields are left as they were.
int32_t psxCloseEvent(int32_t handle);

// Consumes a delivered event and re-arms it. Returns 1 if it was delivered, else 0 and
// no change.
int32_t psxTestEvent(int32_t handle);

// Enables or disables a descriptor that is not free. Both always return 1, including
// when the descriptor was free and nothing happened.
int32_t psxEnableEvent(int32_t handle);
int32_t psxDisableEvent(int32_t handle);

// B0(07h). Notifies every ENABLED descriptor matching both class_ and spec: a
// kPsxEventModeNoCallback one is marked delivered, a kPsxEventModeCallback one has its
// func called. A broadcast, not a lookup -- there is no early exit and no return value.
void psxDeliverEvent(int32_t class_, int32_t spec);

// B0(0Ah). Consumes a delivery, blocking until there is one. Returns 1 once consumed, or
// 0 immediately if the descriptor is free or disabled.
//
// "Blocking" is a spin on the status word, not a scheduler call, so only an interrupt
// taken on this thread can end it (WAIT-4). Two ways to hang forever, both faithful:
// nothing enabled to raise an interrupt, or a kPsxEventModeCallback descriptor, which
// psxDeliverEvent never marks delivered.
int32_t psxWaitEvent(int32_t handle);

// B0(20h). Cancels an unconsumed delivery on every kPsxEventModeNoCallback descriptor
// matching class_ and spec -- psxDeliverEvent's walk with the test and store inverted.
void psxUnDeliverEvent(int32_t class_, int32_t spec);

// Resolves the table out of low memory. Defined per-configuration, as with
// psxExcChainTable -- see EVT-8.
PsxEventDescriptor* psxEventTable();
uint32_t psxEventTableBytes();

// Calls a descriptor's func. Per-configuration for the same reason as the two accessors
// above (DLV-7): func is a bare target address, so making a call out of it is a cast the
// target can perform and a 64-bit host cannot. No arguments, no return value.
void psxInvokeEventCallback(PsxTargetAddr func);

}  // extern "C"
