// The card lifecycle's target-only calls.
//
// Implements docs/spec/29-card-request-queue.md, CARD-9.
//
// Three things src/lib/card.cpp cannot do portably: touch I_MASK, and raise the two
// critical-section syscalls. B-functions, so kernel-resident -- no PSX_ROM_UNIT.

#include <psx/card.hpp>

#include <psx/hardware.inc>

namespace {

// SELF-2's shape: the same syscalls a game raises, and the same ones psxChangeTh uses.
// $a0 selects the operation; the result is only meaningful for `enter`, which this does
// not read -- CARD-7 does not restore the previous state either.
void criticalSection(int32_t operation) {
  register int32_t a0 __asm__("$4") = operation;
  __asm__ volatile("syscall" : : "r"(a0) : "$2", "memory");
}

}  // namespace

extern "C" {

void psxCardUnmaskVblank() {
  // CARD-7a: bit 0. RCNT-10 splits I_MASK out for exactly this reason -- tests/ cannot
  // reach it, so the write lives where a stub can stand in.
  volatile uint32_t& mask =
      *reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + PSX_IRQ_MASK_OFF);
  mask |= 0x01;
}

void psxCardEnterCriticalSection() { criticalSection(1); }

void psxCardExitCriticalSection() { criticalSection(2); }

}  // extern "C"
