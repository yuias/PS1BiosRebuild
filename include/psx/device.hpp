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

// FILE-3: the flag word at +0x04.
enum PsxDeviceFlag : uint32_t {
  // Unestablished (FILE-3). Set on both reference tty descriptors and on neither of
  // cdrom or bu, so "character device" is the obvious guess and stays a guess. Defined
  // so a device author can match the reference and so nothing else claims the bit.
  kPsxDeviceCharacter = 0x01,
  kPsxDeviceTty = 0x02,    // isatty reports true
  kPsxDeviceBlock = 0x04,  // block_size is meaningful
  kPsxDeviceDirect = 0x10, // dispatch through read/write, not through transfer
};

// FILE-8: what read and write pass device->transfer as its direction.
enum PsxDeviceDirection : int32_t {
  kPsxDeviceRead = 1,
  kPsxDeviceWrite = 2,
};

// DEV-3, widened by FILE-2: 0x50 bytes -- four data words, then sixteen entry points.
// A device is supplied by the caller, so the layout is an interface.
//
// FILE-2b: unused entry points must point at a do-nothing stub, never be null. Every
// reference device does, and no dispatch here checks.
struct PsxDevice {
  // A target address, not a const char*: a host pointer is 8 bytes and would silently
  // move every field after it. The event descriptor's `func` is 32-bit for the same
  // reason (EVT-3), and a host test caught that one too.
  PsxTargetAddr name;         // 0x00 -- a slot is free when this is 0
  uint32_t flags;             // 0x04
  int32_t block_size;         // 0x08 -- only under kPsxDeviceBlock
  PsxTargetAddr description;  // 0x0C -- human-readable, e.g. "MEMORY CARD"
  PsxTargetAddr init;         // 0x10 -- init()
  PsxTargetAddr open;         // 0x14 -- open(fcb, name)      FILE-2a: two arguments
  PsxTargetAddr transfer;     // 0x18 -- transfer(fcb, dir)
  PsxTargetAddr close;        // 0x1C -- close(fcb)
  PsxTargetAddr ioctl;        // 0x20 -- ioctl(fcb, cmd, arg)
  PsxTargetAddr read;         // 0x24 -- read(fcb, buf, len)  under kPsxDeviceDirect
  PsxTargetAddr write;        // 0x28 -- write(fcb, buf, len) under kPsxDeviceDirect
  // FILE-14: the directory API. Populated on the reference's memory card and partly on
  // its CD-ROM, and reached by nothing implemented here.
  PsxTargetAddr reserved2C[7];  // 0x2C
  PsxTargetAddr deinit;         // 0x48 -- deinit()
  PsxTargetAddr reserved4C;     // 0x4C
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

// B0(49h). Prints one line per registered device: a tab, the name, a colon, a tab, the
// description. DEV-1 deferred this until printf existed; it now does.
void psxPrintInstalledDevices();

// The table itself, for tests and for whatever eventually walks it.
PsxDevice* psxDeviceTable();

// FILE-4: the lookup `open`'s filename resolver ends in. Null when no slot's name
// compares equal. Matched by text, as psxRemoveDevice is (DEV-5).
PsxDevice* psxFindDevice(const char* name);

// A device descriptor in the form a file control block stores it, and back. On the
// target both are casts; a 64-bit host cannot round-trip a pointer through 32 bits, so
// tests/ substitutes a registry. Same reasoning as psxDeviceNameText.
PsxTargetAddr psxDeviceAddr(const PsxDevice* device);
PsxDevice* psxDeviceFromAddr(PsxTargetAddr address);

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
