// Tests for docs/spec/21-file-descriptor-table.md.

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

// FD-9 is why this is a plain memset and not a stub translation unit: the table is an
// ordinary array in portable code, so the test owns it directly.
void resetTable() {
  std::memset(psxFileTable(), 0, kPsxFileCount * sizeof(PsxFileControlBlock));
  psxSetErrno(0);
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

  for (int32_t i = 0; i < kPsxFileCount; ++i) {
    expect(psxAllocFileControlBlock() == psxFileTable() + i, "FD-5: hands out in order");
    psxFileTable()[i].flags = 0x1000;
  }
  // FD-5a: null, and no diagnostic -- the message is deferred until printf exists.
  expect(psxAllocFileControlBlock() == nullptr, "FD-5: a full table gives null");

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

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all file descriptor table checks passed\n");
  return 0;
}
