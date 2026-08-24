#pragma once

// A fake drive for the CD-ROM's file system: docs/spec/39-cdrom-file-system.md, CDF-19.
//
// The file system reaches the drive through exactly eleven calls and finds out what
// happened through TestEvent, so a host needs no hardware at all -- just something that
// answers a seek, copies sectors out of a byte array, and marks the right event.
//
// The seek/read pair is modelled the way CDC-9 works: issuing a command undelivers every
// spec first, so a wait cannot be satisfied by the previous command's mark.

#include <psx/cdrom_fs.hpp>

#include <stdint.h>

// The image is served a sector at a time. `sectors` is its length in 0x800-byte units;
// a request past the end is answered as an error.
void psxTestCdSetImage(const uint8_t* image, int32_t sectors);

// Bit 0x10 of the status byte, which is the only bit any caller tests.
void psxTestCdSetShellOpen(int32_t open);

// How many times psxRomCdAsyncGetStatus refuses before it accepts. CDF-4's nine.
void psxTestCdSetStatusBusy(int32_t refusals);

enum PsxTestCdFault : int32_t {
  kPsxTestCdNoFault = 0,
  kPsxTestCdRefuseSeek = 1,   // A0(78h) never accepts
  kPsxTestCdSeekError = 2,    // the seek is accepted and answers on the error event
  kPsxTestCdRefuseRead = 3,   // A0(7Eh) never accepts
  kPsxTestCdReadError = 4,    // the read answers on the error event
  kPsxTestCdReadDataEnd = 5,  // the read answers on the data-end event
};

// Faults apply to the next `count` commands and then stop, so a test can make the first
// attempt fail and the retry succeed.
void psxTestCdSetFault(int32_t fault, int32_t count);

// Everything back to nothing, including the file system's own state.
void psxTestCdReset();

// What the last seek decoded to, which is how CDF-5a's BCD round trip is checked.
int32_t psxTestCdLastLba();
int32_t psxTestCdLastCount();
int32_t psxTestCdSeekCount();
int32_t psxTestCdReadCount();

// CDF-3: the diagnostics, which hang in the reference and return here.
int32_t psxTestCdSystemErrors();
int32_t psxTestCdLastSystemError();

// CDF-16: how many events are open, so CDF-18c's "once, not twice" is observable.
int32_t psxTestCdOpenEvents();

// -- SHELL-4: the boot shell's disc probe -------------------------------------------
//
// GetID has three outcomes a drive can produce and the shell distinguishes all three:
// a disc (the done event), no disc (the error event), and silence -- which is what an
// empty drive does on this emulator for the commands that need a platter (63 §6), and
// what the shell's per-attempt bound exists for.
enum PsxTestCdIdAnswer : int32_t {
  kPsxTestCdIdDisc = 0,     // INT2: four ID bytes, done
  kPsxTestCdIdNoDisc = 1,   // INT5: error
  kPsxTestCdIdSilent = 2,   // nothing at all, ever
  kPsxTestCdIdRefuse = 3,   // the driver refuses to issue it
};

// The answer every probe gets, for as long as the test leaves it set.
void psxTestCdSetIdAnswer(int32_t answer);

// The answer the next `count` probes get; every probe after that finds a disc. This is
// how a loop that only exits on a disc can be tested at all.
void psxTestCdSetIdAnswers(int32_t answer, int32_t count);

// How many times GetID has been issued -- SHELL-6's "found on the first attempt".
int32_t psxTestCdIdCount();

// How many times A0(95h) has been called, which is what SHELL-3's arming and SHELL-6's
// recovery are counted by.
int32_t psxTestCdInitCount();
