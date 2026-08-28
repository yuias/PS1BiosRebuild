#pragma once

// The console device and the file system's init: A0(99h), C0(12h), C0(1Bh).
//
// Implements docs/spec/23-console-and-init.md.
//
// The first device. Until this exists every file function dispatches into nothing and
// open() cannot succeed at all.
//
// Three things catch callers out:
//
//   * The dummy console is a "tty" that isatty() DENIES -- its flag word is 0x01 and
//     isatty tests 0x02 (CON-2a).
//   * A write to it reports zero bytes, so a caller that loops until its buffer is
//     written never terminates (CON-2b).
//   * stdin and stdout are descriptors 0 and 1 by consequence, not by assignment. The
//     numbering comes from first fit, and the only guard is one != 0 check (CON-5a).

#include <psx/device.hpp>

#include <stdint.h>

extern "C" {

// CON-4: which console C0(12h) and C0(1Bh) install.
enum PsxConsole : int32_t {
  kPsxConsoleDummy = 0,
  // SIO-12: A0(98h), the SCN2681 at 0x1F802020. Every value above 1 still installs
  // nothing and leaves the machine without standard descriptors (CON-4a).
  kPsxConsoleSerial = 1,
};

// CON-5: the modes stdin and stdout are opened with. Reproduced, not interpreted --
// nothing established tests either bit (CON-5b).
inline constexpr int32_t kPsxStdinMode = 1;
inline constexpr int32_t kPsxStdoutMode = 2;

// A0(99h). Registers the dummy console under the name "tty".
void psxAddDummyTtyDevice();

// C0(1Bh). Removes whatever "tty" is installed, adds the selected console, then opens
// stdin and stdout. An unrecognised selector returns having done neither (CON-4a).
void psxInitConsole(int32_t console);

// C0(12h). Publishes the file and device tables, clears the file table, then installs
// the console. Called from kernelInit (CON-7).
void psxInitFileSystem(int32_t console);

// C0(13h), ALIAS-3. CON-5's stdin/stdout opener, which psxInitConsole above calls on
// every boot -- published in its own right as well, which is what this declaration is
// for. CON-5a: the descriptor numbers are inherited from FD-5's first fit, so calling
// this with a file already open does not produce 0 and 1.
void psxOpenStandardDescriptors();

// The same round trip for an entry point whose signature is not the do-nothing stub's.
// A device's sixteen slots hold four different shapes (FILE-2a), and casting each one
// through `int32_t (*)()` to reach psxDeviceOpAddr is a function-type mismatch the
// compiler is right to warn about. Only the address is ever used: FILE-13's dispatches
// cast back to the real signature before calling.
PsxTargetAddr psxDeviceEntryAddr(const void* entry);

// CON-2: the routine every one of the dummy console's sixteen entry points holds.
// Returns 0 and does nothing. Exported so tests/ can recognise it in the descriptor.
int32_t psxDummyDeviceOp();

// The console selector C0(12h) stored, for the eventual B0(38h) (CON-6b).
int32_t psxStoredConsole();

// CON-2: fills in the dummy console's descriptor. Split out from psxAddDummyTtyDevice so
// the sixteen entry points and the three data words are host-testable on their own.
void psxFillDummyTtyDescriptor(PsxDevice* out);

// -- Per-configuration ------------------------------------------------------------------

// CON-3: AddDevice as reached from ROM. B0(47h) lives in the relocated kernel and
// A0(99h) does not, so this cannot be a direct call -- it goes through the B0 vector, as
// the reference's own thunk at 0xBFC0D9F0 does.
//
// Defined in src/boot/tty_rom_shim.cpp; tests/ substitutes a direct call.
void psxRomAddDevice(const PsxDevice* device);

// The two address round trips the descriptor needs. Casts on the target, a registry in
// tests/ -- the same reasoning as psxDeviceNameText (DEV-7).
PsxTargetAddr psxDeviceTextAddr(const char* text);
PsxTargetAddr psxDeviceOpAddr(int32_t (*op)());

// CON-3 again, in the other direction: psxInitConsole is kernel code and A0(99h) is
// ROM-resident, so it reaches it through the A0 vector. Defined in
// src/kernel/console_shim.cpp.
void psxVectorAddDummyTty();

// STD-5: A0(96h), which C0(12h) calls at the end of the init. A0(97h) already has a
// helper of its own in <psx/card_dir.hpp>.
void psxVectorAddCdRomDevice();

// STD-5: A0(97h). Declared here as well as in <psx/card_dir.hpp> so that installing a
// console does not have to include the memory card's header to reach it.
void psxVectorAddMemCardDevice();

// STD-4: C0(1Ah) with 0. Not a vector crossing; a helper so that installing a console
// does not link the whole memory card in with it.
void psxVectorResetCardFindMode();

// STD-7a: A0(3Ah), which psxExit hands off to. It does not come back in the reference --
// its table entry is the thunk that calls A0(3Ah) -- and does here, because HEAP-9 keeps
// the slot on the unimplemented stub.
void psxVectorSystemError3A(int32_t code);

// B0(38h), and A0(06h) through SYS-7's adjuster. Closes all sixteen descriptors BY
// NUMBER -- free blocks included -- reinstalls the console with the selector C0(12h)
// stored, and hands off to A0(3Ah) (STD-3).
void psxExit(int32_t code);

}  // extern "C"
