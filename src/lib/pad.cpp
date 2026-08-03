// The controller pad.
//
// Implements docs/spec/41-controller-pad.md.
//
// B-functions, so kernel-resident -- no PSX_ROM_UNIT. The port and interrupt registers
// come from CARD-9's shim: it is the same port, so the accessors keep their psxCard…
// names rather than being renamed across three files (PAD-9).

#include <psx/pad.hpp>

#include <psx/card.hpp>
#include <psx/port_node.hpp>
#include <psx/printf.hpp>

namespace {

// PAD-4a: the call is reproduced and the text is ours (docs/clean-room-policy.md).
const char kBanner[] = "pad: two-port controller driver";
const char kTypeSupported[] = "pad: type accepted";
const char kTypeUnsupported[] = "pad: type not supported";
// PAD-7a: one %d, and it is passed the *second* argument. Reproduced deliberately.
const char kTypeUnknown[] = "pad: unknown type (%d)\n";

uint8_t* g_buffer[kPsxPadPorts];
int32_t g_size[kPsxPadPorts];
// PAD-5, PAD-6e: a flag stream rather than a byte stream. Null on an unmodified machine,
// because nothing published can set it.
const uint8_t* g_outgoing[kPsxPadPorts];

// PAD-6, PAD-8: the psxUpdatePad destination, which doubles as the hook that makes the
// poll call it at all.
uint16_t* g_updateDest;

// PAD-7: psxSetupPad's own buffers, sized at the bound psxInitPad's arguments do not
// enforce (PAD-4b).
uint8_t g_setupBuffer[kPsxPadPorts][kPsxPadBufferBytes];

// The reference's countdown between control writes, as CARD-7d's portSettle. Volatile so
// it survives being obviously pointless.
void settle(int32_t n) {
  volatile int32_t count = n;
  while (count != 0) {
    count = count - 1;
  }
}

uint16_t selectBit(int32_t port) { return port != 0 ? 0x2000 : 0; }

// PAD-6a: the transmitter's and receiver's ready bits.
void waitTransmitterReady() {
  while ((psxCardReadPortStatus() & 0x01) == 0) {
  }
}

void waitReceiverReady() {
  while ((psxCardReadPortStatus() & 0x02) == 0) {
  }
}

// PAD-6b: the only bounded wait in the exchange, and the count starts again for each one
// -- a device that acknowledges slowly but consistently is never given up on.
bool waitAcknowledge() {
  for (int32_t polls = 0; polls < kPsxPadAckPolls; polls += 1) {
    if ((psxCardIrqStat() & kPsxCardIrqPort) != 0) {
      return true;
    }
  }
  return false;
}

// PAD-6a: hand the byte over, then arm the port for the device's acknowledge.
void send(uint8_t value, int32_t delay) {
  psxCardWritePortData(value);
  settle(delay);
  // PATCH-8: the control |= 0x0010 strobe lives at the detour site B0(5Bh) + 0x9C8,
  // where a game may replace it with its own SIO handling.
  psxPadControlAck();
  psxCardAcknowledgeIrq(kPsxCardIrqPort);
}

// PAD-6e: what actually goes out during the payload. The buffer's values never travel;
// each byte contributes one bit, and its first byte gates the whole stream.
uint8_t outgoingBit(const uint8_t* out, int32_t index) {
  // PAD-6c: tested before it is dereferenced. The reference loads out[0] one instruction
  // before testing the pointer, so on an unmodified machine -- where nothing published
  // can set it -- every poll reads through address 0. Undefined behaviour, so HEAP-0
  // says do not reproduce it.
  if (out == nullptr || out[0] == 0) {
    return 0;
  }
  return out[1 + index] != 0 ? 1 : 0;
}

// PAD-6f: a failed exchange pulses the connector this call was not using.
void failPoll(uint8_t* buf, int32_t port) {
  buf[0] = 0xFF;
  psxCardWritePortControl(port == 0 ? 0x2002 : 0x0002);
  settle(0x0A);
  psxCardWritePortControl(0);
}

// PAD-6a: one port's exchange, start to finish. buf[0] is the whole result a caller gets.
void pollPort(int32_t port) {
  uint8_t* const buf = g_buffer[port];
  // PAD-4d: psxInitCard(1) enables polling without psxInitPad having recorded a buffer,
  // and the reference would write its result through a null pointer. PAD-6c's split.
  if (buf == nullptr) {
    return;
  }
  const uint8_t* const out = g_outgoing[port];
  const uint16_t select = selectBit(port);

  buf[0] = 0xFF;
  psxCardWritePortControl(static_cast<uint16_t>(select | 0x0002));
  (void)psxCardReadPortData();
  settle(0x28);

  // TXEN | DTR | ACKIEN.
  psxCardWritePortControl(static_cast<uint16_t>(select | 0x1003));
  waitTransmitterReady();
  send(0x01, 0x14);
  waitReceiverReady();
  (void)psxCardReadPortData();
  settle(0x28);

  if (!waitAcknowledge()) {
    failPoll(buf, port);
    return;
  }
  send(0x42, 0x19);
  waitReceiverReady();

  const uint8_t id = psxCardReadPortData();
  buf[1] = id;
  // PAD-6a: the low nibble is the length, and 0 asks for the longest transfer.
  int32_t halves = id & 0x0F;
  if (halves == 0) {
    halves = 0x10;
  }

  if (!waitAcknowledge()) {
    failPoll(buf, port);
    return;
  }
  send(0, 0x14);
  waitReceiverReady();
  if (psxCardReadPortData() != 0x5A) {
    failPoll(buf, port);
    return;
  }

  // PAD-6d: two bytes per iteration, and the two are not the same code.
  int32_t written = 0;
  for (int32_t half = 0; half < halves; half += 1) {
    if (!waitAcknowledge()) {
      failPoll(buf, port);
      return;
    }
    send(outgoingBit(out, written), 0x0A);
    // PAD-6d: the guarded wait. An acknowledge arriving where a byte was expected means
    // the exchange has lost sync, and the whole poll fails.
    while ((psxCardReadPortStatus() & 0x02) == 0) {
      if ((psxCardIrqStat() & kPsxCardIrqPort) != 0) {
        waitReceiverReady();
        (void)psxCardReadPortData();
        failPoll(buf, port);
        return;
      }
    }
    buf[2 + written] = psxCardReadPortData();
    written += 1;

    if (!waitAcknowledge()) {
      failPoll(buf, port);
      return;
    }
    send(outgoingBit(out, written), 0x0A);
    // PAD-6d: and the unguarded one.
    waitReceiverReady();
    buf[2 + written] = psxCardReadPortData();
    written += 1;
  }

  buf[0] = 0;
  psxCardWritePortControl(0);
}

// PAD-8: one port's contribution to the destination word.
uint16_t foldPort(int32_t port) {
  const uint8_t* const buf = g_buffer[port];
  if (buf == nullptr || buf[0] != 0) {
    return 0xFFFF;
  }
  const uint8_t id = buf[1];
  if (id != kPsxPadIdDigital && id != kPsxPadIdAnalogButtons) {
    return 0xFFFF;
  }
  // PAD-8: the device sends the direction byte first, and the conventional halfword puts
  // the directions in the high byte -- so this is not a byte swap.
  uint16_t buttons = static_cast<uint16_t>((buf[2] << 8) | buf[3]);
  if (id != kPsxPadIdAnalogButtons) {
    return buttons;
  }
  // PAD-8b: buttons are active-low, so setting a bit means released and clearing one
  // means pressed. The device's two pressure values become two digital buttons.
  buttons |= kPsxPadAbsentButtons;
  if (buf[5] >= kPsxPadPressure) {
    buttons &= static_cast<uint16_t>(~0x0040);
  }
  if (buf[6] >= kPsxPadPressure) {
    buttons &= static_cast<uint16_t>(~0x0080);
  }
  return buttons;
}

}  // namespace

extern "C" {

// PAD-4c, PAD-4d; named storage because PATCH-7's leaves store to it from assembly.
int32_t psxPadEnabledWord;
// PATCH-5: the pad exception routine's gate.
int32_t psxPadHookArmedWord;
// PATCH-8: where the strobe parks $ra across the detour window -- a game's detour
// enters the window through a jalr, so $ra cannot be trusted across it.
uint32_t psxPadControlRaSlot;

int32_t psxPadEnabled() { return psxPadEnabledWord; }
void psxSetPadEnabled(int32_t value) { psxPadEnabledWord = value; }
uint8_t* psxPadBuffer(int32_t port) { return g_buffer[port]; }
int32_t psxPadBufferSize(int32_t port) { return g_size[port]; }
void* psxPadUpdateDest() { return g_updateDest; }

void psxSetPadOutgoing(int32_t port, const uint8_t* out) { g_outgoing[port] = out; }

// -- PAD-6: the frame's work -----------------------------------------------------------

void psxPadTick() {
  // PAD-6: both ports, unconditionally and in order. There is no "which port changed".
  pollPort(0);
  pollPort(1);
  // PAD-6: called FROM the interrupt. Registering a destination is what turns it on.
  if (g_updateDest != nullptr) {
    (void)psxUpdatePad();
  }
  // PATCH-6: the removable tail -- the final deselect a self-driving game NOPs out.
  psxPadTickTail();
}

// -- PAD-4, PAD-5: InitPad ---------------------------------------------------------------

int32_t psxInitPad(void* buf1, int32_t size1, void* buf2, int32_t size2) {
  // PAD-4a: through the A0 vector, as a "%s\n" applied to a pointer -- which is what a
  // caller intercepting printf observes.
  psxKernelPrintf("%s\n", kBanner);
  g_updateDest = nullptr;
  // PAD-4c: cleared here and set at the end, so a frame interrupt landing in the middle
  // finds the driver disabled and skips the poll.
  psxPadEnabledWord = 0;

  for (int32_t port = 0; port < kPsxPadPorts; port += 1) {
    g_outgoing[port] = nullptr;
  }
  g_buffer[0] = static_cast<uint8_t*>(buf1);
  g_size[0] = size1;
  g_buffer[1] = static_cast<uint8_t*>(buf2);
  g_size[1] = size2;
  // PAD-4b: the only thing either size is ever used for. The poll writes as many bytes as
  // the device asks for and compares against nothing.
  psxVectorBzero(buf1, size1);
  psxVectorBzero(buf2, size2);

  psxPortNodeFill();
  psxPadEnabledWord = 1;
  return 1;
}

// -- PAD-2d: the lifecycle ---------------------------------------------------------------

int32_t psxStartPad() {
  // PAD-2d: the 1 is the whole difference from psxStartCard -- StartPad acknowledges
  // VBLANK on the way in. There is no client flag to set: the pad's gate is psxInitPad's.
  return psxPortNodeStart(1, nullptr);
}

int32_t psxStopPad() {
  psxPortNodeStop(nullptr);
  // PAD-2e: the enable flag is deliberately left set. A later psxStartCard puts the node
  // back and the pads are polled again, by a driver the caller believes it stopped.
  //
  // PAD-2f: the reference writes no return value at all, so a caller sees whatever the
  // exit-critical-section syscall left in $v0. An unset register is not an observable
  // result (CHR-5a), so ours answers 0.
  return 0;
}

// -- PAD-7: the second API ---------------------------------------------------------------

int32_t psxSetupPad(int32_t type, void* dest) {
  if (type == kPsxPadTypeDualCross) {
    psxKernelPrintf("%s\n", kTypeUnsupported);
    return 0;
  }
  if (type != kPsxPadTypeSixButton && type != kPsxPadTypeSixButtonAlt) {
    // PAD-7a: the reference never sets the second printf argument, so the diagnostic for
    // an unrecognised *type* prints the *destination*. Which value is printed is an
    // observable result, so it is reproduced.
    // The cast is ours: the reference's $a1 is a 32-bit word either way, and naming the
    // width keeps the same value printed on a host with 64-bit pointers.
    psxKernelPrintf(kTypeUnknown,
                    static_cast<int32_t>(reinterpret_cast<uintptr_t>(dest)));
    return 0;
  }
  psxKernelPrintf("%s\n", kTypeSupported);

  // PAD-7b: the reference fills both buffers with 0xFF here, and psxInitPad's bzero
  // erases exactly those bytes. Nothing can observe the difference, so HEAP-0 says do not
  // write it.
  psxInitPad(g_setupBuffer[0], kPsxPadBufferBytes, g_setupBuffer[1], kPsxPadBufferBytes);
  // PAD-7: before psxStartPad, so the first frame after the node is registered already
  // has somewhere to write.
  g_updateDest = static_cast<uint16_t*>(dest);
  // PATCH-4: install the exception hook -- games read the lui/addiu pair back to find
  // the routine, so the pair form is contract, and the routine's address must keep
  // bit 15 clear: games reassemble it as (hi << 16) | lo with an unsigned low half,
  // while the CPU sign-extends addiu. checkimage pins that (PATCH-9).
  {
    const uint32_t x = reinterpret_cast<uintptr_t>(
        reinterpret_cast<void*>(&psxPadExceptionRoutine));
    kernelExceptionHookSlot[0] = 0x3C020000 | (x >> 16);         // lui   $v0, %hi(X)
    kernelExceptionHookSlot[1] = 0x24420000 | (x & 0xFFFF);      // addiu $v0, %lo(X)
    kernelExceptionHookSlot[2] = 0x0040F809;                     // jalr  $v0
    kernelExceptionHookSlot[3] = 0;
  }
  psxPadHookArmedWord = 1;
  psxStartPad();
  // PAD-7: nothing reads it and there is no evidence for what it counts.
  return 2;
}

// -- PAD-8: the fold ---------------------------------------------------------------------

int32_t psxUpdatePad() {
  uint16_t* const dest = g_updateDest;
  // PAD-8a: the reference writes here with no test, so a direct call after a bare
  // psxInitPad stores over address 0 -- the exception vector. HEAP-0.
  if (dest == nullptr) {
    return 0;
  }
  // PAD-8: buttons are active-low, so "nothing attached" and "nothing pressed" are the
  // same value and a caller cannot tell them apart. The reference writes 0xFFFFFFFF first
  // and then stores over it; foldPort answers 0xFFFF for every case it would have left
  // alone, so the two agree.
  dest[0] = foldPort(0);
  dest[1] = foldPort(1);
  return static_cast<int32_t>((static_cast<uint32_t>(dest[1]) << 16) | dest[0]);
}

}  // extern "C"
