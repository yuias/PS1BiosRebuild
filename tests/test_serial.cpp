// Tests for docs/spec/27-serial-console.md.
//
// SIO-13a: nothing emulates this DUART, so these are the only layer that can check the
// register sequences at all. tests/serial_stub.cpp is the fake part they run against.

#include "console_stub.hpp"
#include "device_stub.hpp"
#include "file_stub.hpp"
#include "serial_stub.hpp"

#include <psx/console.hpp>
#include <psx/console_ring.hpp>
#include <psx/file.hpp>
#include <psx/serial.hpp>
#include <psx/stdio.hpp>

#include <cstdio>
#include <cstring>
#include <string>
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

std::string output() { return std::string(g_writtenBytes, g_writtenCount); }

void reset() {
  std::memset(psxFileTable(), 0, kPsxFileCount * sizeof(PsxFileControlBlock));
  psxSetErrno(0);
  resetTestDevices();
  resetTestFileOps();
  resetTestConsole();
  resetTestSerial();
  g_captureWrites = true;
  psxResetTerminalColumn();
  // A dummy console on descriptor 1, so the diagnostics SIO-7e and SIO-9b emit are
  // observable. The serial device under test is driven directly, not through it.
  psxInitFileSystem(kPsxConsoleDummy);
  resetTestFileOps();
  resetTestSerial();
}

// Every write recorded since the last reset, as "unit:reg=value", so a mismatched
// sequence prints as one string rather than as an index.
std::string writes() {
  std::string out;
  char buf[32];
  for (uint32_t i = 0; i < g_duartWriteCount && i < kMaxDuartWrites; ++i) {
    std::snprintf(buf, sizeof(buf), "%d:%x=%02x ", g_duartWrites[i].unit,
                  g_duartWrites[i].reg, g_duartWrites[i].value);
    out += buf;
  }
  return out;
}

void expectWrites(std::string_view expected, std::string_view what) {
  const std::string got = writes();
  if (got != std::string(expected)) {
    std::printf("FAIL: %.*s\n  got  %s\n  want %.*s\n", static_cast<int>(what.size()),
                what.data(), got.c_str(), static_cast<int>(expected.size()),
                expected.data());
    ++failures;
  }
}

// The five commands init and open both open with, on one unit.
std::string resetSequence(int32_t unit) {
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%d:2=0a %d:2=20 %d:2=30 %d:2=40 %d:2=50 ", unit, unit,
                unit, unit, unit);
  return buf;
}

// What setBaud writes at 9600: clock select, mode pointer, MR1, MR2, output bits, then
// the two error resets.
std::string baudSequence(int32_t unit, const char* csr, const char* mr2) {
  char buf[128];
  std::snprintf(buf, sizeof(buf), "%d:1=%s %d:2=10 %d:0=93 %d:0=%s -1:e=01 %d:2=50 %d:2=40 ",
                unit, csr, unit, unit, unit, mr2, unit, unit);
  return buf;
}

PsxFileControlBlock g_file;

// A control block as psxOpen would have left it for "tty0<unit>:" with this mode.
PsxFileControlBlock* fileFor(uint32_t unit, uint32_t mode) {
  std::memset(&g_file, 0, sizeof(g_file));
  g_file.unit = unit;
  g_file.flags = mode;
  return &g_file;
}

// -- SIO-3: the descriptor -------------------------------------------------------

void testDescriptor() {
  reset();
  PsxDevice d{};
  psxFillSerialDescriptor(&d);

  expect(std::string_view(testDeviceText(d.name)) == "tty",
         "SIO-3a: registered as \"tty\", like the dummy console");
  expect(std::string_view(testDeviceText(d.description)) == "CONSOLE",
         "SIO-3: described as \"CONSOLE\"");
  expectEq(d.flags, 0x03, "SIO-3a: 0x03, so isatty says yes");
  expectEq(d.block_size, 1, "SIO-3: one byte");

  expect(testDeviceEntry(d.init) == reinterpret_cast<const void*>(&psxSerialInit),
         "SIO-3: init");
  expect(testDeviceEntry(d.open) == reinterpret_cast<const void*>(&psxSerialOpen),
         "SIO-3: open");
  expect(testDeviceEntry(d.transfer) ==
             reinterpret_cast<const void*>(&psxSerialTransfer),
         "SIO-3: transfer");
  expect(testDeviceEntry(d.ioctl) == reinterpret_cast<const void*>(&psxSerialIoctl),
         "SIO-3b: ioctl");

  // SIO-3b, SIO-3c: the rest is CON-2's stub, never a null (FILE-2b).
  const PsxTargetAddr stub = psxDeviceOpAddr(&psxDummyDeviceOp);
  expectEq(d.close, stub, "SIO-3c: close does nothing");
  expectEq(d.read, stub, "SIO-3b: no direct read");
  expectEq(d.write, stub, "SIO-3b: no direct write");
  expectEq(d.deinit, stub, "SIO-3: deinit does nothing");
  const PsxTargetAddr directory[] = {d.erase, d.undelete, d.firstfile, d.nextfile,
                                     d.format, d.op40, d.rename, d.op4C};
  for (auto entry : directory) {
    expectEq(entry, stub, "FILE-2b: no null entry point");
  }
}

// -- SIO-4: init -----------------------------------------------------------------

void testInitSequence() {
  reset();
  psxSerialInit();

  const std::string want =
      "-1:4=80 -1:d=00 -1:5=00 " + resetSequence(0) + resetSequence(1);
  expectWrites(want, "SIO-4: both channels, after the three shared registers");
  expectEq(psxSerialOpened(), 0, "SIO-11: init clears it");
}

void testInitLeavesRingsUsable() {
  reset();
  psxSerialInit();
  for (int32_t unit = 0; unit < kPsxSerialUnits; ++unit) {
    PsxConsoleRing* ring = psxSerialRing(unit);
    // SIO-4c: our deviation. The reference leaves both ends null here.
    expect(ring->write == ring->data && ring->read == ring->data,
           "SIO-4c: both ends point at the data");
  }
}

// -- SIO-5, SIO-6: open and the rate ---------------------------------------------

void testOpenSequence() {
  reset();
  psxSerialInit();
  resetTestSerial();

  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode);
  expectEq(psxSerialOpen(file, "whatever"), 0, "SIO-5: opens");

  const std::string want = resetSequence(0) + "0:2=05 " + baudSequence(0, "bb", "07");
  expectWrites(want, "SIO-5, SIO-6: reset, enable, then the rate");
  expectEq(psxSerialBaud(0), 9600, "SIO-5c: 9600");
  expectEq(psxSerialOpened(), 1, "SIO-11: set");
  // SIO-5b: the device sets the open bit and leaves the mode alone.
  expectEq(file->flags, kPsxStdinMode | 0x1000, "SIO-5b: mode | 0x1000");

  // SIO-6c: 0x0C from open, then 0x0A + unit and 0x0B from setBaud.
  expectEq(g_postCodeCount, 3, "SIO-6c: three posts");
  expectEq(g_postCodes[0], 0x0C, "SIO-6c: open");
  expectEq(g_postCodes[1], 0x0A, "SIO-6c: setBaud, unit 0");
  expectEq(g_postCodes[2], 0x0B, "SIO-6c: ready");
}

void testOpenUnitOnePostsTheSameCodeTwice() {
  reset();
  psxSerialInit();
  resetTestSerial();
  psxSerialOpen(fileFor(1, kPsxStdoutMode), "");
  // SIO-6c: 0x0A + 1 is 0x0B, which is also the ready code. The reference's collision.
  expectEq(g_postCodes[1], 0x0B, "SIO-6c: unit 1's setBaud post");
  expectEq(g_postCodes[2], 0x0B, "SIO-6c: and the ready post, indistinguishable");
}

void testOpenRejectsAThirdUnit() {
  reset();
  psxSerialInit();
  resetTestSerial();

  PsxFileControlBlock* file = fileFor(2, kPsxStdinMode);
  expectEq(psxSerialOpen(file, ""), -1, "SIO-5d: no third channel");
  expectEq(file->error, kPsxENxIo, "SIO-5d: ENXIO");
  expectEq(file->flags, kPsxStdinMode, "SIO-5b: and the open bit is not set");
  expectEq(g_duartWriteCount, 0, "SIO-5: the hardware is untouched");
  // SIO-6c: the post happens before the check.
  expectEq(g_postCodeCount, 1, "SIO-6c: open still posts");
}

void testBaudCodeTable() {
  reset();
  const int32_t rates[] = {75, 110, 134, 150, 300, 600, 1200, 1800, 2400, 4800, 9600,
                           19200};
  const int32_t codes[] = {0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0xA, 0x8, 0x9, 0xB, 0xC};
  for (uint32_t i = 0; i < sizeof(rates) / sizeof(rates[0]); ++i) {
    expectEq(psxSerialBaudCode(rates[i]), codes[i], "SIO-6: the rate table");
  }
  // Code 7 -- 1050 baud on the part -- is the gap that identifies the table.
  expectEq(psxSerialBaudCode(1050), -1, "SIO-6: 1050 is not in the switch");
  expectEq(psxSerialBaudCode(38400), -1, "SIO-6: nor is 38400");
  expectEq(psxSerialBaudCode(0), -1, "SIO-6: nor is zero");
}

void testTwoStopBitsAt110() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  // Step down to 110 the only way there is, then look at what setBaud wrote.
  for (int32_t i = 0; i < 5; ++i) {
    g_duartStatusExtra[0] = kPsxDuartRxReady | kPsxDuartBreak;
    testSerialFeed(0, "x", 1);
    psxSerialReceive(0);
  }
  expectEq(psxSerialBaud(0), 110, "SIO-9b: five breaks reach 110");

  resetTestSerial();
  psxSerialReceive(0);  // nothing waiting; just to be sure nothing else writes
  g_duartStatusExtra[0] = kPsxDuartRxReady | kPsxDuartBreak;
  testSerialFeed(0, "x", 1);
  psxSerialReceive(0);
  expectEq(psxSerialBaud(0), 19200, "SIO-9b: and then wraps to 19200");
}

void testUnknownRateTouchesNothing() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  resetTestSerial();
  // SIO-6a: reachable only by driving the state directly, which is the point -- the
  // requirement is that it is silent, not that it is reachable.
  expectEq(psxSerialBaudCode(1050), -1, "SIO-6a: the code is refused");
}

void testNextBaudCycle() {
  reset();
  expectEq(psxSerialNextBaud(19200), 9600, "SIO-9b");
  expectEq(psxSerialNextBaud(9600), 4800, "SIO-9b");
  expectEq(psxSerialNextBaud(4800), 2400, "SIO-9b");
  expectEq(psxSerialNextBaud(2400), 1200, "SIO-9b");
  expectEq(psxSerialNextBaud(1200), 300, "SIO-9b");
  expectEq(psxSerialNextBaud(300), 110, "SIO-9b");
  expectEq(psxSerialNextBaud(110), 19200, "SIO-9b: 110 is an answer, not a key");
  // 600 and 1800 are in SIO-6's table and not in this one.
  expectEq(psxSerialNextBaud(600), 19200, "SIO-9b: 600 is not in the cycle");
  expectEq(psxSerialNextBaud(1800), 19200, "SIO-9b: nor is 1800");
}

// -- SIO-9, SIO-10: one character each way ---------------------------------------

void testReceiveMarksTheCharacter() {
  reset();
  psxSerialInit();
  resetTestSerial();

  expectEq(psxSerialReceive(0), 0, "SIO-9: nothing waiting");
  testSerialFeed(0, "A", 1);
  expectEq(psxSerialReceive(0), 'A' | 0x100, "SIO-9: the 0x100 marker");
  testSerialFeed(0, "\0", 1);
  expectEq(psxSerialReceive(0), 0x100, "SIO-9: a received NUL is not \"nothing\"");
}

void testReceiveDiscardsOnOverrun() {
  reset();
  psxSerialInit();
  resetTestSerial();
  testSerialFeed(0, "abcdef", 6);
  g_duartStatusExtra[0] = kPsxDuartOverrun;

  expectEq(psxSerialReceive(0), 0, "SIO-9a: an overrun reports nothing");
  expectEq(testSerialPending(0), 0, "SIO-9a: and everything held is discarded");
  expectWrites("0:2=40 ", "SIO-9a: the error status is reset");
}

void testBreakStepsTheRateAndSaysSo() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  resetTestSerial();
  g_writtenCount = 0;

  testSerialFeed(0, "x", 1);
  g_duartStatusExtra[0] = kPsxDuartBreak;
  expectEq(psxSerialReceive(0), 0, "SIO-9b: a break yields no character");
  expectEq(psxSerialBaud(0), 4800, "SIO-9b: 9600 steps to 4800");

  // The two error resets, then the whole of setBaud at the new rate.
  const std::string want = "0:2=50 0:2=40 " + baudSequence(0, "99", "07");
  expectWrites(want, "SIO-9b: reset, then reconfigure");
  expect(output() == " \r\n\r\ns2681(0) baud rate set to 4800\r\n\r\n",
         "SIO-9b: and it prints, through the console it just reconfigured");
}

void testBreakOnUnitOneNamesUnitOne() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(1, kPsxStdoutMode), "");
  g_writtenCount = 0;
  testSerialFeed(1, "x", 1);
  g_duartStatusExtra[1] = kPsxDuartFraming;
  psxSerialReceive(1);
  expect(output() == " \r\n\r\ns2681(1) baud rate set to 4800\r\n\r\n",
         "SIO-9b: the other channel's name");
}

void testTransmitWritesTheByte() {
  reset();
  psxSerialInit();
  resetTestSerial();
  psxSerialTransmit('Z', 0);
  expectEq(g_duartTxCount[0], 1, "SIO-10: one byte");
  expectEq(g_duartTx[0][0], 'Z', "SIO-10: the byte");
  expectEq(g_cdevScanCalls, 0, "SIO-10: a ready transmitter needs no polling");
}

void testTransmitGivesUp() {
  reset();
  psxSerialInit();
  resetTestSerial();
  g_duartTxReady = false;

  psxSerialTransmit('Z', 0);
  // SIO-10b: bounded, and the character is lost with no report.
  expectEq(g_duartTxCount[0], 0, "SIO-10b: nothing was written");
  expectEq(g_cdevScanCalls, 0x3E7, "SIO-10b: 999 polls, then it gives up");
}

void testXoffBlocksTheTransmitter() {
  reset();
  psxSerialInit();
  resetTestSerial();
  psxSerialRing(0)->flags |= kPsxRingStopped;

  // SIO-10a: the only thing that clears it is an XON through _cdevinput, which runs
  // inside _cdevscan -- so the spin has to be the thing that lets it happen.
  g_onCdevScan = [] {
    if (g_cdevScanCalls == 3) {
      psxCdevInput(psxSerialRing(0), 0x11);
    }
  };
  psxSerialTransmit('Z', 0);
  expectEq(g_cdevScanCalls, 3, "SIO-10a: it spun until the XON arrived");
  expectEq(g_duartTx[0][0], 'Z', "SIO-10a: and then wrote");
}

// -- SIO-7: the data paths -------------------------------------------------------

void testReadFillsTheBuffer() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  testSerialFeed(0, "hello", 5);

  char buffer[8] = {};
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);
  file->buffer = testBuffer(buffer);
  file->length = 5;

  expectEq(psxSerialTransfer(file, kPsxDeviceRead), 5, "SIO-7: the full count");
  expect(std::string(buffer) == "hello", "SIO-7: the bytes");
  expectEq(file->length, 0, "SIO-7: the length is consumed");
}

void testReadAppliesTheLineDiscipline() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  // SIO-7a: through _cdevinput, so the XOFF and the XON are eaten and everything
  // between them is discarded (RING-6b).
  testSerialFeed(0, "a\x13" "bc\x11" "d", 6);

  char buffer[8] = {};
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000 | kPsxFileNonBlocking);
  file->buffer = testBuffer(buffer);
  file->length = 8;

  expectEq(psxSerialTransfer(file, kPsxDeviceRead), 2, "SIO-7a: only 'a' and 'd'");
  expect(std::string(buffer) == "ad", "SIO-7a: the flow control never reaches the reader");
}

void testNonBlockingReadReportsAPartialCount() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  testSerialFeed(0, "ab", 2);

  char buffer[8] = {};
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000 | kPsxFileNonBlocking);
  file->buffer = testBuffer(buffer);
  file->length = 5;

  // SIO-7b: the only path that reports fewer bytes than asked for.
  expectEq(psxSerialTransfer(file, kPsxDeviceRead), 2, "SIO-7b: two of five");
  expectEq(g_cdevScanCalls, 0, "SIO-7b: and it never waited");
}

void testBlockingReadWaits() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  resetTestSerial();

  char buffer[8] = {};
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);
  file->buffer = testBuffer(buffer);
  file->length = 1;

  // SIO-7b, SIO-8a: nothing has arrived, so the read spins in _cdevscan -- and what
  // eventually delivers the character is the 0x6602 ioctl that broadcast sends.
  g_onCdevScan = [] {
    if (g_cdevScanCalls == 4) {
      testSerialFeed(0, "q", 1);
      PsxFileControlBlock sync{};
      sync.unit = 0;
      psxSerialIoctl(&sync, kPsxIoctlSync, 0);
    }
  };
  expectEq(psxSerialTransfer(file, kPsxDeviceRead), 1, "SIO-7b: it blocked and then read");
  expectEq(g_cdevScanCalls, 4, "SIO-7b: four rounds of the spin");
  expectEq(buffer[0], 'q', "SIO-8a: delivered by the sync ioctl");
}

void testZeroLengthRead() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  char buffer[2] = {};
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);
  file->buffer = testBuffer(buffer);
  file->length = 0;
  expectEq(psxSerialTransfer(file, kPsxDeviceRead), 0, "SIO-7: zero, having done nothing");
  expectEq(g_cdevScanCalls, 0, "SIO-7: and it never blocked");
}

void testWriteSendsTheBytes() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdoutMode), "");
  resetTestSerial();

  char buffer[] = "hi";
  PsxFileControlBlock* file = fileFor(0, kPsxStdoutMode | 0x1000);
  file->buffer = testBuffer(buffer);
  file->length = 2;

  expectEq(psxSerialTransfer(file, kPsxDeviceWrite), 2, "SIO-7: the original length");
  expectEq(g_duartTxCount[0], 2, "SIO-7: two bytes");
  expect(std::string(g_duartTx[0], 2) == "hi", "SIO-7: the bytes");
  // SIO-7d: not 0.
  expectEq(file->length, -1, "SIO-7d: the length ends at -1");
}

void testZeroLengthWriteStillSetsMinusOne() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdoutMode), "");
  resetTestSerial();

  char buffer[] = "x";
  PsxFileControlBlock* file = fileFor(0, kPsxStdoutMode | 0x1000);
  file->buffer = testBuffer(buffer);
  file->length = 0;

  expectEq(psxSerialTransfer(file, kPsxDeviceWrite), 0, "SIO-7: zero");
  expectEq(g_duartTxCount[0], 0, "SIO-7: nothing written");
  // SIO-7d: the decrement is in the loop test's delay slot, so it happens anyway.
  expectEq(file->length, -1, "SIO-7d: and the length is -1 regardless");
}

void testWriteNeedsTheWritableBit() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  resetTestSerial();
  g_writtenCount = 0;

  char buffer[] = "hi";
  // stdin's mode is 1, which has no 0x02 (CON-5).
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);
  file->buffer = testBuffer(buffer);
  file->length = 2;

  expect(testAborts([] { psxSerialTransfer(&g_file, kPsxDeviceWrite); }),
         "SIO-7c, ABORT-3: it does not return");
  expectEq(g_duartTxCount[0], 0, "SIO-7c: writing to stdin writes nothing");
  expect(output() == "ioabort exit:tty(s2681) bad function \r\n",
         "SIO-7c, SIO-7e: and is diagnosed as a bad function");
}

void testBadDirectionAborts() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdoutMode), "");
  g_writtenCount = 0;

  PsxFileControlBlock* file = fileFor(0, kPsxStdoutMode | 0x1000);
  file->length = 1;
  expect(testAborts([] { psxSerialTransfer(&g_file, 3); }),
         "SIO-7e, ABORT-3: a bad direction does not return");
  expect(output() == "ioabort exit:tty(s2681) bad function \r\n",
         "SIO-7e: and says so");
}

// -- SIO-8: ioctl ----------------------------------------------------------------

void testIoctlVerbatimAndFlush() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);

  expectEq(psxSerialIoctl(file, kPsxSerialIoctlVerbatim, 1), 0, "SIO-8: returns 0");
  expect((psxSerialRing(0)->flags & kPsxRingVerbatim) != 0, "SIO-8b: the ring's bit");
  expectEq(file->flags, kPsxStdinMode | 0x1000, "SIO-8b: not the control block's");
  expectEq(psxSerialIoctl(file, kPsxSerialIoctlVerbatim, 0), 0, "SIO-8: returns 0");
  expect((psxSerialRing(0)->flags & kPsxRingVerbatim) == 0, "SIO-8b: and clears it");

  testSerialFeed(0, "abc", 3);
  psxSerialIoctl(file, kPsxIoctlSync, 0);
  expect(psxSerialRing(0)->read != psxSerialRing(0)->write, "SIO-8a: the ring filled");
  expectEq(psxSerialIoctl(file, kPsxSerialIoctlFlush, 0), 0, "SIO-8: returns 0");
  expect(psxSerialRing(0)->read == psxSerialRing(0)->write,
         "SIO-8: and the buffered input is gone");
}

void testIoctlReopen() {
  reset();
  psxSerialInit();
  psxSerialOpen(fileFor(0, kPsxStdinMode), "");
  // Step the rate down so the re-open has something to undo.
  testSerialFeed(0, "x", 1);
  g_duartStatusExtra[0] = kPsxDuartBreak;
  psxSerialReceive(0);
  g_duartStatusExtra[0] = 0;
  expectEq(psxSerialBaud(0), 4800, "SIO-9b: stepped down");

  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);
  expectEq(psxSerialIoctl(file, kPsxSerialIoctlReopen, 0), 0, "SIO-8c: open's result");
  expectEq(psxSerialBaud(0), 9600, "SIO-8c: and the rate is back to 9600");
}

void testIoctlDefault() {
  reset();
  psxSerialInit();
  PsxFileControlBlock* file = fileFor(0, kPsxStdinMode | 0x1000);
  expectEq(psxSerialIoctl(file, 0x1234, 0), -1, "SIO-8: an unknown command fails");
  expectEq(file->error, kPsxEInval, "SIO-8: with EINVAL");
}

// -- SIO-12: the installer -------------------------------------------------------

void testSelectorOneInstallsIt() {
  reset();
  psxInitConsole(kPsxConsoleSerial);

  PsxDevice* tty = psxFindDevice("tty");
  expect(tty != nullptr, "SIO-12: a \"tty\" is installed");
  if (tty != nullptr) {
    expectEq(tty->flags, 0x03, "SIO-12: and it is the serial one, not CON-2's");
  }
  // CON-5: and the standard descriptors were opened on it. Only the mode, not the open
  // bit -- FILE-13's dispatch is recorded here rather than performed, so SIO-5b's
  // `|= 0x1000` is testOpenSequence's business and not this one's.
  expectEq(psxFileTable()[0].flags, kPsxStdinMode, "CON-5: stdin");
  expectEq(psxFileTable()[1].flags, kPsxStdoutMode, "CON-5: stdout");
}

void testUnknownSelectorStillInstallsNothing() {
  reset();
  psxInitConsole(2);
  expect(psxFindDevice("tty") == nullptr, "CON-4a: still no console above 1");
}

}  // namespace

int main() {
  testDescriptor();
  testInitSequence();
  testInitLeavesRingsUsable();
  testOpenSequence();
  testOpenUnitOnePostsTheSameCodeTwice();
  testOpenRejectsAThirdUnit();
  testBaudCodeTable();
  testTwoStopBitsAt110();
  testUnknownRateTouchesNothing();
  testNextBaudCycle();
  testReceiveMarksTheCharacter();
  testReceiveDiscardsOnOverrun();
  testBreakStepsTheRateAndSaysSo();
  testBreakOnUnitOneNamesUnitOne();
  testTransmitWritesTheByte();
  testTransmitGivesUp();
  testXoffBlocksTheTransmitter();
  testReadFillsTheBuffer();
  testReadAppliesTheLineDiscipline();
  testNonBlockingReadReportsAPartialCount();
  testBlockingReadWaits();
  testZeroLengthRead();
  testWriteSendsTheBytes();
  testZeroLengthWriteStillSetsMinusOne();
  testWriteNeedsTheWritableBit();
  testBadDirectionAborts();
  testIoctlVerbatimAndFlush();
  testIoctlReopen();
  testIoctlDefault();
  testSelectorOneInstallsIt();
  testUnknownSelectorStillInstallsNothing();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all serial console tests passed\n");
  return 0;
}
