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

#include <psx/device.hpp>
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
  // SIO-5d: a unit the device does not have, and C0(14h)'s unsupported operation.
  kPsxENxIo = 6,
  kPsxEBadF = 9,
  // DAPI-2: rename's two names must resolve to the same device.
  kPsxEXDev = 0x12,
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
  // FILE-4a: the unit number the filename's device prefix carried, written by open's
  // resolver. SIO-5a is its first reader -- it is which of the serial console's two
  // channels the descriptor names.
  uint32_t unit;  // 0x04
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
  // DIR-9a, DIR-9d: both written by the memory card's open, and by nothing else so far.
  // FD-10 listed the pair as unaccounted for.
  uint32_t size;   // 0x20 -- the file's size in bytes
  int32_t entry;   // 0x24 -- its directory entry's index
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

// -- The file functions ---------------------------------------------------------------
//
// Implements docs/spec/22-file-functions.md. Every one of these ends in a device-supplied
// entry point, so none of them can succeed until a device exists.

// FILE-4: split "bu00:\FOO" into device "bu", unit 0 and the remainder "\FOO". Returns
// the remainder, or null when no device matches -- the reference returns -1 for that.
//
// FILE-4a: the unit is HEXADECIMAL. FILE-4b: it is the trailing hex-digit run of the
// name, so a device whose name ends in one can never be opened.
const char* psxResolveFileName(const char* name, PsxDevice** device, int32_t* unit);

// STD-4: release the control block firstfile allocates once and never frees (DAPI-3).
// C0(12h) is the only caller, and the only thing in the image that gives it back.
void psxResetListingBlock();

// DAPI-5: what a listing fills in. Caller-supplied, so the layout is an interface -- but
// only these four fields are ever written, and nothing anywhere reads the struct back.
// How much bigger it is than this is the caller's business (DAPI-14).
struct PsxDirEntry {
  char name[0x14];     // 0x00
  uint32_t attribute;  // 0x14 -- the directory entry's state & 0xF0
  uint32_t size;       // 0x18 -- in bytes
  uint32_t reserved1C; // 0x1C -- untouched by anything here
  uint32_t head;       // 0x20 -- the file's first frame on the card
};

int32_t psxOpen(const char* name, int32_t mode);      // B0(32h)
int32_t psxLseek(int32_t fd, int32_t offset, int32_t whence);  // B0(33h)
int32_t psxRead(int32_t fd, void* buffer, int32_t length);     // B0(34h)
int32_t psxWrite(int32_t fd, const void* buffer, int32_t length);  // B0(35h)
int32_t psxClose(int32_t fd);                         // B0(36h)
int32_t psxIoctl(int32_t fd, int32_t cmd, int32_t arg);  // B0(37h)
int32_t psxIsatty(int32_t fd);                        // B0(39h)

// A0(6Fh), ALIAS-2. Clears the block's error word and returns 0 -- the whole of it.
// Takes a control block rather than a descriptor, so it is not one of the seven above.
//
// Implemented in src/boot/card_directory.cpp: it is an A-function and so has to be
// ROM-resident, and the reference keeps it beside the memory card's `format`. Which
// subsystem owns it is unestablished (docs/analysis/65 §4).
int32_t psxClearFileError(PsxFileControlBlock* file);

// -- DAPI-1: the directory API ----------------------------------------------------------
//
// Implements docs/spec/35-directory-api.md. Eight slots, each dispatching through one
// device entry point. All eight allocate a control block that is never a descriptor: it
// carries the unit and the device to the entry point and is released again (DAPI-1a).
//
// Two things catch callers out:
//
//   * The result sense inverts. A device returns 0 for success; these return 1.
//   * firstfile and nextfile do NOT invert -- they tail-call, so what comes back is the
//     device's own value, and errno is not written on a device failure (DAPI-3).

int32_t psxDeleteFile(const char* name);              // B0(45h) -> device +0x2C
int32_t psxUndeleteFile(const char* name);            // B0(46h) -> device +0x30
int32_t psxFormatDevice(const char* name);            // B0(41h) -> device +0x3C
int32_t psxRenameFile(const char* old_name, const char* new_name);  // B0(44h) -> +0x44
// DAPI-1: named after their slots. What the entry point is for is unestablished.
int32_t psxFileOp40(const char* name);                // B0(40h) -> device +0x40
int32_t psxFileOp4C(const char* name);                // B0(59h) -> device +0x4C

// B0(42h), B0(43h). The listing's control block is allocated once and kept (DAPI-3), so
// nextfile works only after a firstfile -- and after one on the SAME device.
PsxDirEntry* psxFirstFile(const char* name, PsxDirEntry* entry);
PsxDirEntry* psxNextFile(PsxDirEntry* entry);

// C0(16h). FILE-9: read and write each call this FIRST, so a transfer on one descriptor
// sends 0x6602 to the device of every other open one.
void psxSyncOpenFiles();

// FILE-9a: the only bit-test of the open flag anywhere. Everything else asks whether the
// whole word is zero (FD-8), and the two must not be unified.
inline constexpr uint32_t kPsxFileOpen = 0x1000;

// FILE-10: the one command ioctl answers itself, toggling bit 0x04 of the control
// block's flags -- a different word from the device flag of the same value.
inline constexpr int32_t kPsxIoctlSetFlag4 = 0x6601;
// FILE-9: what the broadcast sends. Meaning unestablished; it reaches device->ioctl.
inline constexpr int32_t kPsxIoctlSync = 0x6602;

// The caller's buffer in the form the control block stores it. The kernel never
// dereferences it -- it stores it or passes it straight to the device -- so this only
// has to round-trip. A cast on the target; tests/ substitutes its own.
PsxTargetAddr psxBufferAddr(const void* buffer);

// FILE-13: the seven dispatches. Bare target addresses out of a caller-supplied struct,
// which is DLV-7's problem and gets DLV-7's answer.
// FILE-2a: three arguments after all. The third looked like a leftover register and is
// not -- it is open's own `mode`, still live in $a2 at the dispatch, and DIR-9 is the
// device that reads it.
int32_t psxInvokeDeviceOpen(PsxTargetAddr op, PsxFileControlBlock* file, const char* name,
                            uint32_t mode);
int32_t psxInvokeDeviceTransfer(PsxTargetAddr op, PsxFileControlBlock* file, int32_t dir);
int32_t psxInvokeDeviceClose(PsxTargetAddr op, PsxFileControlBlock* file);
int32_t psxInvokeDeviceIoctl(PsxTargetAddr op, PsxFileControlBlock* file, int32_t cmd,
                             int32_t arg);
int32_t psxInvokeDeviceReadWrite(PsxTargetAddr op, PsxFileControlBlock* file,
                                 PsxTargetAddr buffer, int32_t length);

// DAPI-12: four more of the same, for the directory API. The first covers five slots --
// +0x2C, +0x30, +0x3C, +0x40 and +0x4C all take (fcb, name).
int32_t psxInvokeDeviceDirName(PsxTargetAddr op, PsxFileControlBlock* file,
                               const char* name);
PsxDirEntry* psxInvokeDeviceFirstFile(PsxTargetAddr op, PsxFileControlBlock* file,
                                      const char* name, PsxDirEntry* entry);
PsxDirEntry* psxInvokeDeviceNextFile(PsxTargetAddr op, PsxFileControlBlock* file,
                                     PsxDirEntry* entry);
int32_t psxInvokeDeviceRename(PsxTargetAddr op, PsxFileControlBlock* file1,
                              const char* name1, PsxFileControlBlock* file2,
                              const char* name2);

// FD-2b, DEV-2a: advertise both tables in low memory. Four stores to absolute
// addresses, so it belongs with the other target-only calls; C0(12h) is what calls it
// (CON-6).
void psxPublishTablePointers();

// FILE-8c: a device advertising kPsxDeviceBlock with a zero block size. The target takes
// a breakpoint exception, which is what the reference's divu guard does. Never returns.
[[noreturn]] void psxTrapZeroBlockSize();

}  // extern "C"
