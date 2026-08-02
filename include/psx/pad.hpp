#pragma once

// The controller pad: B0(12h)-B0(16h).
//
// Implements docs/spec/41-controller-pad.md.
//
// It is not a subsystem of its own. It shares the controller port, chain 2, the frame
// interrupt and one chain node with the memory card -- see psx/port_node.hpp -- so
// stopping either subsystem stops the other (PAD-2e).
//
// Two things catch callers out:
//
//   * The buffer sizes are recorded and never read. A device asking for the longest
//     transfer writes 2 + 32 bytes whatever was passed (PAD-4b).
//   * psxInitCard's argument is this driver's enable flag, so the card's init can turn
//     pad polling on (PAD-4d).

#include <stdint.h>

extern "C" {

// PAD-4b: the most a poll can write -- two result bytes and sixteen half-words.
inline constexpr int32_t kPsxPadBufferBytes = 2 + 32;
inline constexpr int32_t kPsxPadPorts = 2;

// PAD-6b: iterations, per wait rather than per exchange.
inline constexpr int32_t kPsxPadAckPolls = 0x51;

// PAD-8: the two device identifiers psxUpdatePad decodes.
inline constexpr uint8_t kPsxPadIdDigital = 0x41;
inline constexpr uint8_t kPsxPadIdAnalogButtons = 0x23;
// PAD-8b: bits forced released for the analog-button device, and the pressure threshold
// at which each of the two synthesised buttons counts as pressed.
inline constexpr uint16_t kPsxPadAbsentButtons = 0x07C7;
inline constexpr uint8_t kPsxPadPressure = 0x11;

// B0(12h)-B0(16h).
int32_t psxInitPad(void* buf1, int32_t size1, void* buf2, int32_t size2);
int32_t psxStartPad();
int32_t psxStopPad();
int32_t psxSetupPad(int32_t type, void* dest);
int32_t psxUpdatePad();

// PAD-7: the three type constants psxSetupPad dispatches on.
inline constexpr int32_t kPsxPadTypeDualCross = 0x10000001;
inline constexpr int32_t kPsxPadTypeSixButton = 0x20000000;
inline constexpr int32_t kPsxPadTypeSixButtonAlt = 0x20000001;

// PAD-6: both ports, in order, from the shared node's handler.
void psxPadTick();

// PAD-4c, PAD-4d: the enable flag the handler gates the poll on. psxInitPad brackets its
// own body with it and psxInitCard assigns its argument into it.
int32_t psxPadEnabled();
void psxSetPadEnabled(int32_t value);

// PAD-9: bzero is A0(28h) and ROM-resident, and this is kernel code, so the call crosses
// through the A0 vector (src/kernel/pad_shim.cpp). tests/ substitutes a direct forward.
void psxVectorBzero(void* dst, int32_t n);

// The state block, for tests.
uint8_t* psxPadBuffer(int32_t port);
int32_t psxPadBufferSize(int32_t port);
void* psxPadUpdateDest();
// PAD-5: the reference's writer is unpublished, so this is the only way in. The values
// are not transmitted -- each byte contributes one bit (PAD-6e).
void psxSetPadOutgoing(int32_t port, const uint8_t* out);

}  // extern "C"
