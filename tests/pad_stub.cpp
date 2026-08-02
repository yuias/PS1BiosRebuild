// Host-side substitute for the controller pad's one target-only call (PAD-9).
//
// The port itself is card_stub.cpp's -- it is the same port, and two fakes for one piece
// of hardware would let the two drivers disagree about it in tests in a way they cannot
// on a machine. This is only the bzero crossing.

#include <psx/pad.hpp>

#include <cstring>

extern "C" void psxVectorBzero(void* dst, int32_t n) {
  // PAD-9: on the target this goes through the A0 vector, so a caller that replaced
  // A0(28h) sees its own routine clear the pad buffers. No boundary here.
  if (n > 0) {
    std::memset(dst, 0, static_cast<size_t>(n));
  }
}
