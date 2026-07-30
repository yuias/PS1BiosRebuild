// The default interrupt node and its register access.
//
// Implements docs/spec/19-default-interrupts.md, DEFI-1, DEFI-2, DEFI-4 and DEFI-8.
//
// Separated from the decision logic in src/lib/defint.cpp because this reads I_STAT and
// I_MASK, which tests/ cannot reach. These are C-functions, so they belong in the
// relocated kernel -- no PSX_ROM_UNIT.

#include <psx/defint.hpp>
#include <psx/event.hpp>
#include <psx/exception_chain.hpp>

#include <psx/hardware.inc>

namespace {

volatile uint32_t* interruptRegister(uint32_t offset) {
  return reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + offset);
}

// DEFI-2: verifier only, like the syscall node. The chain walk skips a null handler.
PsxExcNode g_node;

int32_t verify() {
  // DEFI-4: no early exit. One exception with three sources pending delivers three
  // events, which is the opposite of the timer nodes' one-source-per-exception.
  for (uint32_t order = 0; order < kPsxDefIntSourceCount; ++order) {
    if (psxDefIntPending(order, *interruptRegister(PSX_IRQ_STAT_OFF),
                         *interruptRegister(PSX_IRQ_MASK_OFF))) {
      psxDeliverEvent(psxDefIntEventClass(order), kPsxDefIntEventSpec);
    }
  }

  // DEFI-5: one write, built from the flags rather than from what fired -- so it happens
  // even when nothing was pending. With InitDefInt's zeroed flags it is 0xFFFFFFFF and
  // clears nothing, which is why this node reports without acknowledging by default.
  *interruptRegister(PSX_IRQ_STAT_OFF) = psxDefIntAckWord();

  // DEFI-4: never claims. Returning 1 here would stop the walk and resume the thread
  // through a node that has acknowledged nothing.
  return 0;
}

}  // namespace

extern "C" void psxInitDefInt(int32_t priority) {
  psxClearIrqAutoAck();
  g_node.next = nullptr;
  g_node.handler = nullptr;
  g_node.verifier = verify;
  // DEFI-2: the caller's priority, passed through as the reference does.
  psxSysEnqIntRP(priority, &g_node);
}

namespace psx {

void initDefaultInterrupts() {
  // DEFI-7a: priority 0, alongside the others, and registered AFTER the timer nodes.
  // Chains are front-inserted (CHAIN-3), so this is consulted first -- otherwise a timer
  // node would claim the exception and this node, the only reporter for CD-ROM, DMA, SPU
  // and the rest, would never run when a timer was also pending.
  psxInitDefInt(0);
}

}  // namespace psx
