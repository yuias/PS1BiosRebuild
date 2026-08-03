#pragma once

// The chain node the controller pad and the memory card share.
//
// Implements docs/spec/41-controller-pad.md, PAD-2.
//
// There is exactly one node. Both InitPad and InitCard fill it, both StartPad and
// StartCard register it on chain 2, and both StopPad and StopCard remove it -- so
// stopping either subsystem stops the other (PAD-2e).
//
// It lives here rather than in either driver because neither owns it: putting it in
// card.cpp would make the card own the pad's gate, and putting it in pad.cpp would make
// the card unusable without the pad.

#include <psx/exception_chain.hpp>

#include <stdint.h>

extern "C" {

// PAD-2c: idempotent, and called by both inits. A node no init has filled would put a
// null verifier on chain 2, which is why StartCard has always needed InitCard first.
void psxPortNodeFill();

// PAD-2, PAD-2b: the node's two halves. The handler runs the pad, then the VBLANK
// acknowledge, then the card, each behind its own flag.
int32_t psxPortNodeVerifier();
void psxPortNodeHandler(int32_t);
PsxExcNode* psxPortNode();

// PAD-2d: the shared body of StartPad/StartCard and StopPad/StopCard. `ack_vblank` is
// the one difference between the two starts -- StartPad acknowledges VBLANK on the way
// in and StartCard does not. Always returns 1.
//
// `client_flag` is set and cleared inside the critical section, where the reference has
// it, so no frame can find the node registered and the client not yet marked. The pad
// passes null: its own gate is psxInitPad's enable flag, which neither call touches
// (PAD-2e).
int32_t psxPortNodeStart(int32_t ack_vblank, int32_t* client_flag);
void psxPortNodeStop(int32_t* client_flag);

// B0(5Bh). SCHED-1c: gates the handler's VBLANK acknowledge, and both starts set it.
// The body is src/kernel/pad_patch_surface.S: the published entry is the anchor games
// measure their kernel patches from (PATCH-1), so it heads that fixed-layout region.
int32_t psxChangeClearPad(int32_t value);
int32_t psxPortPadClearFlag();
// The flag's storage, stored to from the assembly above.
extern int32_t psxPortPadClearWord;

}  // extern "C"
