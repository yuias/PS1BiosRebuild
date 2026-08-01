// Exception chain registration, C0(02h) and C0(03h).
//
// Implements docs/spec/10-exception-chains.md.
//
// Pointer manipulation only. The one address-dependent operation -- resolving the chain
// table out of low memory -- lives in its own translation unit so this file stays
// portable and tests/ can exercise it natively (CHAIN-7).

#include <psx/exception_chain.hpp>

// No PSX_ROM_TEXT here, unlike the rest of src/lib/: these are C-functions and the
// reference keeps them in the relocated kernel rather than in ROM. The default section
// is the kernel image, which is what we want. checkimage asserts the residency.

extern "C" {

int32_t psxSysEnqIntRP(int32_t priority, PsxExcNode* node) {
  PsxExcChain* table = psxExcChainTable();
  // CHAIN-5: priority is not bounds-checked, matching the reference. Clamping would
  // silently move a node to a chain the caller did not ask for.
  node->next = table[priority].first;
  table[priority].first = node;
  // CHAIN-3: front insertion, so the newest registration is consulted first. Appending
  // would reverse the order handlers see events in.
  return 0;
}

PsxExcNode* psxSysDeqIntRP(int32_t priority, PsxExcNode* node) {
  // CHAIN-4a: the algorithm, not the reference's instruction sequence. That sequence
  // contains two unreachable spill-reloads of `prev` from an uninitialised stack word;
  // transcribing them would import a defect that cannot fire there but could here.
  PsxExcNode** prev = &psxExcChainTable()[priority].first;
  for (PsxExcNode* cur = *prev; cur != nullptr; prev = &cur->next, cur = cur->next) {
    if (cur == node) {
      *prev = cur->next;
      // cur->next is deliberately left as it was; re-registering overwrites it.
      return cur;
    }
  }
  return nullptr;
}

}  // extern "C"
