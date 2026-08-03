// Host-side substitute for the controller pad's one target-only call (PAD-9).
//
// The port itself is card_stub.cpp's -- it is the same port, and two fakes for one piece
// of hardware would let the two drivers disagree about it in tests in a way they cannot
// on a machine. This is only the bzero crossing.

#include <psx/card.hpp>
#include <psx/pad.hpp>
#include <psx/port_node.hpp>

#include <cstring>

extern "C" void psxVectorBzero(void* dst, int32_t n) {
  // PAD-9: on the target this goes through the A0 vector, so a caller that replaced
  // A0(28h) sees its own routine clear the pad buffers. No boundary here.
  if (n > 0) {
    std::memset(dst, 0, static_cast<size_t>(n));
  }
}

// PATCH-4..8: host substitutes for src/kernel/pad_patch_surface.S. The strobe goes
// through the card fake so the exchange tests still see the control write; the tick
// tail is a no-op because its target-side body is a redundant deselect by design
// (PATCH-6), and the exception routine is never entered on the host.

extern "C" int32_t psxChangeClearPad(int32_t value) {
  const int32_t previous = psxPortPadClearWord;
  psxPortPadClearWord = value;
  return previous;
}

extern "C" void psxPadControlAck() {
  psxCardWritePortControl(static_cast<uint16_t>(psxCardReadPortControl() | 0x0010));
}

extern "C" void psxPadTickTail() {}

extern "C" void psxPadExceptionRoutine() {}

uint32_t kernelExceptionHookSlot[4];
