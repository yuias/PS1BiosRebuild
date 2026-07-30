#pragma once

// The serial console: A0(98h).
//
// Implements docs/spec/27-serial-console.md.
//
// The first device that does anything. It is an SCN2681 DUART at 0x1F802020 -- the
// Expansion 2 window, not the SIO port at 0x1F801050 -- driven entirely by polling.
//
// Three things catch callers out:
//
//   * It registers as "tty", the same name as the dummy console (CON-2), so installing
//     one removes the other. They disagree about isatty (SIO-3a).
//   * Writing needs mode bit 0x02 and not blocking needs mode bit 0x04, both taken from
//     the mode passed to open. A read without 0x04 spins forever (SIO-7b).
//   * A BREAK on the line silently changes the baud rate (SIO-9b), including in the
//     middle of a write.

#include <psx/console_ring.hpp>
#include <psx/device.hpp>
#include <psx/file.hpp>

#include <stdint.h>

extern "C" {

// SIO-2: two channels.
inline constexpr int32_t kPsxSerialUnits = 2;

// SIO-5c: what open sets, with no way to ask for anything else.
inline constexpr int32_t kPsxSerialDefaultBaud = 9600;

// SIO-2: register offsets within a channel. Several are read/write pairs of different
// registers at the same offset, which is the part's own arrangement.
enum PsxDuartRegister : uint32_t {
  kPsxDuartMode = 0x00,         // MR1 then MR2, selected by kPsxDuartResetModePointer
  kPsxDuartStatus = 0x01,       // read
  kPsxDuartClockSelect = 0x01,  // write
  kPsxDuartCommand = 0x02,      // write
  kPsxDuartHolding = 0x03,      // read: received byte; write: byte to transmit
  // Shared between the channels, at the base. Reached through psxDuartWriteShared.
  kPsxDuartAuxControl = 0x04,
  kPsxDuartInterruptMask = 0x05,
  kPsxDuartOutputConfig = 0x0D,
  kPsxDuartSetOutputBits = 0x0E,
};

enum PsxDuartStatusBit : uint8_t {
  kPsxDuartRxReady = 0x01,
  kPsxDuartTxReady = 0x04,
  kPsxDuartOverrun = 0x10,
  kPsxDuartFraming = 0x40,
  kPsxDuartBreak = 0x80,
};

enum PsxDuartCommandValue : uint8_t {
  kPsxDuartEnable = 0x05,
  kPsxDuartDisable = 0x0A,
  kPsxDuartResetModePointer = 0x10,
  kPsxDuartResetReceiver = 0x20,
  kPsxDuartResetTransmitter = 0x30,
  kPsxDuartResetError = 0x40,
  kPsxDuartResetBreakChange = 0x50,
};

// SIO-4b, SIO-6: baud set 2, 8-N-1, and two stop bits at 110.
inline constexpr uint8_t kPsxDuartBaudSet2 = 0x80;
inline constexpr uint8_t kPsxDuartMode1 = 0x93;
inline constexpr uint8_t kPsxDuartMode2 = 0x07;
inline constexpr uint8_t kPsxDuartMode2Slow = 0x0F;

// SIO-8: the device's own ioctl commands. kPsxIoctlSync (0x6602) is the fourth and is
// already named by FILE-9, because every read and write sends it.
inline constexpr int32_t kPsxSerialIoctlVerbatim = 0x7401;
inline constexpr int32_t kPsxSerialIoctlFlush = 0x7402;
inline constexpr int32_t kPsxSerialIoctlReopen = 0x7403;

// SIO-7b, SIO-7c: bits of the mode passed to open, tested by this device and by nothing
// else. CON-5b stays open -- bit 0x01 is still tested nowhere.
inline constexpr uint32_t kPsxFileWritable = 0x02;
inline constexpr uint32_t kPsxFileNonBlocking = 0x04;

// A0(98h). Registers the serial console under the name "tty".
void psxAddConsoleDevice();

// SIO-3: fills in the descriptor. Split out so tests/ can read it without a device
// table, as CON-2's is.
void psxFillSerialDescriptor(PsxDevice* out);

// The four real entry points. Reached through the descriptor, never by name.
int32_t psxSerialInit();
int32_t psxSerialOpen(PsxFileControlBlock* file, const char* name);
int32_t psxSerialTransfer(PsxFileControlBlock* file, int32_t direction);
int32_t psxSerialIoctl(PsxFileControlBlock* file, int32_t command, int32_t arg);

// SIO-6: baud rate to clock-select code, or -1. SIO-9b: the next rate down.
int32_t psxSerialBaudCode(int32_t baud);
int32_t psxSerialNextBaud(int32_t baud);

// SIO-9, SIO-10: one character each way. Exposed because they are where the hardware
// protocol lives, and a test that drives them directly can reach SIO-9a and SIO-9b
// without going through a descriptor.
int32_t psxSerialReceive(int32_t unit);
void psxSerialTransmit(int32_t c, int32_t unit);

// The driver's state, for tests.
PsxConsoleRing* psxSerialRing(int32_t unit);
int32_t psxSerialBaud(int32_t unit);
// SIO-11: written by init, open and the auto-baud, and read by nothing else anywhere.
int32_t psxSerialOpened();

// -- Per-configuration --------------------------------------------------------------
//
// SIO-13. The DUART itself, and the four C0 calls that cannot be a `jal` from ROM.

// SIO-2a: the write carries the bus delay with it; the read does not.
uint8_t psxDuartRead(int32_t unit, uint32_t reg);
void psxDuartWrite(int32_t unit, uint32_t reg, uint8_t value);
// SIO-6b: the registers that belong to the part rather than to a channel.
void psxDuartWriteShared(uint32_t reg, uint8_t value);
// The counted waits, which are not the bus delay.
void psxDuartSpin(int32_t count);
void psxSerialPostCode(int32_t code);

// SIO-7: a device dereferences the control block's buffer field and walks it, so unlike
// psxBufferAddr this has to survive `+ 1`.
char* psxBufferPointer(PsxTargetAddr buffer);

// C0(15h), C0(16h), C0(17h), C0(19h) from ROM.
void psxRomCdevInput(PsxConsoleRing* ring, int32_t c);
void psxRomCdevScan();
int32_t psxRomCircGetc(PsxConsoleRing* ring);
void psxRomIoAbort(const char* a, const char* b);

// SIO-12: A0(98h) from the kernel, for C0(1Bh). CON-3's counterpart.
void psxVectorAddSerialTty();

}  // extern "C"
