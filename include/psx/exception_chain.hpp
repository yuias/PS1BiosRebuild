#pragma once

// Exception chain registration, C0(02h) and C0(03h).
//
// Implements docs/spec/10-exception-chains.md.
//
// The exception handler walks four chains and calls each node's verifier, then its
// handler if the verifier claimed the exception. These two functions are how nodes get
// into and out of those chains.
//
// Neither function validates anything -- not the priority, not the pointer, not whether
// the node is already linked. That matches the reference; see CHAIN-5.

#include <stdint.h>

extern "C" {

// Node layout is observable: software allocates these itself and the handler walks
// them. Nodes are caller-owned, so their storage must outlive the registration.
struct PsxExcNode {
  PsxExcNode* next;
  void (*handler)(int32_t);
  int32_t (*verifier)();
};

// Pushes node onto the front of the chain, so the most recently registered node is
// consulted first. Fill in handler and verifier before calling: only `next` is written
// here. Always returns 0.
//
// priority is not bounds-checked. A value outside 0..3 writes past the table.
int32_t psxSysEnqIntRP(int32_t priority, PsxExcNode* node);

// Unlinks node from the chain and returns it, or returns nullptr if it was not there.
// The node's own `next` is left alone.
PsxExcNode* psxSysDeqIntRP(int32_t priority, PsxExcNode* node);

// Resolves the chain table out of low memory.
//
// Declared here but defined per-configuration: the target reads *(0x100), while tests/
// supplies its own table. Keeping it in its own translation unit keeps the address
// dependency out of the list logic -- see CHAIN-7.
PsxExcNode** psxExcChainTable();

}  // extern "C"
