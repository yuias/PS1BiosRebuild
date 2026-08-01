// The serial console: A0(98h) and the SCN2681 driver behind it.
//
// Implements docs/spec/27-serial-console.md.
//
// SYS-11a: the whole file is ROM-resident. A0(98h) is an A-function and so is every
// routine its descriptor points at, so all of it has to stay in ROM together -- and
// everything it calls in the relocated kernel goes through a vector (SIO-13).
//
// Every register access here goes through src/boot/serial_rom_shim.cpp. Nothing
// emulates this part, so that accessor is the only place a test can stand: tests/
// substitutes a fake DUART and checks the sequences themselves.

#include <psx/serial.hpp>

#include <psx/console.hpp>
#include <psx/hardware.inc>
#include <psx/printf.hpp>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// SIO-2b: the reference caches each channel's base address here as well. Ours computes
// it in the accessor, which is unobservable and leaves one place to substitute.
PsxConsoleRing g_rings[kPsxSerialUnits];
int32_t g_baud[kPsxSerialUnits];
int32_t g_opened;

void resetRing(PsxConsoleRing* ring) {
  ring->write = ring->data;
  ring->read = ring->data;
}

bool ringEmpty(const PsxConsoleRing* ring) { return ring->read == ring->write; }

// The five commands init and open both start with.
void resetChannel(int32_t unit) {
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartDisable);
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetReceiver);
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetTransmitter);
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetError);
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetBreakChange);
}

// SIO-6.
void setBaud(int32_t unit) {
  const int32_t code = psxSerialBaudCode(g_baud[unit]);
  // SIO-6a: not an error. The rate stands and the hardware is left alone.
  if (code < 0) {
    return;
  }

  // One divisor for both directions -- the receive and transmit halves of the register
  // get the same code.
  psxDuartWrite(unit, kPsxDuartClockSelect, static_cast<uint8_t>(code | (code << 4)));
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetModePointer);
  psxDuartWrite(unit, kPsxDuartMode, kPsxDuartMode1);
  // SIO-6: two stop bits at 110 baud, the teletype exception.
  psxDuartWrite(unit, kPsxDuartMode,
                g_baud[unit] == 110 ? kPsxDuartMode2Slow : kPsxDuartMode2);
  // SIO-6b: the part's register, not the channel's.
  psxDuartWriteShared(kPsxDuartSetOutputBits, 1);
  psxSerialPostCode(PSX_POST_SERIAL_BAUD + unit);

  psxDuartSpin(0x7530);
  // SIO-6d: whatever arrived at the old rate is discarded, not delivered.
  if ((psxDuartRead(unit, kPsxDuartStatus) & kPsxDuartRxReady) != 0) {
    int32_t remaining = 0x3E7;
    do {
      psxDuartSpin(0x12C);
      (void)psxDuartRead(unit, kPsxDuartHolding);
    } while (--remaining > 0 &&
             (psxDuartRead(unit, kPsxDuartStatus) & kPsxDuartRxReady) != 0);
  }
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetBreakChange);
  psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetError);

  resetRing(&g_rings[unit]);
  // SIO-6c: unit 1 has already posted this once, from the line above. The collision is
  // the reference's.
  psxSerialPostCode(PSX_POST_SERIAL_READY);
}

// SIO-7, SIO-8: drain everything the receiver holds into the ring. Through the line
// discipline (SIO-7a), so XON/XOFF applies to input nobody has asked for yet.
void drain(int32_t unit, PsxConsoleRing* ring) {
  int32_t c;
  while ((c = psxSerialReceive(unit)) != 0) {
    psxRomCdevInput(ring, c);
  }
}

}  // namespace

extern "C" {

PsxConsoleRing* psxSerialRing(int32_t unit) { return &g_rings[unit]; }

int32_t psxSerialBaud(int32_t unit) { return g_baud[unit]; }

int32_t psxSerialOpened() { return g_opened; }

// -- SIO-6, SIO-9b: the rate tables ---------------------------------------------------

int32_t psxSerialBaudCode(int32_t baud) {
  switch (baud) {
    case 75: return 0x0;
    case 110: return 0x1;
    case 134: return 0x2;
    case 150: return 0x3;
    case 300: return 0x4;
    case 600: return 0x5;
    case 1200: return 0x6;
    // Code 0x7 is 1050 baud on the part and is the one the reference omits. 1800 sitting
    // at 0xA rather than 0x7 is what identifies this as baud set 2 (SIO-4b).
    case 1800: return 0xA;
    case 2400: return 0x8;
    case 4800: return 0x9;
    case 9600: return 0xB;
    case 19200: return 0xC;
    default: return -1;
  }
}

int32_t psxSerialNextBaud(int32_t baud) {
  // SIO-9b: the reference searches from the second entry and answers with the one
  // before, so 110 is reachable as an answer and not as a key. 600 and 1800 are in
  // psxSerialBaudCode and deliberately not here.
  static constexpr int32_t kCycle[] = {110, 300, 1200, 2400, 4800, 9600, 19200};
  constexpr int32_t kCount = sizeof(kCycle) / sizeof(kCycle[0]);
  for (int32_t i = 1; i < kCount; ++i) {
    if (baud == kCycle[i]) {
      return kCycle[i - 1];
    }
  }
  // Including 110 itself, which is how the cycle wraps.
  return kCycle[kCount - 1];
}

// -- SIO-9, SIO-10: one character each way --------------------------------------------

int32_t psxSerialReceive(int32_t unit) {
  const uint8_t status = psxDuartRead(unit, kPsxDuartStatus);
  if ((status & kPsxDuartRxReady) == 0) {
    return 0;
  }

  if ((status & kPsxDuartOverrun) != 0) {
    // SIO-9a: everything held is thrown away and nothing is reported.
    int32_t remaining = 0x270F;
    while ((psxDuartRead(unit, kPsxDuartStatus) & kPsxDuartRxReady) != 0) {
      psxDuartSpin(0x1E);
      (void)psxDuartRead(unit, kPsxDuartHolding);
      psxDuartSpin(0x1E);
      if (--remaining <= 0) {
        break;
      }
    }
    psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetError);
    return 0;
  }

  if ((status & (kPsxDuartFraming | kPsxDuartBreak)) != 0) {
    // SIO-9b: the terminal-side auto-baud. The rate steps down and the console says so
    // through the console it has just reconfigured.
    psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetBreakChange);
    psxDuartWrite(unit, kPsxDuartCommand, kPsxDuartResetError);
    g_baud[unit] = psxSerialNextBaud(g_baud[unit]);
    g_opened = 1;
    setBaud(unit);
    // A0(3Fh) is ROM-resident, so this one needs no vector (SIO-13).
    psxPrintf(" \n\n%s baud rate set to %d\n\n", unit == 0 ? "s2681(0)" : "s2681(1)",
              g_baud[unit]);
    return 0;
  }

  const uint8_t c = psxDuartRead(unit, kPsxDuartHolding);
  psxDuartSpin(0x1E);
  // SIO-9: the marker, so a received 0x00 is not "nothing waiting". _cdevinput truncates
  // it away (RING-6), so it must not be masked off before the call.
  return c | 0x100;
}

void psxSerialTransmit(int32_t c, int32_t unit) {
  // SIO-10a: no timeout, and deliberately not an empty spin -- _cdevscan is what runs
  // the receiver, and an XON arriving through it is the only thing that clears the bit.
  while ((g_rings[unit].flags & kPsxRingStopped) != 0) {
    psxRomCdevScan();
  }

  int32_t remaining = 0x3E7;
  while (remaining > 0 && (psxDuartRead(unit, kPsxDuartStatus) & kPsxDuartTxReady) == 0) {
    psxRomCdevScan();
    --remaining;
  }
  // SIO-10b: give up and lose the character. This bound is what keeps the driver from
  // hanging on hardware that is not there.
  if (remaining <= 0) {
    return;
  }

  psxDuartSpin(0x1E);
  psxDuartWrite(unit, kPsxDuartHolding, static_cast<uint8_t>(c));
  psxDuartSpin(0x1E);
}

// -- SIO-4, SIO-5: the lifecycle ------------------------------------------------------

int32_t psxSerialInit() {
  psxDuartWriteShared(kPsxDuartAuxControl, kPsxDuartBaudSet2);
  psxDuartWriteShared(kPsxDuartOutputConfig, 0);
  // SIO-4a: masked here and never unmasked. The driver is polled from end to end, which
  // is why this group needs no interrupt node.
  psxDuartWriteShared(kPsxDuartInterruptMask, 0);

  for (int32_t unit = 0; unit < kPsxSerialUnits; ++unit) {
    resetChannel(unit);
  }
  for (auto& ring : g_rings) {
    // SIO-4c: a deviation. The reference leaves both ends null until the first open, so
    // a push before that would store through a null pointer -- over the reset vector on
    // this machine. HEAP-0: undefined behaviour, so it is not reproduced.
    resetRing(&ring);
    for (auto& byte : ring.data) {
      byte = 0;
    }
  }
  g_opened = 0;
  return 0;
}

int32_t psxSerialOpen(PsxFileControlBlock* file, const char* /*name*/) {
  // SIO-5a: the name is not looked at. Only the unit the resolver stored.
  const uint32_t unit = file->unit;
  psxSerialPostCode(PSX_POST_SERIAL_OPEN);
  if (unit >= static_cast<uint32_t>(kPsxSerialUnits)) {
    file->error = kPsxENxIo;
    return -1;
  }

  // SIO-5b: the device sets the open bit, not psxOpen (FILE-5). The rest of the word is
  // the caller's mode, which SIO-7b and SIO-7c then test.
  file->flags |= kPsxFileOpen;
  resetChannel(static_cast<int32_t>(unit));
  psxDuartWrite(static_cast<int32_t>(unit), kPsxDuartCommand, kPsxDuartEnable);
  // SIO-5c: always, and there is no ioctl to ask for anything else.
  g_baud[unit] = kPsxSerialDefaultBaud;
  setBaud(static_cast<int32_t>(unit));
  g_opened = 1;
  return 0;
}

// -- SIO-7: the data paths ------------------------------------------------------------

int32_t psxSerialTransfer(PsxFileControlBlock* file, int32_t direction) {
  const int32_t requested = file->length;
  // SIO-7f: no bounds check, as the reference has none. Only psxSerialOpen produces a
  // control block that reaches here, and it rejects every unit above 1.
  const int32_t unit = static_cast<int32_t>(file->unit);
  PsxConsoleRing* ring = &g_rings[unit];

  if (direction == kPsxDeviceRead) {
    while (file->length != 0) {
      drain(unit, ring);
      // SIO-7b: without the bit, this spins until something arrives. There is no
      // timeout, and _cdevscan polls every open descriptor rather than just this one.
      if ((file->flags & kPsxFileNonBlocking) == 0) {
        while (ringEmpty(ring)) {
          psxRomCdevScan();
        }
      }
      if (ringEmpty(ring)) {
        // The only partial result this device can report.
        return requested - file->length;
      }
      *psxBufferPointer(file->buffer) = static_cast<char>(psxRomCircGetc(ring));
      file->buffer += 1;
      file->length -= 1;
    }
    return requested;
  }

  if (direction == kPsxDeviceWrite) {
    // SIO-7c: without the bit this is not a write at all.
    if ((file->flags & kPsxFileWritable) != 0) {
      int32_t remaining = file->length;
      // SIO-7d: the decrement happens on the way out as well as on every pass, so a
      // completed write leaves this at -1 and a zero-length one sets it to -1 having
      // written nothing. An observable field, so it is reproduced.
      file->length = remaining - 1;
      while (remaining != 0) {
        psxSerialTransmit(*psxBufferPointer(file->buffer), unit);
        file->buffer += 1;
        remaining = file->length;
        file->length = remaining - 1;
      }
      return requested;
    }
  }

  // SIO-7e: anything else, and a write without the bit. The second argument is the
  // direction formatted as a string, which RING-5c's reasoning makes "" here.
  psxRomIoAbort("tty(s2681) bad function", "");
  // The reference returns whatever A0(B2h) left behind, which is unread. Unestablished
  // rather than chosen -- see SIO-7e.
  return 0;
}

// -- SIO-8: ioctl ---------------------------------------------------------------------

int32_t psxSerialIoctl(PsxFileControlBlock* file, int32_t command, int32_t arg) {
  const int32_t unit = static_cast<int32_t>(file->unit);
  PsxConsoleRing* ring = &g_rings[unit];

  switch (command) {
    case kPsxIoctlSync:
      // SIO-8a: "service your hardware". FILE-9 sends this to every open descriptor
      // before every read and write, and this is what it is for.
      drain(unit, ring);
      return 0;
    case kPsxSerialIoctlVerbatim:
      // SIO-8b: the RING's flag word, not the control block's. FILE-11's 0x6601 is a
      // different bit in a different place.
      if (arg != 0) {
        ring->flags |= kPsxRingVerbatim;
      } else {
        ring->flags &= ~kPsxRingVerbatim;
      }
      return 0;
    case kPsxSerialIoctlFlush:
      // Both ends moved, rather than drained: whatever was buffered is gone.
      resetRing(ring);
      return 0;
    case kPsxSerialIoctlReopen:
      // SIO-8c: no close, so the rate returns to 9600 and the ring is reset again.
      return psxSerialOpen(file, nullptr);
    default:
      file->error = kPsxEInval;
      return -1;
  }
}

// -- SIO-1, SIO-3: the slot and the descriptor ----------------------------------------

void psxFillSerialDescriptor(PsxDevice* out) {
  // CON-2's routine, shared. The reference points every unused entry at the same one.
  const PsxTargetAddr stub = psxDeviceOpAddr(&psxDummyDeviceOp);

  out->name = psxDeviceTextAddr("tty");
  // SIO-3a: 0x03, so isatty says yes -- where the dummy console's 0x01 says no. Two
  // devices of the same name that disagree about being one.
  out->flags = kPsxDeviceCharacter | kPsxDeviceTty;
  out->block_size = 1;
  out->description = psxDeviceTextAddr("CONSOLE");

  // Four different signatures (FILE-2a), so these go through psxDeviceEntryAddr rather
  // than the stub's accessor. Only the address is ever used.
  out->init = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxSerialInit));
  out->open = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxSerialOpen));
  out->transfer = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxSerialTransfer));
  out->ioctl = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxSerialIoctl));

  // SIO-3b, SIO-3c: no direct path and no close. FILE-2b: a stub, never a null.
  out->close = stub;
  out->read = stub;
  out->write = stub;
  out->erase = stub;
  out->undelete = stub;
  out->firstfile = stub;
  out->nextfile = stub;
  out->format = stub;
  out->op40 = stub;
  out->rename = stub;
  out->deinit = stub;
  out->op4C = stub;
}

void psxAddConsoleDevice() {
  PsxDevice device;
  psxFillSerialDescriptor(&device);
  // CON-3: through the B0 vector. DEV-4 copies the descriptor, so a local is safe.
  psxRomAddDevice(&device);
}

}  // extern "C"
