// Tests for docs/spec/26-console-ring.md.

#include "console_stub.hpp"
#include "device_stub.hpp"
#include "file_stub.hpp"

#include <psx/console.hpp>
#include <psx/console_ring.hpp>
#include <psx/device.hpp>
#include <psx/file.hpp>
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

// The diagnostics reach printf, which reaches putchar, which reaches write -- so a ring
// test that provokes one needs a console on descriptor 1, exactly as test_printf does.
void reset() {
  std::memset(psxFileTable(), 0, kPsxFileCount * sizeof(PsxFileControlBlock));
  psxSetErrno(0);
  resetTestDevices();
  resetTestFileOps();
  resetTestConsole();
  g_captureWrites = true;
  psxResetTerminalColumn();
  psxInitFileSystem(kPsxConsoleDummy);
  resetTestFileOps();
}

PsxConsoleRing g_ring;

// RING-2a: both ends start at the data, which is what the driver's ioctl 0x7402 does.
// A zeroed ring is NOT a usable one -- the reference's own init leaves both null.
void resetRing(uint32_t flags = 0) {
  std::memset(&g_ring, 0, sizeof(g_ring));
  g_ring.flags = flags;
  g_ring.write = g_ring.data;
  g_ring.read = g_ring.data;
}

int32_t pending() { return static_cast<int32_t>(g_ring.write - g_ring.read); }

// -- RING-4, RING-5: the ring itself ---------------------------------------------

void testRoundTrip() {
  reset();
  resetRing();
  psxCircPutc('a', &g_ring);
  psxCircPutc('b', &g_ring);
  expectEq(psxCircGetc(&g_ring), 'a', "RING-4: first in, first out");
  expectEq(psxCircGetc(&g_ring), 'b', "RING-4: second");
  expect(g_ring.read == g_ring.write, "RING-4: drained back to empty");
  expect(output().empty(), "RING-4: a drained ring diagnoses nothing");
}

void testUnsignedByte() {
  reset();
  resetRing();
  psxCircPutc(0xFF, &g_ring);
  // RING-5b: 255, not -1. getc (CHR-4a) sign-extends and this does not.
  expectEq(psxCircGetc(&g_ring), 255, "RING-5b: 0xFF comes back as 255");
}

void testWrap() {
  reset();
  resetRing();
  // Park both ends one short of the end of the buffer, then push past it.
  g_ring.write = g_ring.data + kPsxConsoleRingBytes - 1;
  g_ring.read = g_ring.write;
  psxCircPutc('x', &g_ring);
  expect(g_ring.write == g_ring.data, "RING-2a: the write end wraps to the data");
  expectEq(g_ring.data[kPsxConsoleRingBytes - 1], 'x',
           "RING-4: the byte lands at the pre-increment pointer");
  expectEq(psxCircGetc(&g_ring), 'x', "RING-5: and reads back across the wrap");
  expect(g_ring.read == g_ring.data, "RING-2a: the read end wraps too");
}

void testCapacityIsOneShort() {
  reset();
  resetRing();
  // RING-2b: 0x100 bytes of buffer, 0xFF characters. The 256th is dropped.
  for (int32_t i = 0; i < kPsxConsoleRingBytes; ++i) {
    psxCircPutc('A' + (i % 26), &g_ring);
  }
  expectEq(pending(), kPsxConsoleRingBytes - 1, "RING-2b: 255 stored, not 256");
  // RING-4a: and the drop is silent -- no return value, no diagnostic.
  expect(output().empty(), "RING-4a: a full ring reports nothing");

  for (int32_t i = 0; i < kPsxConsoleRingBytes - 1; ++i) {
    expectEq(psxCircGetc(&g_ring), 'A' + (i % 26), "RING-2b: in order");
  }
  expect(g_ring.read == g_ring.write, "RING-2b: and exactly 255 came out");
}

void testUnderflowIsFatal() {
  reset();
  resetRing();
  g_ring.data[0] = 'z';  // stale, from a previous owner

  expect(testAborts([] { (void)psxCircGetc(&g_ring); }),
         "RING-5a, ABORT-3a: the underflow does not return");

  // CHR-3b turns the format's '\n' into CRLF, and RING-5c's second argument is "".
  expect(output() == "ioabort exit:_circgetc \r\n",
         "RING-5a: and it says which function");
  // ABORT-3a: the pop the earlier reading expected never happens, so the ring is
  // exactly as it was.
  expectEq(pending(), 0, "RING-5a: the read end did not move");
  expectEq(g_ring.data[0], 'z', "RING-5a: and the stale byte was not consumed");
}

// -- RING-6: the line discipline -------------------------------------------------

void testOrdinaryCharacterIsStored() {
  reset();
  resetRing();
  psxCdevInput(&g_ring, 'q');
  expectEq(pending(), 1, "RING-6: an ordinary character is stored");
  expectEq(psxCircGetc(&g_ring), 'q', "RING-6: unchanged");
}

void testNulSkipsTheDiscipline() {
  reset();
  resetRing();
  psxCdevInput(&g_ring, 0);
  expectEq(pending(), 1, "RING-6: a NUL is stored");
  expectEq(psxCircGetc(&g_ring), 0, "RING-6: as a NUL");
}

void testXoffStopsAndIsNotStored() {
  reset();
  resetRing();
  psxCdevInput(&g_ring, 0x13);
  expect((g_ring.flags & kPsxRingStopped) != 0, "RING-6: XOFF sets the stop bit");
  expectEq(pending(), 0, "RING-6d: and is not stored");

  // RING-6b: everything typed while stopped is lost, not queued.
  psxCdevInput(&g_ring, 'a');
  psxCdevInput(&g_ring, 'b');
  expectEq(pending(), 0, "RING-6b: input is discarded while stopped");

  psxCdevInput(&g_ring, 0x11);
  expect((g_ring.flags & kPsxRingStopped) == 0, "RING-6: XON clears the stop bit");
  expectEq(pending(), 0, "RING-6d: and is not stored either");

  psxCdevInput(&g_ring, 'c');
  expectEq(pending(), 1, "RING-6b: and input resumes");
  expectEq(psxCircGetc(&g_ring), 'c', "RING-6b: with only what came after the XON");
}

void testFlowControlMatchesSevenBits() {
  reset();
  resetRing();
  // RING-6a: 0x93 is 0x13 with the eighth bit set, and stops the console just as well.
  psxCdevInput(&g_ring, 0x93);
  expect((g_ring.flags & kPsxRingStopped) != 0, "RING-6a: 0x93 stops");
  expectEq(pending(), 0, "RING-6a: and is not stored");
  psxCdevInput(&g_ring, 0x91);
  expect((g_ring.flags & kPsxRingStopped) == 0, "RING-6a: 0x91 restarts");
}

void testCtrlCIsStored() {
  reset();
  resetRing();
  // RING-6c: the abort bit is clear, so nothing aborts -- and the character reaches the
  // reader either way, because the test falls through to the store.
  psxCdevInput(&g_ring, 0x03);
  expectEq(pending(), 1, "RING-6c: Ctrl-C is stored");
  expectEq(psxCircGetc(&g_ring), 3, "RING-6c: as itself");

  // RING-6a: the Ctrl-C test is on eight bits, so 0x83 is not it -- but it is also not
  // an XON or an XOFF, so it is stored for the ordinary reason.
  resetRing();
  psxCdevInput(&g_ring, 0x83);
  expectEq(pending(), 1, "RING-6a: 0x83 is an ordinary character");
}

void testVerbatimSkipsEverything() {
  reset();
  resetRing(kPsxRingVerbatim);
  psxCdevInput(&g_ring, 0x13);
  psxCdevInput(&g_ring, 0x11);
  psxCdevInput(&g_ring, 0x03);
  expect((g_ring.flags & kPsxRingStopped) == 0, "RING-3: verbatim never stops");
  expectEq(pending(), 3, "RING-3: all three are stored raw");
  expectEq(psxCircGetc(&g_ring), 0x13, "RING-3: XOFF stored");
  expectEq(psxCircGetc(&g_ring), 0x11, "RING-3: XON stored");
  expectEq(psxCircGetc(&g_ring), 0x03, "RING-3: Ctrl-C stored");
}

// -- RING-7: the flow-control kill switch ----------------------------------------

void testKillSwitchIgnoresXoff() {
  reset();
  resetRing();
  psxSetIgnoreFlowControl(1);
  psxCdevInput(&g_ring, 0x13);
  expect((g_ring.flags & kPsxRingStopped) == 0, "RING-7: the XOFF does not stop");
  // And it is still swallowed -- the branch returns before the store.
  expectEq(pending(), 0, "RING-7: and is still not stored");

  psxCdevInput(&g_ring, 'a');
  expectEq(pending(), 1, "RING-7: ordinary input is unaffected");
  psxSetIgnoreFlowControl(0);
}

void testConsoleInitClearsTheSwitch() {
  reset();
  psxSetIgnoreFlowControl(1);
  psxInitConsole(kPsxConsoleDummy);
  expectEq(psxIgnoreFlowControl(), 0, "RING-7: C0(1Bh) clears the switch");
}

void testFailedLookupClearsTheSwitch() {
  reset();
  psxSetIgnoreFlowControl(1);
  expect(psxFindDevice("nosuchdev") == nullptr, "RING-7: the lookup misses");
  expectEq(psxIgnoreFlowControl(), 0, "RING-7: and the miss clears the switch");
}

// -- RING-8: the diagnostic ------------------------------------------------------

void testIoAbortText() {
  reset();
  expect(testAborts([] { psxIoAbort("out of file descriptors", ""); }),
         "ABORT-3: it does not return");
  expect(output() == "ioabort exit:out of file descriptors \r\n",
         "RING-8: the format and both arguments");
}

void testIoAbortPrintsBeforeItGoes() {
  reset();
  expect(testAborts([] { psxIoAbort("a", "b"); }), "ABORT-3: again");
  // The order matters: a diagnostic emitted after the longjmp would never appear.
  expect(output() == "ioabort exit:a b\r\n", "ABORT-3: the message got out first");
  expectEq(g_ioAborts, 1, "ABORT-2: through A0(B2h), once");
}

// RING-6c's Ctrl-C, from the other side (ABORT-1).
void testCtrlCAbortsWhenTheBitIsSet() {
  reset();
  resetRing(kPsxRingAbortOnCtrlC);
  expect(testAborts([] { psxCdevInput(&g_ring, 0x03); }),
         "RING-3a, ABORT-1: with the bit set, Ctrl-C does not return");
  expectEq(pending(), 0, "ABORT-1: and nothing was stored");
}

}  // namespace

int main() {
  testRoundTrip();
  testUnsignedByte();
  testWrap();
  testCapacityIsOneShort();
  testUnderflowIsFatal();
  testOrdinaryCharacterIsStored();
  testNulSkipsTheDiscipline();
  testXoffStopsAndIsNotStored();
  testFlowControlMatchesSevenBits();
  testCtrlCIsStored();
  testVerbatimSkipsEverything();
  testKillSwitchIgnoresXoff();
  testConsoleInitClearsTheSwitch();
  testFailedLookupClearsTheSwitch();
  testIoAbortText();
  testIoAbortPrintsBeforeItGoes();
  testCtrlCAbortsWhenTheBitIsSet();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all console ring tests passed\n");
  return 0;
}
