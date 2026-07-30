// The interrupt chain nodes and their register access.
//
// Implements docs/spec/14-interrupt-nodes.md, IRQ-1, IRQ-4, IRQ-6 and IRQ-8. The
// per-source clear flags this reads belong to docs/spec/16-root-counters.md, RCNT-9.

#include <psx/event.hpp>
#include <psx/exception_chain.hpp>
#include <psx/interrupt.hpp>
#include <psx/rcnt.hpp>

#include <psx/hardware.inc>

extern "C" {
// src/kernel/exception_entry.S. Does not return.
[[noreturn]] void kernelReturnFromException();
}

namespace {

volatile uint32_t* interruptRegister(uint32_t offset) {
  return reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + offset);
}

// One node per source. Four words each in the reference, of which the fourth is padding;
// the padding is not part of the interface, so a plain array of nodes is fine.
PsxExcNode g_nodes[kPsxIrqSourceCount];

int32_t verify(PsxIrqSource source) {
  if (!psxIrqPending(source, *interruptRegister(PSX_IRQ_STAT_OFF),
                     *interruptRegister(PSX_IRQ_MASK_OFF))) {
    return 0;
  }
  // IRQ-5/IRQ-7: delivered from the verifier, so before the handler acknowledges I_STAT
  // and regardless of g_enabled -- IRQ-6c gates the handler only.
  psxDeliverEvent(psxIrqEventClass(source), kPsxIrqEventSpec);
  return 1;
}

void handle(PsxIrqSource source) {
  // IRQ-6c: checked by the handlers only, so a disabled source still has its event
  // delivered and then goes unacknowledged. RCNT-9: the flag's public setter is
  // ChangeClearRCnt, so 0 means the caller acknowledges I_STAT itself.
  if (!psxRcntClearEnabled(source)) {
    // Returns to the chain walk without acknowledging, leaving the interrupt asserted.
    return;
  }
  *interruptRegister(PSX_IRQ_STAT_OFF) = psxIrqAckWord(source);
  // IRQ-6b: resumes the thread directly, so later nodes are not consulted even when their
  // sources are also pending. Correct because their bits stay set, so the interrupt is
  // still asserted and the next exception services the next one.
  kernelReturnFromException();
}

// The chain format takes plain function pointers, so one pair per source.
int32_t verifyTimer0() { return verify(kPsxIrqTimer0); }
int32_t verifyTimer1() { return verify(kPsxIrqTimer1); }
int32_t verifyTimer2() { return verify(kPsxIrqTimer2); }
int32_t verifyVblank() { return verify(kPsxIrqVblank); }

void handleTimer0(int32_t) { handle(kPsxIrqTimer0); }
void handleTimer1(int32_t) { handle(kPsxIrqTimer1); }
void handleTimer2(int32_t) { handle(kPsxIrqTimer2); }
void handleVblank(int32_t) { handle(kPsxIrqVblank); }

int32_t (*const kVerifiers[kPsxIrqSourceCount])() = {
    verifyTimer0, verifyTimer1, verifyTimer2, verifyVblank};
void (*const kHandlers[kPsxIrqSourceCount])(int32_t) = {
    handleTimer0, handleTimer1, handleTimer2, handleVblank};

}  // namespace

extern "C" void psxEnqueueTimerAndVblankIrqs(int32_t priority) {
  // IRQ-4: mask first. A pending interrupt must not be able to fire into a half-built
  // chain.
  uint32_t all_bits = 0;
  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    all_bits |= psxIrqBit(static_cast<PsxIrqSource>(i));
  }
  *interruptRegister(PSX_IRQ_MASK_OFF) &= ~all_bits;

  for (int i = 0; i < kPsxIrqSourceCount; ++i) {
    // RCNT-9: the same store the reference makes, said through the flag's public setter.
    psxChangeClearRCnt(i, 1);
    g_nodes[i].next = nullptr;
    g_nodes[i].handler = kHandlers[i];
    g_nodes[i].verifier = kVerifiers[i];
    psxSysEnqIntRP(priority, &g_nodes[i]);
  }

  // Mode and target before count, as the reference does. It spaces these writes with a
  // delay routine because they are peripheral registers; volatile orders them but inserts
  // no delay, which is where to look if hardware turns out to need it.
  for (int i = 0; i < PSX_RCNT_COUNT; ++i) {
    const uint32_t base = PSX_RCNT_BASE + static_cast<uint32_t>(i) * PSX_RCNT_STRIDE;
    *reinterpret_cast<volatile uint16_t*>(base + PSX_RCNT_MODE_OFF) = 0;
    *reinterpret_cast<volatile uint16_t*>(base + PSX_RCNT_TARGET_OFF) = 0;
    *reinterpret_cast<volatile uint16_t*>(base + PSX_RCNT_COUNT_OFF) = 0;
  }

  // IRQ-4: deliberately does not re-enable anything. Whatever wants a timer running sets
  // its own I_MASK bit.
}

namespace psx {

void initInterruptNodes() {
  // Priority 0, alongside the syscall node, as the reference's init does.
  psxEnqueueTimerAndVblankIrqs(0);
}

}  // namespace psx
