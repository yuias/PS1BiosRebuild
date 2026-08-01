// Tests for docs/spec/21-file-descriptor-table.md and docs/spec/22-file-functions.md.

#include "console_stub.hpp"
#include "device_stub.hpp"
#include "file_stub.hpp"

#include <psx/file.hpp>

#include <cstdio>
#include <cstring>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

// The table is an ordinary array in portable code, so the test owns it directly -- only
// the dispatches and the address round trips need a stub (FILE-13).
void resetTable() {
  std::memset(psxFileTable(), 0, kPsxFileCount * sizeof(PsxFileControlBlock));
  psxSetErrno(0);
  resetTestDevices();
  resetTestFileOps();
}

// Entry point addresses distinct enough that a test can tell which one ran.
constexpr PsxTargetAddr kOpOpen = 0x100;
constexpr PsxTargetAddr kOpTransfer = 0x200;
constexpr PsxTargetAddr kOpClose = 0x300;
constexpr PsxTargetAddr kOpIoctl = 0x400;
constexpr PsxTargetAddr kOpRead = 0x500;
constexpr PsxTargetAddr kOpWrite = 0x600;
// DAPI-1: one per directory-API offset, so a test can name which slot dispatched.
constexpr PsxTargetAddr kOpErase = 0x700;
constexpr PsxTargetAddr kOpUndelete = 0x800;
constexpr PsxTargetAddr kOpFirstFile = 0x900;
constexpr PsxTargetAddr kOpNextFile = 0xA00;
constexpr PsxTargetAddr kOpFormat = 0xB00;
constexpr PsxTargetAddr kOp40 = 0xC00;
constexpr PsxTargetAddr kOpRename = 0xD00;
constexpr PsxTargetAddr kOp4C = 0xE00;

// FILE-2b: every entry point populated, as every reference device does.
PsxDevice* installDevice(const char* name, uint32_t flags, int32_t block_size = 1) {
  PsxDevice d{};
  d.name = testName(name);
  d.description = testName("test device");
  d.flags = flags;
  d.block_size = block_size;
  d.open = kOpOpen;
  d.transfer = kOpTransfer;
  d.close = kOpClose;
  d.ioctl = kOpIoctl;
  d.read = kOpRead;
  d.write = kOpWrite;
  d.erase = kOpErase;
  d.undelete = kOpUndelete;
  d.firstfile = kOpFirstFile;
  d.nextfile = kOpNextFile;
  d.format = kOpFormat;
  d.op40 = kOp40;
  d.rename = kOpRename;
  d.op4C = kOp4C;
  psxAddDevice(&d);
  return psxFindDevice(name);
}

// -- FD-3: layout ---------------------------------------------------------------

void testControlBlockLayout() {
  // Observable: the kernel hands a block to a device-supplied entry point, so a driver
  // reads these offsets.
  expectEq(static_cast<long>(sizeof(PsxFileControlBlock)), 0x2C,
           "FD-3: a control block is 0x2C bytes");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, flags)), 0x00,
           "FD-3: flags at 0x00");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, buffer)), 0x08,
           "FD-3: buffer at 0x08");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, length)), 0x0C,
           "FD-3: length at 0x0C");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, position)), 0x10,
           "FD-3: position at 0x10");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, device_flags)), 0x14,
           "FD-3a: the device's flag word at 0x14");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, error)), 0x18,
           "FD-3: error at 0x18");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, device)), 0x1C,
           "FD-3: device at 0x1C");
  expectEq(static_cast<long>(__builtin_offsetof(PsxFileControlBlock, descriptor)), 0x28,
           "FD-3: descriptor at 0x28");
}

// -- FD-2, FD-4: the lookup -----------------------------------------------------

void testLookupBounds() {
  resetTable();

  expect(psxFileControlBlock(0) == psxFileTable(), "FD-4: 0 is the first entry");
  expect(psxFileControlBlock(kPsxFileCount - 1) == psxFileTable() + kPsxFileCount - 1,
         "FD-4: 15 is the last entry");

  // Null, not -1. Every caller's rejection test starts by comparing against null.
  expect(psxFileControlBlock(-1) == nullptr, "FD-4: negative is rejected");
  expect(psxFileControlBlock(kPsxFileCount) == nullptr, "FD-4: 16 is out of range");
  expect(psxFileControlBlock(0x7FFFFFFF) == nullptr, "FD-4: far out of range too");
}

void testLookupDoesNotTestLiveness() {
  resetTable();

  // The whole point of FD-4. An in-range descriptor that was never opened is a valid
  // pointer to a zeroed block -- six callers depend on being handed one so they can
  // apply their own flags test.
  PsxFileControlBlock* file = psxFileControlBlock(7);
  expect(file != nullptr, "FD-4: an unopened in-range descriptor still resolves");
  expectEq(static_cast<long>(file->flags), 0, "FD-4: and the block it points at is free");
}

void testTableStride() {
  resetTable();

  // 0x2C is not a power of two, which is why the reference computes it with shifts and
  // subtracts rather than a multiply. The result is what matters here.
  const auto first = reinterpret_cast<char*>(psxFileControlBlock(0));
  const auto second = reinterpret_cast<char*>(psxFileControlBlock(1));
  expectEq(second - first, 0x2C, "FD-2: entries are 0x2C bytes apart");
  expectEq(kPsxFileCount, 16, "FD-2: sixteen of them");
}

// -- FD-5, FD-2a: the allocator -------------------------------------------------

void testAllocTakesTheLowestFreeSlot() {
  resetTable();

  expect(psxAllocFileControlBlock() == psxFileTable(), "FD-5: first fit is index 0");

  psxFileTable()[0].flags = 0x1000;
  expect(psxAllocFileControlBlock() == psxFileTable() + 1,
         "FD-5: and index 1 once index 0 is taken");
}

void testAllocFreeMeansZero() {
  resetTable();

  // FD-2a: not "the open bit is clear". Any non-zero flags word means occupied, which is
  // what makes open(name, 0) produce a block the allocator hands straight back out.
  psxFileTable()[0].flags = 1;
  expect(psxAllocFileControlBlock() == psxFileTable() + 1,
         "FD-2a: a flags word of 1 is occupied, open bit or not");

  resetTable();
  psxFileTable()[0].flags = 0;
  psxFileTable()[0].error = 0x55;
  psxFileTable()[0].device = 0x80001234;
  expect(psxAllocFileControlBlock() == psxFileTable(),
         "FD-2a: a zeroed flags word is free however dirty the rest is");
}

void testAllocReturnsTheSlotUninitialised() {
  resetTable();

  // FD-5: the caller gets the slot exactly as the previous owner left it. open is what
  // overwrites the fields it cares about; nothing here clears anything.
  psxFileTable()[0].error = 0x55;
  psxFileTable()[0].position = 0x1000;

  PsxFileControlBlock* slot = psxAllocFileControlBlock();
  expectEq(static_cast<long>(slot->error), 0x55, "FD-5: stale error survives the alloc");
  expectEq(static_cast<long>(slot->position), 0x1000, "FD-5: so does a stale position");
}

void testAllocExhaustion() {
  resetTable();

  PsxDevice* device = installDevice("bu", 0);
  for (int32_t i = 0; i < kPsxFileCount; ++i) {
    expect(psxAllocFileControlBlock() == psxFileTable() + i, "FD-5: hands out in order");
    psxFileTable()[i].flags = 0x1000;
    // FD-5a's message now goes out, and printing reaches write, which syncs every OPEN
    // descriptor (FILE-9). So these need a device to point at -- a block with flags set
    // and none would fault here and on a real machine alike.
    psxFileTable()[i].device = psxDeviceAddr(device);
  }
  // FD-5a: null, and the diagnostic is emitted rather than deferred.
  // FD-5 as corrected by ABORT-3a: it does not give null, it does not come back.
  expect(testAborts([] { (void)psxAllocFileControlBlock(); }),
         "FD-5, ABORT-3a: a full table aborts");

  // Freeing one word is enough to make the slot available again, as EVT-6 and DEV-5 do.
  psxFileTable()[9].flags = 0;
  expect(psxAllocFileControlBlock() == psxFileTable() + 9, "FD-5: and it is reusable");
}

// -- FD-6, FD-7: errno ----------------------------------------------------------

void testGetErrnoDoesNotClear() {
  resetTable();

  psxSetErrno(kPsxEInval);
  expectEq(psxGetErrno(), kPsxEInval, "FD-7: returns the word");
  expectEq(psxGetErrno(), kPsxEInval, "FD-6a: and a read does not clear it");
}

void testErrnoValues() {
  // FD-6: the numbers are normative; the names are an inference.
  expectEq(kPsxEBadF, 9, "FD-6: EBADF is 9");
  expectEq(kPsxENoDev, 0x13, "FD-6: ENODEV is 0x13");
  expectEq(kPsxEInval, 0x16, "FD-6: EINVAL is 0x16");
  expectEq(kPsxEMFile, 0x18, "FD-6: EMFILE is 0x18");
}

// -- FD-8: _get_error -----------------------------------------------------------

void testGetErrorReturnsTheBlocksError() {
  resetTable();

  psxFileTable()[3].flags = 0x1000;
  psxFileTable()[3].error = 0x2A;
  expectEq(psxGetError(3), 0x2A, "FD-8: a live block reports its own error");
  expectEq(psxGetErrno(), 0, "FD-8: and the global is left alone");
}

void testGetErrorAcceptsAnyNonZeroFlags() {
  resetTable();

  // FD-8: the test is `flags == 0`, not `flags & 0x1000`. A block whose mode never
  // contained the open bit still passes.
  psxFileTable()[4].flags = 1;
  psxFileTable()[4].error = 0x7F;
  expectEq(psxGetError(4), 0x7F, "FD-8: no open bit required");
}

void testGetErrorRejects() {
  resetTable();

  // A free but in-range descriptor: psxFileControlBlock resolves it, the flags test is
  // what rejects it.
  expectEq(psxGetError(5), -1, "FD-8: a free block is rejected");
  expectEq(psxGetErrno(), kPsxEBadF, "FD-8: with EBADF");

  resetTable();
  expectEq(psxGetError(kPsxFileCount), -1, "FD-8: out of range is rejected");
  expectEq(psxGetErrno(), kPsxEBadF, "FD-8: also with EBADF");

  resetTable();
  expectEq(psxGetError(-1), -1, "FD-8: negative is rejected");
  expectEq(psxGetErrno(), kPsxEBadF, "FD-8: also with EBADF");
}

void testFailedGetErrorDestroysErrno() {
  resetTable();

  // FD-8a: the reason _get_error is not a pure reader. A caller that meant to inspect
  // the last error with _get_errno loses it by asking the wrong descriptor first.
  psxSetErrno(kPsxEMFile);
  expectEq(psxGetError(2), -1, "FD-8a: the free descriptor is rejected");
  expectEq(psxGetErrno(), kPsxEBadF, "FD-8a: and EMFILE is gone");
}

// -- FILE-2, FILE-3: the device descriptor ---------------------------------------

void testDeviceLayout() {
  expectEq(static_cast<long>(sizeof(PsxDevice)), 0x50, "FILE-2: still 0x50 bytes");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, flags)), 0x04, "FILE-2: flags");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, block_size)), 0x08,
           "FILE-2: block size");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, description)), 0x0C,
           "FILE-2: description");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, open)), 0x14, "FILE-2: open");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, transfer)), 0x18,
           "FILE-2: transfer");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, close)), 0x1C, "FILE-2: close");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, ioctl)), 0x20, "FILE-2: ioctl");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, read)), 0x24, "FILE-2: read");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, write)), 0x28, "FILE-2: write");
  // DEV-3's offsets must not have moved.
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, init)), 0x10, "FILE-2: init");
  expectEq(static_cast<long>(__builtin_offsetof(PsxDevice, deinit)), 0x48,
           "FILE-2: deinit");
}

// -- FILE-4: the resolver --------------------------------------------------------

void testResolverSplitsDeviceUnitAndRest() {
  resetTable();
  PsxDevice* bu = installDevice("bu", 0);

  PsxDevice* got = nullptr;
  int32_t unit = -1;
  const char* rest = psxResolveFileName("bu00:\\FOO", &got, &unit);
  expect(rest != nullptr && std::string_view(rest) == "\\FOO", "FILE-4: the remainder");
  expect(got == bu, "FILE-4: the device");
  expectEq(unit, 0, "FILE-4: the unit");
}

void testResolverParsesTheUnitInHex() {
  resetTable();
  installDevice("bu", 0);

  PsxDevice* got = nullptr;
  int32_t unit = -1;
  // FILE-4a: base 16, not base 10 and not an error.
  psxResolveFileName("bu1f:", &got, &unit);
  expectEq(unit, 31, "FILE-4a: '1f' is 31");

  psxResolveFileName("bu1F:", &got, &unit);
  expectEq(unit, 31, "FILE-4a: upper case too");

  psxResolveFileName("bu10:", &got, &unit);
  expectEq(unit, 16, "FILE-4a: '10' is 16, not 10");
}

void testResolverTakesTheTrailingRun() {
  resetTable();
  installDevice("cdrom", 0);
  installDevice("cd", 0);

  PsxDevice* got = nullptr;
  int32_t unit = -1;

  // The run stops at the first non-hex character, so a name ending in one is safe.
  expect(psxResolveFileName("cdrom:", &got, &unit) != nullptr, "FILE-4b: 'm' stops it");
  expectEq(unit, 0, "FILE-4b: and the unit stays 0");

  // FILE-4b: "cd" is itself three hex digits with a "0" after it, so the run eats the
  // whole name. The device is unreachable by design, not by our approximation.
  expect(psxResolveFileName("cd0:", &got, &unit) == nullptr,
         "FILE-4b: an all-hex name is consumed entirely");
  expectEq(unit, 0xCD0, "FILE-4b: as one unit number");

  // FILE-4e: the reference has no lower bound here and reads off the front of its own
  // buffer. Ours stops at the start, which is where the empty device name comes from.
  expect(psxResolveFileName("cd:", &got, &unit) == nullptr,
         "FILE-4e: bounded, so 'cd' alone is consumed too");
  expectEq(unit, 0xCD, "FILE-4e: and nothing before the buffer is read");
}

void testResolverWithoutColon() {
  resetTable();
  PsxDevice* tty = installDevice("tty", 0);

  PsxDevice* got = nullptr;
  int32_t unit = -1;
  // FILE-4c: the whole string is the device name, and the remainder is the NUL.
  const char* rest = psxResolveFileName("tty", &got, &unit);
  expect(rest != nullptr && *rest == '\0', "FILE-4c: the remainder is empty");
  expect(got == tty, "FILE-4c: and the device still resolves");
  expectEq(unit, 0, "FILE-4c: unit 0");
}

void testResolverSkipsSpacesAndRejectsUnknown() {
  resetTable();
  installDevice("bu", 0);

  PsxDevice* got = nullptr;
  int32_t unit = -1;
  expect(psxResolveFileName("   bu:", &got, &unit) != nullptr, "FILE-4: leading spaces");
  expect(psxResolveFileName("nope:", &got, &unit) == nullptr, "FILE-4: unknown device");
}

// -- FILE-5, FILE-6: open and close ----------------------------------------------

void testOpenFillsTheBlockAndDispatches() {
  resetTable();
  PsxDevice* bu = installDevice("bu", kPsxDeviceBlock, 0x80);

  const int32_t fd = psxOpen("bu0f:\\SAVE", 0x1000);
  expectEq(fd, 0, "FILE-5: the first descriptor");

  PsxFileControlBlock* f = psxFileTable();
  expectEq(static_cast<long>(f->flags), 0x1000, "FILE-5: mode goes in verbatim");
  expectEq(static_cast<long>(f->unit), 15, "FILE-5: the unit, in hex");
  expect(psxDeviceFromAddr(f->device) == bu, "FILE-5: the device");
  expectEq(static_cast<long>(f->device_flags), kPsxDeviceBlock,
           "FD-3a: the device's flags, copied");
  expectEq(f->position, 0, "FILE-5: position zeroed");
  expectEq(f->descriptor, 0, "FILE-5: its own number");

  expectEq(static_cast<long>(g_opCount), 1, "FILE-5: one dispatch");
  expectEq(static_cast<long>(g_ops[0].op), kOpOpen, "FILE-5: through device->open");
  expect(g_ops[0].file == f, "FILE-2a: the control block");
  expect(std::string_view(g_ops[0].name) == "\\SAVE", "FILE-2a: and the name remainder");
}

void testOpenFailures() {
  resetTable();
  installDevice("bu", 0);

  // No such device.
  expectEq(psxOpen("nope:", 1), -1, "FILE-5: unknown device fails");
  expectEq(psxGetErrno(), kPsxENoDev, "FILE-5: with ENODEV");
  expectEq(static_cast<long>(psxFileTable()[0].flags), 0, "FILE-5: and the slot is freed");

  // The device rejects the open.
  resetTable();
  installDevice("bu", 0);
  g_opResult = -1;
  psxFileTable()[0].error = 0x2A;
  expectEq(psxOpen("bu:", 1), -1, "FILE-5: a device refusal fails");
  expectEq(psxGetErrno(), 0x2A, "FILE-5: errno comes from the block");
  expectEq(static_cast<long>(psxFileTable()[0].flags), 0, "FILE-5: and the slot is freed");

  // The table is full. As in testAllocExhaustion, the blocks need a device as well as
  // flags: FD-5a's message reaches write, which syncs every OPEN descriptor (FILE-9).
  resetTable();
  PsxDevice* full = installDevice("bu", 0);
  for (int32_t i = 0; i < kPsxFileCount; ++i) {
    psxFileTable()[i].flags = kPsxFileOpen;
    psxFileTable()[i].device = psxDeviceAddr(full);
  }
  // FILE-5 as corrected by ABORT-3a: no EMFILE, because the allocator never returns.
  expect(testAborts([] { (void)psxOpen("bu:", 1); }),
         "FILE-5, ABORT-3a: a full table aborts rather than reporting EMFILE");
}

void testCloseFreesEvenWhenTheDeviceFails() {
  resetTable();
  installDevice("bu", 0);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);

  resetTestFileOps();
  g_opResult = -1;
  psxFileTable()[fd].error = 0x11;
  expectEq(psxClose(fd), -1, "FILE-6: a failed device close reports -1");
  expectEq(psxGetErrno(), 0x11, "FILE-6: with the block's error");
  // FILE-6a: the whole point.
  expectEq(static_cast<long>(psxFileTable()[fd].flags), 0,
           "FILE-6a: the descriptor is freed anyway");
  expectEq(static_cast<long>(g_ops[0].op), kOpClose, "FILE-6: through device->close");
}

void testCloseSucceeds() {
  resetTable();
  installDevice("bu", 0);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  expectEq(psxClose(fd), fd, "FILE-6: returns the descriptor");
  expectEq(psxClose(fd), -1, "FILE-6: and closing it again is EBADF");
  expectEq(psxGetErrno(), kPsxEBadF, "FILE-6: with EBADF");
}

// -- FILE-7: lseek ---------------------------------------------------------------

void testLseek() {
  resetTable();
  installDevice("bu", 0);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  resetTestFileOps();

  expectEq(psxLseek(fd, 100, 0), 100, "FILE-7: whence 0 sets");
  expectEq(psxLseek(fd, 5, 1), 105, "FILE-7: whence 1 adds");
  // FILE-7a: accepted, and does nothing at all.
  expectEq(psxLseek(fd, 999, 2), 105, "FILE-7a: whence 2 is a no-op");
  expectEq(psxFileTable()[fd].position, 105, "FILE-7a: the position is untouched");

  expectEq(psxLseek(fd, 0, 3), -1, "FILE-7: a fourth value is rejected");
  expectEq(psxGetErrno(), kPsxEInval, "FILE-7: with EINVAL");
  expectEq(psxFileTable()[fd].error, kPsxEInval, "FILE-7: in the block too");

  expectEq(static_cast<long>(g_opCount), 0, "FILE-7: the device is never consulted");
}

// -- FILE-8, FILE-9: read and write ----------------------------------------------

void testDirectPathOwnsEverything() {
  resetTable();
  installDevice("bu", kPsxDeviceDirect | kPsxDeviceBlock, 0x80);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  psxFileTable()[fd].position = 7;
  resetTestFileOps();

  int dummy = 0;
  g_opResult = 42;
  expectEq(psxRead(fd, &dummy, 300), 42, "FILE-8: the device's result");
  expectEq(static_cast<long>(g_ops[g_opCount - 1].op), kOpRead, "FILE-8: through ->read");
  expectEq(g_ops[g_opCount - 1].a2, 300, "FILE-8a: the caller's byte count, unscaled");
  // FILE-8a: none of these is touched, the misaligned position included.
  expectEq(static_cast<long>(psxFileTable()[fd].buffer), 0, "FILE-8a: buffer untouched");
  expectEq(psxFileTable()[fd].length, 0, "FILE-8a: length untouched");
  expectEq(psxFileTable()[fd].position, 7, "FILE-8a: position untouched");

  expectEq(psxWrite(fd, &dummy, 300), 42, "FILE-8: write is the same shape");
  expectEq(static_cast<long>(g_ops[g_opCount - 1].op), kOpWrite, "FILE-8: through ->write");
}

void testBufferedPathScalesLengthIntoBlocks() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock, 0x80);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  resetTestFileOps();

  int dummy = 0;
  g_opResult = 3;
  expectEq(psxRead(fd, &dummy, 0x200), 3, "FILE-8: the device's result");
  expectEq(static_cast<long>(g_ops[g_opCount - 1].op), kOpTransfer,
           "FILE-8: through ->transfer");
  expectEq(g_ops[g_opCount - 1].a1, kPsxDeviceRead, "FILE-8: direction 1 for read");
  // FILE-8b: rewritten in place, in blocks. The caller's byte count is gone.
  expectEq(psxFileTable()[fd].length, 4, "FILE-8b: 0x200 bytes is 4 blocks of 0x80");
  expectEq(psxFileTable()[fd].position, 3, "FILE-8: position advanced by the result");

  // Truncating, so a partial trailing block is dropped.
  psxFileTable()[fd].position = 0;
  psxRead(fd, &dummy, 0x1FF);
  expectEq(psxFileTable()[fd].length, 3, "FILE-8b: a partial block is dropped");

  psxFileTable()[fd].position = 0;
  psxRead(fd, &dummy, 1);
  expectEq(psxFileTable()[fd].length, 0, "FILE-8b: under one block becomes zero");
}

void testBufferedPathOnANonBlockDevice() {
  resetTable();
  installDevice("tty", kPsxDeviceTty);
  const int32_t fd = psxOpen("tty:", kPsxFileOpen);
  resetTestFileOps();

  int dummy = 0;
  g_opResult = 5;
  psxWrite(fd, &dummy, 17);
  expectEq(psxFileTable()[fd].length, 17, "FILE-8: no block scaling without the flag");
  expectEq(g_ops[g_opCount - 1].a1, kPsxDeviceWrite, "FILE-8: direction 2 for write");
}

void testMisalignedPositionSetsNoErrno() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock, 0x80);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  psxFileTable()[fd].position = 1;
  resetTestFileOps();
  psxSetErrno(kPsxEInval);

  int dummy = 0;
  expectEq(psxRead(fd, &dummy, 0x80), -1, "FILE-8: a misaligned position fails");
  // FILE-8d: the path itself writes no errno -- but it does print (FILE-12), and the
  // print is a write to descriptor 1, which is not open in this test's table. So what a
  // caller actually sees is EBADF from the diagnostic's own write, not the EINVAL that
  // was planted. The reference behaves identically; the requirement is about what the
  // rejection writes, not about what survives the call.
  expectEq(psxGetErrno(), kPsxEBadF, "FILE-8d: the diagnostic's write is what moved it");
}

void testReadBroadcastsFirst() {
  resetTable();
  installDevice("bu", 0);
  const int32_t a = psxOpen("bu:", kPsxFileOpen);
  const int32_t b = psxOpen("bu:", kPsxFileOpen);
  // A third block that is in use but without the open bit -- FILE-9a's distinction.
  psxFileTable()[2].flags = 1;
  psxFileTable()[2].device = psxFileTable()[a].device;
  resetTestFileOps();

  int dummy = 0;
  psxRead(a, &dummy, 1);
  // Two syncs -- one per OPEN descriptor, this one included -- then the transfer.
  expectEq(static_cast<long>(g_opCount), 3, "FILE-9: a sync per open descriptor");
  expectEq(static_cast<long>(g_ops[0].op), kOpIoctl, "FILE-9: through device->ioctl");
  expectEq(g_ops[0].a1, kPsxIoctlSync, "FILE-9: command 0x6602");
  expect(g_ops[0].file == &psxFileTable()[a], "FILE-9: the first open descriptor");
  expect(g_ops[1].file == &psxFileTable()[b], "FILE-9: and the OTHER one too");
  // FILE-9a: the block with flags == 1 is in use but not open, so it is skipped.
  expectEq(static_cast<long>(g_ops[2].op), kOpTransfer, "FILE-9a: flags 1 is not open");
}

// -- FILE-10, FILE-11 -------------------------------------------------------------

void testIoctlHandles6601Itself() {
  resetTable();
  installDevice("bu", 0);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  resetTestFileOps();

  expectEq(psxIoctl(fd, kPsxIoctlSetFlag4, 1), 1, "FILE-10: 0x6601 returns 1");
  expectEq(static_cast<long>(psxFileTable()[fd].flags), kPsxFileOpen | 4,
           "FILE-10: and sets bit 4 of the CONTROL BLOCK's flags");
  expectEq(psxIoctl(fd, kPsxIoctlSetFlag4, 0), 1, "FILE-10: 0 clears it");
  expectEq(static_cast<long>(psxFileTable()[fd].flags), kPsxFileOpen, "FILE-10: cleared");
  expectEq(static_cast<long>(g_opCount), 0, "FILE-10: the device never sees 0x6601");
}

void testIoctlReturnValuesDoNotNest() {
  resetTable();
  installDevice("bu", 0);
  const int32_t fd = psxOpen("bu:", kPsxFileOpen);
  resetTestFileOps();

  // FILE-10a: all three are reachable and none of them nests with the others.
  g_opResult = 0;
  expectEq(psxIoctl(fd, 0x1234, 0), 1, "FILE-10a: a device success is 1");
  g_opResult = -1;
  psxFileTable()[fd].error = 0x7;
  expectEq(psxIoctl(fd, 0x1234, 0), 0, "FILE-10a: a device failure is 0, not -1");
  expectEq(psxGetErrno(), 0x7, "FILE-10a: with the block's error");
  expectEq(psxIoctl(kPsxFileCount, 0x1234, 0), -1, "FILE-10a: a bad descriptor is -1");
}

void testIsatty() {
  resetTable();
  installDevice("tty", kPsxDeviceTty);
  installDevice("bu", kPsxDeviceBlock);

  const int32_t tty = psxOpen("tty:", kPsxFileOpen);
  const int32_t bu = psxOpen("bu:", kPsxFileOpen);
  expectEq(psxIsatty(tty), 1, "FILE-11: the tty flag");
  expectEq(psxIsatty(bu), 0, "FILE-11: and a block device is not one");

  // FILE-11a: no flags test. A closed-but-in-range descriptor still reaches its stale
  // device pointer, which is exactly what the reference does.
  psxFileTable()[tty].flags = 0;
  expectEq(psxIsatty(tty), 1, "FILE-11a: a closed descriptor still answers");

  expectEq(psxIsatty(kPsxFileCount), 0, "FILE-11: out of range is 0");
  resetTable();
  expectEq(psxIsatty(0), 0, "FILE-11a: and a never-opened block is 0, not a fault");
}

// -- DAPI-1: the directory API ---------------------------------------------------

void testEachSlotDispatchesThroughItsOwnEntryPoint() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);

  struct Case {
    int32_t (*call)(const char*);
    PsxTargetAddr op;
    const char* what;
  };
  const Case cases[] = {
      {psxDeleteFile, kOpErase, "DAPI-1: B0(45h) -> +0x2C"},
      {psxUndeleteFile, kOpUndelete, "DAPI-1: B0(46h) -> +0x30"},
      {psxFormatDevice, kOpFormat, "DAPI-1: B0(41h) -> +0x3C"},
      {psxFileOp40, kOp40, "DAPI-1: B0(40h) -> +0x40"},
      {psxFileOp4C, kOp4C, "DAPI-1: B0(59h) -> +0x4C"},
  };
  for (const Case& c : cases) {
    resetTestFileOps();
    expectEq(c.call("bu03:NAME"), 1, "DAPI-1a: 0 from the device means success here");
    expectEq(static_cast<long>(g_opCount), 1, c.what);
    expectEq(static_cast<long>(g_ops[0].op), static_cast<long>(c.op), c.what);
    // The remainder of the name, not the whole of it.
    expect(std::strcmp(g_ops[0].name, "NAME") == 0, "DAPI-1a: the resolved remainder");
    expectEq(static_cast<long>(g_ops[0].file->unit), 3, "DAPI-1a: the unit is carried");
    expect(g_ops[0].file->device != 0, "DAPI-1a: and so is the device");
    // DAPI-1a: never a descriptor, and released on every path.
    expectEq(static_cast<long>(g_ops[0].file->flags), 0, "DAPI-1a: not a descriptor");
  }
}

void testTheDirectoryApiInvertsTheResultSense() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);

  g_opResult = 1;
  psxFileTable()[0].error = 0x11;
  expectEq(psxDeleteFile("bu00:NAME"), 0, "DAPI-1a: a device failure is 0");
  expectEq(psxGetErrno(), 0x11, "DAPI-1a: errno comes from the block, on failure only");

  resetTestFileOps();
  psxSetErrno(0);
  psxFileTable()[0].error = 0x11;
  expectEq(psxDeleteFile("bu00:NAME"), 1, "DAPI-1a: and 0 from the device is 1");
  expectEq(psxGetErrno(), 0, "DAPI-1a: success writes no errno");
}

void testAnUnresolvableNameNeverReachesADevice() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);
  expectEq(psxDeleteFile("zz00:NAME"), 0, "DAPI-1a: no device");
  expectEq(psxGetErrno(), kPsxENoDev, "DAPI-1a: ENODEV");
  expectEq(static_cast<long>(g_opCount), 0, "DAPI-1a: nothing dispatched");
  expectEq(static_cast<long>(psxFileTable()[0].flags), 0, "DAPI-1a: the block is released");
}

void testRenamesTwoBlocksAreOneBlock() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);

  expectEq(psxRenameFile("bu00:OLD", "bu01:NEW"), 1, "DAPI-2: same device, so accepted");
  expectEq(static_cast<long>(g_opCount), 1, "DAPI-2: one dispatch, four arguments");
  expectEq(static_cast<long>(g_ops[0].op), static_cast<long>(kOpRename), "DAPI-2: +0x44");
  expect(g_ops[0].file == g_renameSecondFile,
         "DAPI-2: the allocator marks nothing, so both blocks are the same block");
  // Which is why the second pair of stores decides the unit the device sees.
  expectEq(static_cast<long>(g_ops[0].file->unit), 1, "DAPI-2: the NEW name's unit wins");
  expect(std::strcmp(g_ops[0].name, "OLD") == 0, "DAPI-2: the old name is the first");
  expect(std::strcmp(g_renameSecondName, "NEW") == 0, "DAPI-2: and the new one the last");
}

void testRenameAcrossDevicesAndItsOrdering() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);
  installDevice("tty", kPsxDeviceTty);

  expectEq(psxRenameFile("bu00:OLD", "tty00:NEW"), 0, "DAPI-2: two devices");
  expectEq(psxGetErrno(), kPsxEXDev, "DAPI-2: EXDEV");
  expectEq(static_cast<long>(g_opCount), 0, "DAPI-2: nothing dispatched");

  // The device comparison runs before the second name's own result is tested, so an
  // unresolvable second name reports EXDEV rather than ENODEV.
  psxSetErrno(0);
  expectEq(psxRenameFile("bu00:OLD", "zz00:NEW"), 0, "DAPI-2: no such device");
  expectEq(psxGetErrno(), kPsxEXDev, "DAPI-2: EXDEV, not ENODEV");

  psxSetErrno(0);
  expectEq(psxRenameFile("zz00:OLD", "bu00:NEW"), 0, "DAPI-2: the first name still fails");
  expectEq(psxGetErrno(), kPsxENoDev, "DAPI-2: ENODEV for the first");
}

void testTheListingKeepsItsControlBlock() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);
  g_listResult = reinterpret_cast<PsxDirEntry*>(1);  // the device answers successfully

  PsxDirEntry entry{};
  expect(psxFirstFile("bu02:*", &entry) == &entry, "DAPI-3: the device's own value");
  expectEq(static_cast<long>(g_ops[0].op), static_cast<long>(kOpFirstFile), "DAPI-1: +0x34");
  PsxFileControlBlock* listing = g_ops[0].file;
  expectEq(static_cast<long>(listing->unit), 2, "DAPI-3: the unit is carried");

  expect(psxNextFile(&entry) == &entry, "DAPI-3: nextfile answers too");
  expectEq(static_cast<long>(g_ops[1].op), static_cast<long>(kOpNextFile), "DAPI-1: +0x38");
  expect(g_ops[1].file == listing, "DAPI-3: and it is the same block, kept across calls");
}

void testAFailedFirstFileReleasesTheBlockAndKeepsIt() {
  resetTable();
  installDevice("bu", kPsxDeviceBlock);
  g_listResult = reinterpret_cast<PsxDirEntry*>(1);

  PsxDirEntry entry{};
  expect(psxFirstFile("zz00:*", &entry) == nullptr, "DAPI-3b: no device");
  expectEq(psxGetErrno(), kPsxENoDev, "DAPI-3b: ENODEV");
  expectEq(static_cast<long>(g_opCount), 0, "DAPI-3b: nothing dispatched");

  // DAPI-3b: released to the allocator and still recorded as the listing's block, so the
  // next firstfile hands the same block back out without asking for one.
  expect(psxFirstFile("bu00:*", &entry) == &entry, "DAPI-3b: the next one works");
  expect(g_ops[0].file == psxFileTable(), "DAPI-3b: on the block it just released");
}

void testNextFileWithoutAFirstFile() {
  // DAPI-3a: the reference calls whatever address 0x1C holds. A wild jump is undefined
  // behaviour, not an observable result, so this stops instead (HEAP-0). The listing's
  // block is never released, so this holds after a firstfile too -- resetTable clears the
  // block it points at, which is all a caller could do about it either.
  resetTable();
  PsxDirEntry entry{};
  expect(psxNextFile(&entry) == nullptr, "DAPI-3a: null rather than a wild jump");
  expectEq(static_cast<long>(g_opCount), 0, "DAPI-3a: nothing dispatched");
}

}  // namespace

int main() {
  testControlBlockLayout();
  testLookupBounds();
  testLookupDoesNotTestLiveness();
  testTableStride();
  testAllocTakesTheLowestFreeSlot();
  testAllocFreeMeansZero();
  testAllocReturnsTheSlotUninitialised();
  testAllocExhaustion();
  testGetErrnoDoesNotClear();
  testErrnoValues();
  testGetErrorReturnsTheBlocksError();
  testGetErrorAcceptsAnyNonZeroFlags();
  testGetErrorRejects();
  testFailedGetErrorDestroysErrno();

  testDeviceLayout();
  testResolverSplitsDeviceUnitAndRest();
  testResolverParsesTheUnitInHex();
  testResolverTakesTheTrailingRun();
  testResolverWithoutColon();
  testResolverSkipsSpacesAndRejectsUnknown();
  testOpenFillsTheBlockAndDispatches();
  testOpenFailures();
  testCloseFreesEvenWhenTheDeviceFails();
  testCloseSucceeds();
  testLseek();
  testDirectPathOwnsEverything();
  testBufferedPathScalesLengthIntoBlocks();
  testBufferedPathOnANonBlockDevice();
  testMisalignedPositionSetsNoErrno();
  testReadBroadcastsFirst();
  testIoctlHandles6601Itself();
  testIoctlReturnValuesDoNotNest();
  testIsatty();
  testEachSlotDispatchesThroughItsOwnEntryPoint();
  testTheDirectoryApiInvertsTheResultSense();
  testAnUnresolvableNameNeverReachesADevice();
  testRenamesTwoBlocksAreOneBlock();
  testRenameAcrossDevicesAndItsOrdering();
  testNextFileWithoutAFirstFile();
  // DAPI-3: from here on the listing's control block exists and is never released, so
  // these two run last.
  testTheListingKeepsItsControlBlock();
  testAFailedFirstFileReleasesTheBlockAndKeepsIt();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all file descriptor table checks passed\n");
  return 0;
}
