#pragma once

// The file control block table: B0(54h), B0(55h).
//
// Implements docs/spec/21-file-descriptor-table.md.
//
// The table open allocates from and every other file function validates against, plus
// the errno word they all share. The file functions themselves are the next group --
// each dispatches into a device-supplied entry point whose signature is not established.
//
// Two things catch callers out:
//
//   * A free block is one whose flags word is ZERO. open assigns its mode argument
//     straight into that word, so open(name, 0) returns a block the allocator will
//     immediately hand out again and every other file function rejects.
//   * errno is never cleared. It holds the last error from any descriptor, so it means
//     nothing until a call has already reported failure through its return value.

#include <psx/event.hpp>  // PsxTargetAddr

#include <stdint.h>

extern "C" {

// FD-6: the four established values. Only EBADF is written by this group; the other
// three are open's and lseek's, and are defined here because the numbers are settled.
//
// The names are an inference -- they match conventional errno numbering, which is
// evidence about the reference's C library and not about this image. The numbers are
// what is normative.
enum PsxErrno : int32_t {
  kPsxEBadF = 9,
  kPsxENoDev = 0x13,
  kPsxEInval = 0x16,
  kPsxEMFile = 0x18,
};

// FD-3: 0x2C bytes. The layout is an interface, in the opposite direction to PsxDevice's
// (DEV-3): the kernel owns the table, but it passes a block to a device-supplied entry
// point as an argument, so a third-party driver reads these offsets.
struct PsxFileControlBlock {
  // FD-2a: free when zero. Otherwise it is open's mode argument, verbatim -- so this is
  // not a field the kernel composes, and 0x1000 is not what "open" is tested against.
  uint32_t flags;  // 0x00
  // open writes this from its name resolver. What it holds is unestablished; reserved
  // here means "preserve it, do not repurpose it", not "never touched".
  uint32_t reserved04;  // 0x04
  // A target address, not a host pointer: a host pointer is 8 bytes and would silently
  // move every field after it. Same reasoning as PsxDevice::name and EVT-3.
  PsxTargetAddr buffer;  // 0x08
  int32_t length;        // 0x0C -- the caller's, then rewritten in device blocks
  int32_t position;      // 0x10
  // FD-3a: a copy of the DEVICE's flag word, taken once at open, so the read/write hot
  // path does not chase the device pointer. Not more file flags -- the natural reading
  // is wrong, and docs/analysis/22 made exactly that mistake.
  uint32_t device_flags;  // 0x14
  int32_t error;          // 0x18
  PsxTargetAddr device;   // 0x1C
  uint32_t reserved20[2];  // 0x20
  int32_t descriptor;      // 0x28 -- the block's own number, written by open
};

// FD-2: all three reference images agree on 16 entries of 0x2C bytes and disagree on
// where the table sits, so the count is the design and the address is ours (DEV-2).
inline constexpr int32_t kPsxFileCount = 16;

// FD-4: descriptor number to control block. A bounds check and an index, deliberately
// NOT a liveness test -- an in-range descriptor that was never opened comes back as a
// valid pointer to a zeroed block, and six call sites test that separately.
PsxFileControlBlock* psxFileControlBlock(int32_t fd);

// FD-5: the first slot whose flags word is zero, or null when the table is full. The
// slot comes back exactly as its previous owner left it.
PsxFileControlBlock* psxAllocFileControlBlock();

// B0(54h). Returns errno without clearing it (FD-6a).
int32_t psxGetErrno();

// B0(55h). This file's error code, or -1 when the descriptor is out of range or free.
// FD-8a: the failure path overwrites errno, so a failed call destroys the state a
// caller may have been about to read with psxGetErrno.
int32_t psxGetError(int32_t fd);

// The errno word's setter. Separate because open, read, write, lseek and ioctl all
// write it, and because tests need to plant a value to observe.
void psxSetErrno(int32_t value);

// The table itself, for tests and for whatever eventually walks it.
PsxFileControlBlock* psxFileTable();

}  // extern "C"
