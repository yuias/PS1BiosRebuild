// The card lifecycle's target-only calls.
//
// Implements docs/spec/29-card-request-queue.md, CARD-9.
//
// Three things src/lib/card.cpp cannot do portably: touch I_MASK, and raise the two
// critical-section syscalls. B-functions, so kernel-resident -- no PSX_ROM_UNIT.

#include <psx/card.hpp>

#include <psx/card_dir.hpp>
#include <psx/hardware.inc>

namespace {

// SELF-2's shape: the same syscalls a game raises, and the same ones psxChangeTh uses.
// $a0 selects the operation; the result is only meaningful for `enter`, which this does
// not read -- CARD-7 does not restore the previous state either.
void criticalSection(int32_t operation) {
  register int32_t a0 __asm__("$4") = operation;
  __asm__ volatile("syscall" : : "r"(a0) : "$2", "memory");
}

volatile uint32_t* irqRegister(uint32_t offset) {
  return reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + offset);
}

// SCHED-4: the controller port, 0x1F801040. Not the DUART the serial console drives
// (SIO-2) and not the 0x1F801050 serial port either.
volatile uint16_t* portRegister(uint32_t offset) {
  return reinterpret_cast<volatile uint16_t*>(PSX_CARD_PORT_BASE + offset);
}

}  // namespace

extern "C" {

void psxCardUnmaskVblank() {
  // CARD-7a: bit 0. RCNT-10 splits I_MASK out for exactly this reason -- tests/ cannot
  // reach it, so the write lives where a stub can stand in.
  *irqRegister(PSX_IRQ_MASK_OFF) |= kPsxCardIrqVblank;
}

uint32_t psxCardIrqStat() { return *irqRegister(PSX_IRQ_STAT_OFF); }

uint32_t psxCardIrqMask() { return *irqRegister(PSX_IRQ_MASK_OFF); }

void psxCardAcknowledgeIrq(uint32_t bit) {
  // IRQ-6: I_STAT clears on a written 0 and is preserved by a written 1, so the word to
  // write is the complement of the bit being acknowledged.
  *irqRegister(PSX_IRQ_STAT_OFF) = ~bit;
}

void psxCardMaskIrq(uint32_t bit) { *irqRegister(PSX_IRQ_MASK_OFF) &= ~bit; }

void psxCardIrqUnmask(uint32_t bit) { *irqRegister(PSX_IRQ_MASK_OFF) |= bit; }

// SCHED-4d: the controller port. Halfword registers, like the root counters' (RCNT-2).
void psxCardWritePortControl(uint16_t value) { *portRegister(0x0A) = value; }
void psxCardWritePortBaud(uint16_t value) { *portRegister(0x0E) = value; }
void psxCardWritePortMode(uint16_t value) { *portRegister(0x08) = value; }
uint16_t psxCardReadPortControl() { return *portRegister(0x0A); }

// PROTO-10: the data register is byte-wide, the status halfword.
uint8_t psxCardReadPortData() {
  return *reinterpret_cast<volatile uint8_t*>(PSX_CARD_PORT_BASE);
}

void psxCardWritePortData(uint8_t value) {
  *reinterpret_cast<volatile uint8_t*>(PSX_CARD_PORT_BASE) = value;
}

uint16_t psxCardReadPortStatus() { return *portRegister(0x04); }

void psxCardEnterCriticalSection() { criticalSection(1); }

void psxCardExitCriticalSection() { criticalSection(2); }

void psxVectorAddMemCardDevice() {
  // DIR-12: A0(97h). The same crossing psxVectorAddDummyTty makes, one slot along.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x97;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

// DIR-4: the five outcome slots. They are A-functions and this is kernel code, so the
// crossing is the A0 vector -- the same direction CON-3's psxVectorAddDummyTty goes, and
// the reason a game that replaces a slot replaces what the directory layer's waits see.
void psxInvokeCardCallback(int32_t outcome) {
  static constexpr int32_t kSlots[kPsxCardOutcomeCount] = {0xA7, 0xA8, 0xA9, 0xAA, 0xAE};
  if (outcome < 0 || outcome >= kPsxCardOutcomeCount) {
    return;
  }
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = kSlots[outcome];
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

}  // extern "C"
