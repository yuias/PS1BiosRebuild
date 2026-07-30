#pragma once

// The device table: B0(47h), B0(48h).
//
// Implements docs/spec/20-device-table.md.
//
// The registry `open` resolves a filename's device prefix against, and the first
// self-contained piece of the file abstraction.
//
// Two things catch callers out:
//
//   * AddDevice COPIES the descriptor. The caller's struct may go out of scope
//     afterwards, and editing it later does not reach the table.
//   * RemoveDevice matches by string comparison, not by pointer identity.

#include <psx/event.hpp>  // PsxTargetAddr

#include <stdint.h>

extern "C" {

// DEV-3: 0x50 bytes. A device is supplied by the caller, so the layout is an interface.
// Only three fields are established; the rest are the per-operation entry points that
// open/read/write dispatch through, which the analysis did not enumerate.
struct PsxDevice {
  // A target address, not a const char*: a host pointer is 8 bytes and would silently
  // move every field after it. The event descriptor's `func` is 32-bit for the same
  // reason (EVT-3), and a host test caught that one too.
  PsxTargetAddr name;        // 0x00 -- a slot is free when this is 0
  uint32_t reserved04[3];    // 0x04
  PsxTargetAddr init;        // 0x10
  uint32_t reserved14[13];   // 0x14
  PsxTargetAddr deinit;      // 0x48
  uint32_t reserved4C;       // 0x4C
};

// DEV-2: our choice, matching the reference's count. Nothing outside the kernel walks
// this table, so neither its address nor its size is forced on us.
inline constexpr uint32_t kPsxDeviceCount = 10;

// B0(47h). Copies the descriptor into a free slot, flushes the cache, then calls its
// init. Returns 1, or 0 when every slot is taken.
int32_t psxAddDevice(const PsxDevice* device);

// B0(48h). Finds the slot whose name compares equal, calls its deinit and frees it.
// Returns 1, or 0 when no slot matches.
int32_t psxRemoveDevice(const char* name);

// The table itself, for tests and for whatever eventually walks it.
PsxDevice* psxDeviceTable();

// DEV-4a: A0(44h). Useless here -- it invalidates the instruction cache and what was
// written is data -- but observable, so it is kept. Per-configuration because SYS-11b
// forbids a direct call from the kernel into ROM.
void psxDeviceFlushCache();

// Calls a descriptor's init or deinit. Same reasoning as psxInvokeEventCallback (DLV-7):
// a bare target address is a call the target can make and a 64-bit host cannot.
void psxInvokeDeviceHook(PsxTargetAddr hook);

// Resolves a stored name into readable characters. Per-configuration for the same reason
// as the hook: on the target it is a cast, and a 64-bit host cannot round-trip a pointer
// through 32 bits.
const char* psxDeviceNameText(PsxTargetAddr name);

}  // extern "C"
