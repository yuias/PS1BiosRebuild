// The boot shell slot: the wait for a disc.
//
// Implements docs/spec/48-boot-shell.md, from docs/analysis/63-shell-disc-probe.md.
//
// SYS-11a: ROM-resident. psxBootTail calls it and it calls the drive's own ROM-resident
// entry points, so the whole group is on one side of the region boundary.
//
// The reference's shell is a 416 KiB program with a menu, a memory card manager and a CD
// player. None of that is here (SHELL-2). What is here is the one thing the rest of the
// boot depends on: without it TAIL-5's CdInit runs against an empty drive and hangs in a
// wait that is unbounded on purpose (63 §1).

#include <psx/boot_shell.hpp>

#include <psx/boot_screen.hpp>
#include <psx/cdrom_cmd.hpp>
#include <psx/cdrom_fs.hpp>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// SHELL-4: four ID bytes on INT2, four error bytes on INT5. Neither is read -- the
// probe's answer is which event arrived, not what it carried. They exist because the
// driver stores through both pointers unconditionally, and a null one would be the
// caller's undefined behaviour (CDC-15).
uint8_t g_id[4];
uint8_t g_idError[4];

// SHELL-6: the two bounds on ONE attempt -- offering the command until the driver takes
// it, and then waiting for the answer. Both are the tail's own figure (TAIL-5's
// kCdInitPollLimit). Nothing bounds the loop around them.
constexpr int32_t kIssueTries = 1 << 20;
constexpr int32_t kAnswerPolls = 1 << 20;

// SHELL-3, and TAIL-5's lesson: ONE Init, discarded. A0(95h) polls for its own
// completion and re-issues Init on every retry, so looping until it reports success is
// the shape that does not converge from a cold drive (docs/emulator-harness.md §5a-ii).
// CDC-4c's rule is what proves the Init landed instead -- the first command the driver
// ACCEPTS -- and here that command is the probe's own GetID.
//
// Through the vector rather than by a direct call: A0(95h) is the driver's published
// entry point, and it is the seam tests/ substitutes.
void armDrive() { (void)psxRomCdInitDriver(); }

}  // namespace

extern "C" {

int32_t psxBootShellProbe() {
  // CDF-5's shape: the driver refuses while it is busy, and while the Init is still
  // completing that is the normal answer rather than a fault. Offering until it takes
  // the command is how the driver reports that it is ready.
  int32_t tries = kIssueTries;
  while (psxRomCdAsyncGetId(g_id, g_idError) != 1) {
    if (--tries <= 0) {
      return -1;
    }
  }
  for (int32_t poll = 0; poll < kAnswerPolls; ++poll) {
    if (psxRomCdFsTestEvent(psxCdFsEventHandle(kPsxCdEventDone)) == 1) {
      return 1;
    }
    if (psxRomCdFsTestEvent(psxCdFsEventHandle(kPsxCdEventError)) == 1) {
      return 0;
    }
  }
  return -1;
}

void psxBootShell() {
  // SCR-1: before the wait, and it is the whole reason the screen exists -- a machine
  // holding at POST 7 with a blank display cannot be told from one that has died.
  psxBootScreen();

  // SHELL-3: the file system's events and chain nodes, opened here rather than in the
  // tail so that the five descriptors are opened once. The unpaired ExitCriticalSection
  // inside this call is what turns interrupts on, so it now happens at POST 7 instead of
  // POST 8 -- still before anything needs it.
  psxCdFsOpenEvents();
  armDrive();

  for (;;) {
    const int32_t answer = psxBootShellProbe();
    if (answer > 0) {
      return;
    }
    if (answer < 0) {
      // SHELL-6: the drive said nothing at all -- it neither took the command nor
      // answered one it took. That is no evidence about a disc, and it leaves the driver
      // believing something is outstanding, so the only way on is a fresh Init:
      // psxCdInitDriver rewrites the token whatever it held.
      armDrive();
    }
  }
}

}  // extern "C"
