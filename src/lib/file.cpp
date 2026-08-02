// The file control block table and the file functions.
//
// Implements docs/spec/21-file-descriptor-table.md and docs/spec/22-file-functions.md.
//
// Portable apart from what src/kernel/file_shim.cpp holds (FD-9, FILE-13): the low-memory
// publication, the seven device dispatches, and the two address round trips. Everything
// here -- the resolver, the block arithmetic, the flag tests, the errno writes -- is
// host-tested.
//
// These are B-functions, so kernel-resident -- no PSX_ROM_UNIT.

#include <psx/file.hpp>

#include <psx/console_ring.hpp>
#include <psx/printf.hpp>

namespace {

PsxFileControlBlock g_files[kPsxFileCount];

// FD-6: an ordinary kernel variable, like the table base and unlike the event and
// thread table pointers, which low memory publishes. Nothing outside the kernel is
// shown reading it -- callers go through B0(54h).
int32_t g_errno;

// FILE-4d: the reference's is a 0x24-byte stack frame it can overrun. Ours is the same
// size and is bounded, so a longer name truncates and then matches nothing.
constexpr int32_t kPrefixBytes = 0x24;

// FILE-4a's classification, done locally rather than through psx::ctypeFlags.
//
// Two reasons, and SYS-11 enforces the first: ctypeFlags and psxToupper are A-functions
// and therefore ROM-resident, and this is kernel code, so a direct `jal` cannot reach
// them -- the link would silently wrap the target. The A0 vector would work (SYS-11b),
// but DEV-7a's precedent applies: for a test this small a local version is exactly
// equivalent and costs no round trip.
//
// Exactly equivalent, not approximately. Over 0x00-0x7F these agree with the reference
// table by inspection, and over 0x80-0xFF the table classifies everything as zero
// (CVT-2a) -- which is what these return too.
//
// The reference does not call a function here either: it indexes the classification
// table inline, because in that image the table is kernel-resident data.
bool isDecimalDigit(int32_t c) { return c >= '0' && c <= '9'; }

bool isHexDigit(int32_t c) {
  return isDecimalDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int32_t upper(int32_t c) { return (c >= 'a' && c <= 'z') ? c - 0x20 : c; }

}  // namespace

extern "C" {

PsxFileControlBlock* psxFileTable() { return g_files; }

int32_t psxGetErrno() {
  // FD-7, FD-6a: returned, not consumed. The variable keeps its value.
  return g_errno;
}

void psxSetErrno(int32_t value) { g_errno = value; }

PsxFileControlBlock* psxFileControlBlock(int32_t fd) {
  // FD-4: bounds only, and null rather than -1 out of range. Whether the block is live
  // is the caller's question; tightening it here would change six call sites at once.
  if (fd < 0 || fd >= kPsxFileCount) {
    return nullptr;
  }
  return &g_files[fd];
}

PsxFileControlBlock* psxAllocFileControlBlock() {
  for (auto& slot : g_files) {
    // FD-2a: free is the whole word being zero -- not the absence of an open bit.
    if (slot.flags != 0) {
      continue;
    }
    // FD-5: returned uninitialised, as the previous owner left it. Same convention as
    // psxCloseEvent (EVT-6) and psxRemoveDevice (DEV-5): releasing clears one word.
    return &slot;
  }
  // FD-5a, ABORT-3: this does not come back. The reference's `return 0` after it is
  // unreachable and is not reproduced (ABORT-3b) -- and neither is psxOpen's EMFILE
  // path, which was the only thing that would have read it.
  psxIoAbort("out of file descriptors", "");
}

int32_t psxGetError(int32_t fd) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  // FD-8: `flags == 0`, not `flags & 0x1000`. A block whose mode never contained the
  // open bit still passes here.
  if (file == nullptr || file->flags == 0) {
    // FD-8a: this destroys what a caller may have been about to read with psxGetErrno.
    // Deliberate -- asking for the error of a bad descriptor is itself an error.
    g_errno = kPsxEBadF;
    return -1;
  }
  return file->error;
}

// -- FILE-4: the filename resolver ----------------------------------------------------

const char* psxResolveFileName(const char* name, PsxDevice** device, int32_t* unit) {
  *unit = 0;

  // Leading spaces only -- not isspace. The reference compares against ' '.
  while (*name == ' ') {
    ++name;
  }

  // FILE-4d: bounded. The reference copies into a 0x24-byte stack frame with no check,
  // which is an overrun of its own frame -- undefined behaviour, so HEAP-0 says do not
  // reproduce it. A name too long to fit simply fails to match any device.
  char prefix[kPrefixBytes];
  int32_t length = 0;
  const char* cursor = name;
  while (*cursor != '\0' && *cursor != ':') {
    if (length < kPrefixBytes - 1) {
      prefix[length] = *cursor;
    }
    ++length;
    ++cursor;
  }
  if (length > kPrefixBytes - 1) {
    length = kPrefixBytes - 1;
  }
  prefix[length] = '\0';

  // FILE-4c: no ':' means the whole string is the device name and the unit stays 0. The
  // remainder then points at the terminating NUL.
  if (*cursor == ':') {
    // FILE-4b: the split point is the TRAILING run of hex digits, so it depends on the
    // characters rather than on a fixed prefix length.
    int32_t start = length;
    while (start > 0 && isHexDigit(static_cast<unsigned char>(prefix[start - 1]))) {
      --start;
    }
    // FILE-4a: base 16. The reference uppercases the digit it accumulates but classifies
    // the raw character, so 'a'-'f' work and the two tests never disagree.
    for (int32_t i = start; i < length; ++i) {
      const int32_t raw = static_cast<unsigned char>(prefix[i]);
      *unit = *unit * 16 + (isDecimalDigit(raw) ? raw - '0' : upper(raw) - 0x37);
    }
    prefix[start] = '\0';
    ++cursor;
  }

  *device = psxFindDevice(prefix);
  if (*device == nullptr) {
    return nullptr;
  }
  return cursor;
}

// -- FILE-5, FILE-6: the lifecycle ----------------------------------------------------

int32_t psxOpen(const char* name, int32_t mode) {
  // ABORT-3a: no full-table branch. psxAllocFileControlBlock aborts rather than
  // returning null, so kPsxEMFile is a value the reference defines and never writes.
  PsxFileControlBlock* file = psxAllocFileControlBlock();

  PsxDevice* device = nullptr;
  int32_t unit = 0;
  const char* rest = psxResolveFileName(name, &device, &unit);
  if (rest == nullptr) {
    g_errno = kPsxENoDev;
    // Clearing the flags word is the whole of releasing the slot (FD-2a).
    file->flags = 0;
    return -1;
  }

  // FILE-5: mode goes in verbatim. open(name, 0) therefore yields a block the allocator
  // hands straight back out -- FD-2a, kept.
  file->flags = static_cast<uint32_t>(mode);
  file->unit = static_cast<uint32_t>(unit);
  file->device = psxDeviceAddr(device);
  // FD-3a: the copy, so the read/write hot path does not chase the device pointer.
  file->device_flags = device->flags;

  // FILE-2a: the block carries the device and the unit, `rest` names the file within it,
  // and `mode` rides along in $a2 -- DIR-9 is the device that reads it.
  if (psxInvokeDeviceOpen(device->open, file, rest, static_cast<uint32_t>(mode)) != 0) {
    g_errno = file->error;
    file->flags = 0;
    return -1;
  }

  // After the device's open, so a device that seeks during it has that discarded.
  file->position = 0;
  file->descriptor = static_cast<int32_t>(file - psxFileTable());
  return file->descriptor;
}

int32_t psxClose(int32_t fd) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  if (file == nullptr || file->flags == 0) {
    g_errno = kPsxEBadF;
    return -1;
  }
  const int32_t result =
      psxInvokeDeviceClose(psxDeviceFromAddr(file->device)->close, file);
  // FILE-6a: unconditional -- it is the reference's branch delay slot. A failed close
  // still loses the handle.
  file->flags = 0;
  if (result != 0) {
    g_errno = file->error;
    return -1;
  }
  return fd;
}

// -- FILE-7: lseek --------------------------------------------------------------------

int32_t psxLseek(int32_t fd, int32_t offset, int32_t whence) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  if (file == nullptr || file->flags == 0) {
    g_errno = kPsxEBadF;
    return -1;
  }
  switch (whence) {
    case 0:
      file->position = offset;
      break;
    case 1:
      file->position += offset;
      break;
    case 2:
      // FILE-7a: accepted and does nothing. It falls through the reference's range test
      // into the common return, so SEEK_END reports the current position.
      break;
    default:
      psxKernelPrintf("invalid lseek arg");
      g_errno = kPsxEInval;
      file->error = kPsxEInval;
      return -1;
  }
  // The device is never consulted and no bound is checked.
  return file->position;
}

// -- FILE-8, FILE-9: the transfers ----------------------------------------------------

void psxSyncOpenFiles() {
  for (int32_t fd = 0; fd < kPsxFileCount; ++fd) {
    // FILE-9a: the only bit-test of the open flag. Everything else asks `flags == 0`.
    if ((psxFileTable()[fd].flags & kPsxFileOpen) != 0) {
      psxIoctl(fd, kPsxIoctlSync, 0);
    }
  }
}

namespace {

// FILE-8: read and write differ in three places and agree everywhere else.
int32_t transfer(int32_t fd, const void* buffer, int32_t length,
                 PsxDeviceDirection direction) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  if (file == nullptr || file->flags == 0) {
    g_errno = kPsxEBadF;
    return -1;
  }

  // FILE-9: before anything else, and to every open descriptor rather than this one.
  psxSyncOpenFiles();

  PsxDevice* device = psxDeviceFromAddr(file->device);
  int32_t result;

  if ((file->device_flags & kPsxDeviceDirect) != 0) {
    // FILE-8a: the device owns buffer, length and position on this path. We touch none.
    const PsxTargetAddr op =
        direction == kPsxDeviceRead ? device->read : device->write;
    result = psxInvokeDeviceReadWrite(op, file, psxBufferAddr(buffer), length);
  } else {
    file->buffer = psxBufferAddr(buffer);
    file->length = length;
    if ((device->flags & kPsxDeviceBlock) != 0) {
      if (device->block_size == 0) {
        // FILE-8c: the reference's divu takes a breakpoint exception here.
        psxTrapZeroBlockSize();
      }
      if (file->position % device->block_size != 0) {
        // "boundry" is the reference's spelling, in both read's copy and write's.
        psxKernelPrintf("offset not on block boundry\n");
        // FILE-8d: the only failure path in either function that leaves errno alone.
        return -1;
      }
      // FILE-8b: rewritten in place, in BLOCKS. Truncating, so a partial trailing block
      // is dropped and a length below one block becomes zero.
      file->length /= device->block_size;
    }
    result = psxInvokeDeviceTransfer(device->transfer, file, direction);
    if (result > 0) {
      file->position += result;
    }
  }

  if (result < 0) {
    g_errno = file->error;
  }
  return result;
}

}  // namespace

int32_t psxRead(int32_t fd, void* buffer, int32_t length) {
  return transfer(fd, buffer, length, kPsxDeviceRead);
}

int32_t psxWrite(int32_t fd, const void* buffer, int32_t length) {
  return transfer(fd, buffer, length, kPsxDeviceWrite);
}

// -- FILE-10, FILE-11 -----------------------------------------------------------------

int32_t psxIoctl(int32_t fd, int32_t cmd, int32_t arg) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  if (file == nullptr || file->flags == 0) {
    g_errno = kPsxEBadF;
    return -1;
  }
  if (cmd == kPsxIoctlSetFlag4) {
    // A bit of the CONTROL BLOCK's flags, not of the device's. Nothing reads it.
    file->flags = arg != 0 ? (file->flags | 0x04) : (file->flags & ~0x04u);
    return 1;
  }
  // FILE-10a: -1, 1 and 0 do not nest. All three are reachable.
  if (psxInvokeDeviceIoctl(psxDeviceFromAddr(file->device)->ioctl, file, cmd, arg) >= 0) {
    return 1;
  }
  g_errno = file->error;
  return 0;
}

int32_t psxIsatty(int32_t fd) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  // FILE-11a: no flags test, deliberately -- the reference has none either. The null
  // check is ours: the reference reads address 0x04 instead, which is defined on the
  // machine and undefined in C++, so HEAP-0 splits the two halves.
  if (file == nullptr || file->device == 0) {
    return 0;
  }
  return (psxDeviceFromAddr(file->device)->flags & kPsxDeviceTty) != 0 ? 1 : 0;
}

// -- DAPI-1: the directory API ----------------------------------------------------------

namespace {

// DAPI-1a. `offset` names the entry point within the descriptor, which is the only thing
// that differs between five of the eight slots. Taking a member pointer keeps the
// dispatch one line and the offsets in one place.
using PsxDeviceOpField = PsxTargetAddr PsxDevice::*;

int32_t dirOp(const char* name, PsxDeviceOpField op) {
  // DAPI-1b: no full-table branch. psxAllocFileControlBlock aborts instead of returning
  // null (ABORT-3a), so this group's five kPsxEMFile writes are unreachable too.
  PsxFileControlBlock* file = psxAllocFileControlBlock();

  PsxDevice* device = nullptr;
  int32_t unit = 0;
  const char* rest = psxResolveFileName(name, &device, &unit);
  if (rest == nullptr) {
    g_errno = kPsxENoDev;
    file->flags = 0;
    return 0;
  }

  // Not a descriptor: `flags` is never given a mode, so the block reads as free the whole
  // time it is in use. Only the unit and the device are carried.
  file->unit = static_cast<uint32_t>(unit);
  file->device = psxDeviceAddr(device);
  const int32_t result = psxInvokeDeviceDirName(device->*op, file, rest);
  file->flags = 0;
  if (result != 0) {
    g_errno = file->error;
    return 0;
  }
  // The sense inverts exactly once: a device answers 0 for success and this answers 1.
  return 1;
}

// DAPI-3: the listing's control block, allocated by the first firstfile and never
// released. The reference keeps it at 0x7480, which project-state listed as unidentified.
PsxFileControlBlock* g_listing;

}  // namespace

// STD-4: C0(12h) releases it, and nothing else in the image ever does. The pointer stays
// private -- what a caller can do is give it back, not look at it.
void psxResetListingBlock() { g_listing = nullptr; }

int32_t psxDeleteFile(const char* name) { return dirOp(name, &PsxDevice::erase); }

int32_t psxUndeleteFile(const char* name) { return dirOp(name, &PsxDevice::undelete); }

int32_t psxFormatDevice(const char* name) { return dirOp(name, &PsxDevice::format); }

int32_t psxFileOp40(const char* name) { return dirOp(name, &PsxDevice::op40); }

int32_t psxFileOp4C(const char* name) { return dirOp(name, &PsxDevice::op4C); }

PsxDirEntry* psxFirstFile(const char* name, PsxDirEntry* entry) {
  if (g_listing == nullptr) {
    g_listing = psxAllocFileControlBlock();
  }

  PsxDevice* device = nullptr;
  int32_t unit = 0;
  const char* rest = psxResolveFileName(name, &device, &unit);
  if (rest == nullptr) {
    g_errno = kPsxENoDev;
    // DAPI-3b: released to the allocator and still recorded as the listing's block, so a
    // later open can be handed it and then have its unit and device overwritten.
    g_listing->flags = 0;
    return nullptr;
  }

  g_listing->unit = static_cast<uint32_t>(unit);
  g_listing->device = psxDeviceAddr(device);
  // DAPI-3: a tail call. The device's own value reaches the caller, and a device failure
  // writes no errno.
  return psxInvokeDeviceFirstFile(device->firstfile, g_listing, rest, entry);
}

PsxDirEntry* psxNextFile(PsxDirEntry* entry) {
  // DAPI-3a: the reference dereferences the null and calls whatever address 0x1C holds.
  // HEAP-0: a wild jump is undefined behaviour, not an observable result. The device test
  // is the same split psxIsatty makes (FILE-11a) -- a block that was never a listing's
  // holds no device, and the reference calls through the zero anyway.
  if (g_listing == nullptr || g_listing->device == 0) {
    return nullptr;
  }
  PsxDevice* device = psxDeviceFromAddr(g_listing->device);
  return psxInvokeDeviceNextFile(device->nextfile, g_listing, entry);
}

int32_t psxRenameFile(const char* old_name, const char* new_name) {
  // DAPI-2: these are the SAME block. The allocator marks nothing (FD-5) and nothing here
  // writes a flags word, so both calls find the same free slot -- which is why the second
  // pair of stores below decides the unit the entry point sees. Left as written.
  PsxFileControlBlock* file1 = psxAllocFileControlBlock();
  PsxFileControlBlock* file2 = psxAllocFileControlBlock();

  PsxDevice* device1 = nullptr;
  PsxDevice* device2 = nullptr;
  int32_t unit1 = 0;
  int32_t unit2 = 0;

  const char* rest1 = psxResolveFileName(old_name, &device1, &unit1);
  if (rest1 == nullptr) {
    g_errno = kPsxENoDev;
    file2->flags = 0;
    file1->flags = 0;
    return 0;
  }
  const char* rest2 = psxResolveFileName(new_name, &device2, &unit2);
  // DAPI-2: the DEVICES are compared, not the units -- so "bu00:A" to "bu01:B" passes
  // and then happens entirely on unit 0. And this runs before rest2's own test, so a
  // second name that names no device reports EXDEV rather than ENODEV.
  if (device1 != device2) {
    g_errno = kPsxEXDev;
    file2->flags = 0;
    file1->flags = 0;
    return 0;
  }
  if (rest2 == nullptr) {
    g_errno = kPsxENoDev;
    file2->flags = 0;
    file1->flags = 0;
    return 0;
  }

  file1->unit = static_cast<uint32_t>(unit1);
  file1->device = psxDeviceAddr(device1);
  file2->unit = static_cast<uint32_t>(unit2);
  file2->device = psxDeviceAddr(device2);
  const int32_t result =
      psxInvokeDeviceRename(device1->rename, file1, rest1, file2, rest2);
  file2->flags = 0;
  file1->flags = 0;
  if (result != 0) {
    g_errno = file1->error;
    return 0;
  }
  return 1;
}

}  // extern "C"
