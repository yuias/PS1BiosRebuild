// Tests for docs/spec/48-boot-shell.md.
//
// SHELL-8: the shell's whole content is a decision -- has the drive got a disc, and what
// does an answer that never comes mean -- so the fake drive from CDF-19 is all it needs.
// The one thing these tests cannot reach is the case the group exists for: a loop that
// never exits is not a host test, and PS1e gates it instead.

#include "boot_screen_stub.hpp"
#include "cdrom_fs_stub.hpp"

#include <psx/boot_shell.hpp>
#include <psx/cdrom_fs.hpp>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n", static_cast<int>(what.size()),
                what.data(), actual, expected);
    ++failures;
  }
}

// The shell opens the events itself (SHELL-3), and psxCdFsEventHandle is what the probe
// looks them up through, so every test needs them open first.
void openEvents() { psxCdFsOpenEvents(); }

// -- SHELL-4: the probe's three answers ---------------------------------------------

void testProbeFindsADisc() {
  psxTestCdReset();
  openEvents();
  psxTestCdSetIdAnswer(kPsxTestCdIdDisc);

  expectEq(psxBootShellProbe(), 1, "a drive with a disc probes as present");
  expectEq(psxTestCdIdCount(), 1, "and it takes one GetID to find out");
}

void testProbeFindsNoDisc() {
  psxTestCdReset();
  openEvents();
  psxTestCdSetIdAnswer(kPsxTestCdIdNoDisc);

  expectEq(psxBootShellProbe(), 0, "an INT5 is 'no disc', not a failure");
}

void testSilenceIsNotNoDisc() {
  psxTestCdReset();
  openEvents();
  psxTestCdSetIdAnswer(kPsxTestCdIdSilent);

  // SHELL-6: the distinction the bound exists to draw. A drive that says nothing has
  // said nothing about a disc, and the shell must not read it as an answer.
  expectEq(psxBootShellProbe(), -1, "a drive that never answers is -1, not 0");
}

void testEndlessRefusalIsSilence() {
  psxTestCdReset();
  openEvents();
  psxTestCdSetIdAnswer(kPsxTestCdIdRefuse);

  // A driver that never takes the command has told us nothing about a disc either.
  expectEq(psxBootShellProbe(), -1, "a GetID the driver never accepts is -1");
}

void testARefusalIsRetriedWithinTheAttempt() {
  psxTestCdReset();
  openEvents();
  psxTestCdSetIdAnswers(kPsxTestCdIdRefuse, 5);

  // CDC-4c: the driver refuses while the Init it was given is still completing, so a
  // refusal is the normal answer at this point and not a fault. One probe absorbs it.
  expectEq(psxBootShellProbe(), 1, "the probe offers the command until it is taken");
  expectEq(psxTestCdIdCount(), 6, "five refusals and the sixth offer accepted");
}

// -- SHELL-6: what the loop does with those answers ----------------------------------

void testDiscAlreadyInExitsOnTheFirstAttempt() {
  psxTestCdReset();
  psxTestScreenReset();
  psxTestCdSetIdAnswer(kPsxTestCdIdDisc);

  psxBootShell();

  // SCR-1: the screen is drawn on the way in. A boot that put it after the wait would
  // show nothing at all on the machine the screen exists for -- the one with no disc.
  expectEq(psxTestScreenCount(), 1, "SCR-1: the screen is drawn once, before the wait");

  // The regression constraint runimage.py imposes: a disc that is already there costs
  // one probe, so both existing gates see the trace they saw before.
  expectEq(psxTestCdIdCount(), 1, "a disc already in the drive is found on probe one");
  expectEq(psxTestCdInitCount(), 1, "and the drive is armed exactly once");
  expectEq(psxTestCdOpenEvents(), kPsxCdEventCount,
           "SHELL-3: five events, opened by the shell");
}

void testNoDiscRetriesUntilOneArrives() {
  psxTestCdReset();
  psxTestCdSetIdAnswers(kPsxTestCdIdNoDisc, 3);

  psxBootShell();

  expectEq(psxTestCdIdCount(), 4, "three empty answers, then the disc");
  // An INT5 says the drive is working, so there is nothing to recover from.
  expectEq(psxTestCdInitCount(), 1, "'no disc' does not re-arm the drive");
}

void testSilenceReArmsTheDrive() {
  psxTestCdReset();
  psxTestCdSetIdAnswers(kPsxTestCdIdSilent, 2);

  psxBootShell();

  expectEq(psxTestCdIdCount(), 3, "two silences, then the disc");
  // SHELL-6: silence leaves the driver believing a command is outstanding, and only a
  // fresh Init rewrites the token. Once at the start, once per silence.
  expectEq(psxTestCdInitCount(), 3, "each silence re-arms the drive");
}

void testTheDriveIsArmedOnceWhileItAnswers() {
  psxTestCdReset();
  psxTestCdSetIdAnswers(kPsxTestCdIdRefuse, 3);

  psxBootShell();

  // TAIL-5's lesson, as a test: A0(95h) re-issues Init on every one of its own retries,
  // so a shell that called it until it succeeded would be the shape that does not
  // converge. Refusals are waited out by re-offering the command, not by re-initialising.
  expectEq(psxTestCdInitCount(), 1, "refusals do not re-arm the drive");
  expectEq(psxTestCdIdCount(), 4, "three refusals, then the disc");
}

}  // namespace

int main() {
  testProbeFindsADisc();
  testProbeFindsNoDisc();
  testSilenceIsNotNoDisc();
  testEndlessRefusalIsSilence();
  testARefusalIsRetriedWithinTheAttempt();
  testDiscAlreadyInExitsOnTheFirstAttempt();
  testNoDiscRetriesUntilOneArrives();
  testSilenceReArmsTheDrive();
  testTheDriveIsArmedOnceWhileItAnswers();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("boot shell: all checks passed\n");
  return 0;
}
