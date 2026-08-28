// The console installer and the file system's init: C0(12h), C0(1Bh).
//
// Implements docs/spec/23-console-and-init.md, CON-4 through CON-6.
//
// C-functions, so kernel-resident -- no PSX_ROM_UNIT. The device itself lives in
// src/boot/tty_device.cpp, which is ROM-resident, and CON-3 is why the two cannot call
// each other directly.

#include <psx/console.hpp>

#include <psx/console_ring.hpp>
#include <psx/file.hpp>
#include <psx/serial.hpp>
#include <psx/stdio.hpp>

namespace {

// CON-6b: read by B0(38h), which is out of scope. One word, written so the eventual
// implementation does not read something never set.
int32_t g_console;

}  // namespace

extern "C" {

// CON-5: stdin then stdout, both on the same device and unit.
//
// ALIAS-3: also C0(13h), which is why it is external. The reference publishes it and
// calls it from C0(12h); this project only ever did the second half.
void psxOpenStandardDescriptors() {
  // Not a courtesy: CON-5a: these are what free the two lowest slots, and FD-5's first
  // fit is what hands them straight back as descriptors 0 and 1. Assigning the numbers
  // directly would be smaller and would not survive a caller that opened a file first.
  psxClose(0);
  psxClose(1);
  // The only guard. If stdin does not land on 0, stdout is never opened at all.
  if (psxOpen("tty00:", kPsxStdinMode) != 0) {
    return;
  }
  psxOpen("tty00:", kPsxStdoutMode);
}

int32_t psxStoredConsole() { return g_console; }

void psxInitConsole(int32_t console) {
  // CHR-2 and RING-7: the column and the flow-control kill switch, both cleared here
  // because both belong to the console being replaced.
  //
  // Before the removal, as the reference has it, and not merely tidier: RemoveDevice
  // calls the outgoing device's deinit, and a deinit that printed would leave the column
  // it advanced behind. Clearing afterwards would erase that.
  psxResetTerminalColumn();
  psxSetIgnoreFlowControl(0);
  // CON-4: before the install, so the call is idempotent. Both consoles register under
  // "tty", so installing one implies deinitialising the other -- which is also what
  // makes them mutually exclusive without a check.
  psxRemoveDevice("tty");

  switch (console) {
    case kPsxConsoleDummy:
      psxVectorAddDummyTty();
      break;
    case kPsxConsoleSerial:
      // SIO-12: the second case, which CON-4a used to fall through because there was
      // nothing to install.
      psxVectorAddSerialTty();
      break;
    default:
      // CON-4a: an unrecognised selector -- now every value above 1 -- leaves no
      // console, no stdin and no stdout, and reports nothing.
      return;
  }

  psxOpenStandardDescriptors();
}

void psxInitFileSystem(int32_t console) {
  g_console = console;
  psxPublishTablePointers();
  // CON-6a: cleared rather than assumed clear, so a second call starts empty. Without
  // it the first call's stdin and stdout keep their slots and CON-5a's numbering drifts.
  //
  // Word by word, not `= PsxFileControlBlock{}` and not psxBzero. The struct assignment
  // makes clang emit a call to memset, which a freestanding build has no libc to supply;
  // psxBzero is an A-function and this is kernel code, which SYS-11 forbids. DEV-7a's
  // answer applies -- for a fixed aligned clear a local loop is exactly equivalent.
  auto* words = reinterpret_cast<uint32_t*>(psxFileTable());
  const uint32_t count = kPsxFileCount * sizeof(PsxFileControlBlock) / sizeof(uint32_t);
  for (uint32_t i = 0; i < count; ++i) {
    words[i] = 0;
  }
  // STD-4: two words the reference clears here and CON-6 did not. Both belong to other
  // groups, and C0(12h) is the only thing that resets either.
  //
  // The find mode goes through a helper rather than calling psxSetCardFindMode. Not
  // SYS-11 -- both are kernel C-functions and a direct call would link -- but CHAIN-7's
  // reason one level up: it would put the whole memory card, and through it the event and
  // chain tables, into the link closure of every test that installs a console.
  psxVectorResetCardFindMode();
  psxResetListingBlock();
  psxInitConsole(console);
  // STD-5: the reference registers both devices here, which corrects CDF-17. CON-1
  // omitted them because neither driver existed; both do now.
  //
  // STD-5a: neither call removes first, so a second C0(12h) adds a second pair. Four
  // calls fill a ten-slot table. Reproduced -- it is DEV-4's consequence, not a new
  // decision.
  psxVectorAddCdRomDevice();
  psxVectorAddMemCardDevice();
}

// STD-3: B0(38h), and A0(06h) through SYS-7's adjuster.
void psxExit(int32_t code) {
  // By NUMBER, not by walking the table, so free blocks are closed too -- psxClose
  // answers EBADF for those and nothing here reads a result.
  for (int32_t fd = 0; fd < kPsxFileCount; ++fd) {
    psxClose(fd);
  }
  // Reinstalled rather than removed, which resets putchar's column and the flow-control
  // switch on the way (C0(1Bh)).
  psxInitConsole(g_console);
  // STD-7a: A0(3Ah)'s table entry is the thunk that calls A0(3Ah), so the reference hangs
  // here. HEAP-9 keeps that slot on the stub, which returns -- so this returns, and so
  // does psxExit.
  psxVectorSystemError3A(code);
}

}  // extern "C"
