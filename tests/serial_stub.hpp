#pragma once

// Host-side substitutes for the serial console's target-only calls (SIO-13).
//
// The point of this file: nothing emulates an SCN2681 at 0x1F802020, so the register
// sequences in docs/spec/27-serial-console.md cannot be checked by running the image
// (SIO-13a). Here they can. The fake part below records every write in order and answers
// reads from a scripted receive queue, so a test can assert the sequence itself.

#include <psx/serial.hpp>

inline constexpr uint32_t kMaxDuartWrites = 128;
inline constexpr uint32_t kMaxDuartBytes = 256;

// One recorded register write. `unit` is -1 for psxDuartWriteShared, which addresses the
// part rather than a channel (SIO-6b).
struct DuartWrite {
  int32_t unit;
  uint32_t reg;
  uint8_t value;
};

extern DuartWrite g_duartWrites[kMaxDuartWrites];
extern uint32_t g_duartWriteCount;

// What reached the transmit holding register, in order, per unit.
extern char g_duartTx[kPsxSerialUnits][kMaxDuartBytes];
extern uint32_t g_duartTxCount[kPsxSerialUnits];

// Bits ORed into every status read, so a test can raise an overrun or a break.
extern uint8_t g_duartStatusExtra[kPsxSerialUnits];

// Whether the transmitter reports ready. Clearing it drives SIO-10b's give-up path.
extern bool g_duartTxReady;

// Counted waits (SIO-2a) and POST codes (SIO-6c), in order.
extern uint32_t g_duartSpins;
extern int32_t g_postCodes[kMaxDuartWrites];
extern uint32_t g_postCodeCount;

// How many times the driver reached _cdevscan. SIO-10a and SIO-7b both spin on it, so a
// test that wants those paths to terminate has to make something change; this is how it
// checks that it spun at all.
extern uint32_t g_cdevScanCalls;
// Called on every _cdevscan, so a test can end a spin. Null by default.
extern void (*g_onCdevScan)();

// Queue characters for the driver to receive on this unit.
void testSerialFeed(int32_t unit, const char* bytes, uint32_t count);
uint32_t testSerialPending(int32_t unit);

// The recorded writes to one unit, as a string of "reg=value" -- not used by the tests,
// but the first thing to print when one fails.
void resetTestSerial();
