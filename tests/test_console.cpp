// Tests for docs/spec/23-console-and-init.md.

#include "console_stub.hpp"
#include "device_stub.hpp"
#include "file_stub.hpp"

#include <psx/console.hpp>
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

void reset() {
  std::memset(psxFileTable(), 0, kPsxFileCount * sizeof(PsxFileControlBlock));
  psxSetErrno(0);
  resetTestDevices();
  resetTestFileOps();
  resetTestConsole();
}

// -- CON-2: the descriptor -------------------------------------------------------

void testDummyDescriptor() {
  reset();
  PsxDevice d{};
  psxFillDummyTtyDescriptor(&d);

  expect(std::string_view(testDeviceText(d.name)) == "tty", "CON-2: registered as \"tty\"");
  expect(std::string_view(testDeviceText(d.description)) == "CONSOLE",
         "CON-2: described as \"CONSOLE\"");
  expectEq(static_cast<long>(d.flags), 0x01, "CON-2: flags 0x01");
  expectEq(d.block_size, 1, "CON-2: block size 1");

  // CON-2a: the bit isatty tests is NOT set. Two devices called "tty" disagree.
  expectEq(static_cast<long>(d.flags & kPsxDeviceTty), 0,
           "CON-2a: not a tty by the flag isatty reads");
  expectEq(static_cast<long>(d.flags & kPsxDeviceBlock), 0, "CON-2: not a block device");
  expectEq(static_cast<long>(d.flags & kPsxDeviceDirect), 0, "CON-2: buffered path");

  // CON-2c: sixteen entries, all the same routine, none null.
  const PsxTargetAddr op = d.init;
  expect(op != 0, "CON-2c: no null entry point");
  expect(testDeviceOp(op) == &psxDummyDeviceOp, "CON-2: and it is the do-nothing one");
  const PsxTargetAddr entries[] = {
      d.init,     d.open,      d.transfer, d.close,  d.ioctl, d.read,
      d.write,    d.erase,     d.undelete, d.firstfile, d.nextfile, d.format,
      d.op40,     d.rename,    d.deinit,   d.op4C};
  for (PsxTargetAddr entry : entries) {
    expect(entry == op, "CON-2c: every entry point is the same routine");
  }
  expectEq(psxDummyDeviceOp(), 0, "CON-2: it returns 0");
}

// -- CON-4, CON-5: the installer -------------------------------------------------

void testInitConsoleOpensStandardDescriptors() {
  reset();
  psxInitConsole(kPsxConsoleDummy);

  expectEq(static_cast<long>(g_addDummyTtyCalls), 1, "CON-4: through A0(99h)");
  expect(psxFindDevice("tty") != nullptr, "CON-4: the console is registered");
  // CON-5a: 0 and 1, and they are a consequence of first fit rather than an assignment.
  expectEq(static_cast<long>(psxFileTable()[0].flags), kPsxStdinMode,
           "CON-5: stdin is descriptor 0, mode 1");
  expectEq(static_cast<long>(psxFileTable()[1].flags), kPsxStdoutMode,
           "CON-5: stdout is descriptor 1, mode 2");
  // CON-5b: "tty00:" is device "tty" and unit 0, by FILE-4a's hexadecimal rule.
  expectEq(static_cast<long>(psxFileTable()[0].unit), 0, "CON-5b: unit 0");
}

void testInitConsoleIsIdempotent() {
  reset();
  psxInitConsole(kPsxConsoleDummy);
  psxInitConsole(kPsxConsoleDummy);

  // CON-4: the RemoveDevice first is what stops the table filling up with consoles.
  int32_t registered = 0;
  for (uint32_t i = 0; i < kPsxDeviceCount; ++i) {
    if (psxDeviceTable()[i].name != 0) {
      ++registered;
    }
  }
  expectEq(registered, 1, "CON-4: still one console");
  // Without C0(12h)'s clear the second run's descriptors would drift -- psxInitConsole
  // alone re-closes 0 and 1, so first fit still returns them.
  expectEq(static_cast<long>(psxFileTable()[0].flags), kPsxStdinMode,
           "CON-4: and stdin is still descriptor 0");
}

void testUnknownSelectorLeavesNothing() {
  reset();
  psxInitConsole(0x7F);

  // CON-4a: no console, no stdin, no stdout, and nothing reports it.
  expectEq(static_cast<long>(g_addDummyTtyCalls), 0, "CON-4a: nothing installed");
  expect(psxFindDevice("tty") == nullptr, "CON-4a: no console");
  expectEq(static_cast<long>(psxFileTable()[0].flags), 0, "CON-4a: no stdin");
  expectEq(static_cast<long>(psxFileTable()[1].flags), 0, "CON-4a: no stdout");

  // SIO-12: the serial selector used to reach the same state and no longer does. Every
  // value above 1 still does -- test_serial.cpp owns the positive case.
  reset();
  psxInitConsole(2);
  expect(psxFindDevice("tty") == nullptr, "CON-4a: still nothing above 1");
}

void testStdinFailureSkipsStdout() {
  reset();
  // CON-5a: the reachable way for the != 0 guard to fire is the device's open failing,
  // which makes psxOpen return -1. Descriptor drift cannot do it -- FILE-6a means the
  // two closes always free slots 0 and 1, so first fit always hands them straight back.
  g_opResult = -1;
  psxInitConsole(kPsxConsoleDummy);

  expectEq(static_cast<long>(psxFileTable()[0].flags), 0, "CON-5a: stdin failed to open");
  expectEq(static_cast<long>(psxFileTable()[1].flags), 0,
           "CON-5a: and stdout was never attempted");
  // One open dispatch, not two -- the guard stopped after the first.
  int32_t opens = 0;
  for (uint32_t i = 0; i < g_opCount && i < kMaxRecordedOps; ++i) {
    if (g_ops[i].name != nullptr) {
      ++opens;
    }
  }
  expectEq(opens, 1, "CON-5a: exactly one open was tried");
}

// -- CON-6: the file system's init -----------------------------------------------

void testInitFileSystemClearsTheTable() {
  reset();
  psxInitFileSystem(kPsxConsoleDummy);
  expectEq(static_cast<long>(psxFileTable()[0].flags), kPsxStdinMode, "CON-6: stdin");

  // CON-6a: NOT about the numbering -- C0(1Bh) closes 0 and 1 itself, so those would
  // come back either way. What the clear disposes of is everything else.
  const int32_t extra = psxOpen("tty00:", kPsxFileOpen);
  expectEq(extra, 2, "CON-6a: a third descriptor, for the clear to remove");
  psxInitFileSystem(kPsxConsoleDummy);
  expectEq(static_cast<long>(psxFileTable()[0].flags), kPsxStdinMode,
           "CON-6a: stdin is descriptor 0 again");
  expectEq(static_cast<long>(psxFileTable()[1].flags), kPsxStdoutMode,
           "CON-6a: and stdout is 1 again");
  expectEq(static_cast<long>(psxFileTable()[2].flags), 0,
           "CON-6a: and the caller's file is gone");

  // The case that actually depends on it: a rejected selector removes the console, and
  // the clear is what stops stdin and stdout outliving it (CON-4a).
  psxInitFileSystem(0x7F);
  expectEq(static_cast<long>(psxFileTable()[0].flags), 0,
           "CON-6a: no stdin survives a rejected selector");
  expectEq(static_cast<long>(psxFileTable()[1].flags), 0, "CON-6a: nor stdout");
}

void testInitFileSystemStoresTheSelector() {
  reset();
  psxInitFileSystem(kPsxConsoleDummy);
  expectEq(psxStoredConsole(), kPsxConsoleDummy, "CON-6b: stored for B0(38h)");
  psxInitFileSystem(0x7F);
  expectEq(psxStoredConsole(), 0x7F, "CON-6b: even an unrecognised one");
}

// -- CON-2a, CON-2b: what the console actually does --------------------------------

void testConsoleBehaviour() {
  reset();
  psxInitFileSystem(kPsxConsoleDummy);

  // CON-2a: the console the boot installs reports FALSE to isatty.
  expectEq(psxIsatty(1), 0, "CON-2a: isatty(stdout) is 0");

  // CON-2b: the stub returns 0, so nothing is written and the position does not move.
  // Note the dispatch is recorded rather than made here (FILE-13), so g_opResult is what
  // stands in for the routine's return value.
  g_opResult = 0;
  expectEq(psxWrite(1, "hello", 5), 0, "CON-2b: zero bytes written");
  expectEq(psxFileTable()[1].position, 0, "CON-2b: and the position does not move");
  // The length still went into the block -- FILE-8's buffered path, no block scaling.
  expectEq(psxFileTable()[1].length, 5, "CON-2b: the length was stored");
}

// -- STD-4, STD-5: what else the init does ----------------------------------------

void testInitFileSystemRegistersBothDriversAndClearsTwoWords() {
  reset();
  psxInitFileSystem(kPsxConsoleDummy);
  // STD-5: the reference's C0(12h) ends with A0(96h) and A0(97h). CON-1 omitted them
  // because neither driver existed; both do now, and CDF-17 was wrong to say nothing
  // calls A0(96h).
  expectEq(g_addCdRomCalls, 1u, "STD-5: the CD-ROM device is registered");
  expectEq(g_addMemCardCalls, 1u, "STD-5: and the memory card");
  // STD-4: the card's find mode goes back to 0 and firstfile's block is released.
  expectEq(g_resetFindModeCalls, 1u, "STD-4: the card's find mode is reset");

  // STD-5a: idempotent for descriptors, not for devices. Each call registers two more.
  psxInitFileSystem(kPsxConsoleDummy);
  expectEq(g_addCdRomCalls, 2u, "STD-5a: a second call registers a second cdrom");
  expectEq(g_addMemCardCalls, 2u, "STD-5a: and a second bu");

  // CON-4a's rejected selector still registers them -- the AddDevice calls are after
  // psxInitConsole, and it is psxInitConsole that gives up early.
  psxInitFileSystem(0x7F);
  expectEq(g_addCdRomCalls, 3u, "STD-5a: even a selector CON-4a rejects");
}

// -- STD-3: exit ------------------------------------------------------------------

void testExitClosesEverythingAndReinstallsTheConsole() {
  reset();
  psxInitFileSystem(kPsxConsoleDummy);
  // Something open that is not one of the two standard descriptors.
  const int32_t fd = psxOpen("tty00:", 3);
  expect(fd >= 2, "a third descriptor opens");

  resetTestConsole();
  psxExit(0x2A);

  // STD-3: sixteen closes by NUMBER, so free blocks are closed too and every block ends
  // up free -- then C0(1Bh) reopens stdin and stdout.
  expectEq(psxFileTable()[fd].flags, 0u, "STD-3: the extra descriptor is gone");
  expectEq(psxFileTable()[0].flags, kPsxStdinMode, "STD-3: stdin comes back");
  expectEq(psxFileTable()[1].flags, kPsxStdoutMode, "STD-3: and stdout");
  // STD-7a: the reference does not come back from A0(3Ah); ours does, so the call is
  // observable and psxExit returns.
  expectEq(g_systemError3ACalls, 1u, "STD-7a: A0(3Ah) is reached");
  expectEq(g_lastExitCode, 0x2A, "STD-3: with the caller's code");
}

}  // namespace

int main() {
  testDummyDescriptor();
  testInitConsoleOpensStandardDescriptors();
  testInitConsoleIsIdempotent();
  testUnknownSelectorLeavesNothing();
  testStdinFailureSkipsStdout();
  testInitFileSystemClearsTheTable();
  testInitFileSystemStoresTheSelector();
  testConsoleBehaviour();
  testInitFileSystemRegistersBothDriversAndClearsTwoWords();
  testExitClosesEverythingAndReinstallsTheConsole();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all console checks passed\n");
  return 0;
}
