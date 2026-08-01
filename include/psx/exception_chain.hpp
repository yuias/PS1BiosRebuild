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

#include <psx/hardware.inc>

#include <stdint.h>

extern "C" {

// Node layout is observable: software allocates these itself and the handler walks
// them. Nodes are caller-owned, so their storage must outlive the registration.
struct PsxExcNode {
  PsxExcNode* next;
  void (*handler)(int32_t);
  int32_t (*verifier)();
};

// CHAIN-2a: a chain table entry is EIGHT bytes, not four -- a node pointer and a word
// the reference reserves and never uses. Indexing the table as an array of pointers
// silently walks half a chain per step, which is what src/kernel/exception_entry.S's
// PSX_EXC_CHAIN_STRIDE has always said and what this type now makes impossible to get
// wrong.
struct PsxExcChain {
  PsxExcNode* first;
  PsxExcNode* reserved;
};

static_assert(sizeof(PsxExcChain) == 2 * sizeof(PsxExcNode*),
              "CHAIN-2a: a chain entry is two pointer slots, not one");
// And on the target those two slots have to be the stride the assembly walk uses. A host
// has 64-bit pointers, so this can only be asserted where it means anything.
static_assert(sizeof(PsxExcNode*) != 4 || sizeof(PsxExcChain) == PSX_EXC_CHAIN_STRIDE,
              "CHAIN-2a: the chain table's stride is shared with exception_entry.S");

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
PsxExcChain* psxExcChainTable();

}  // extern "C"
