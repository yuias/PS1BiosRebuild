// The CD-ROM driver's target-only calls, ROM side.
//
// Implements docs/spec/37-cdrom-interrupts.md, CDI-10.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/cdrom_irq.cpp calls into this, and a
// `jal` cannot cross between ROM and the relocated kernel -- putting these in a kernel
// shim would reintroduce exactly the fault SYS-11 exists to catch.
//
// CDI-2: the reference reaches every register through a pointer loaded from a table in
// ROM data at 0xBFC0DF50. Ours are constants here, which is the same single point of
// substitution and one instruction shorter.

#include <psx/cdrom.hpp>

#include <psx/cdrom_cmd.hpp>
#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

volatile uint8_t* cdRegister(int32_t reg) {
  return reinterpret_cast<volatile uint8_t*>(PSX_CD_BASE + static_cast<uint32_t>(reg));
}

volatile uint32_t* irqRegister(uint32_t offset) {
  return reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + offset);
}

}  // namespace

extern "C" {

uint8_t psxCdRegRead(int32_t reg) { return *cdRegister(reg); }

void psxCdRegWrite(int32_t reg, uint8_t value) { *cdRegister(reg) = value; }

uint32_t psxCdIrqStat() { return *irqRegister(PSX_IRQ_STAT_OFF); }

uint32_t psxCdIrqMask() { return *irqRegister(PSX_IRQ_MASK_OFF); }

void psxCdIrqAck(uint32_t mask) {
  // project-state §3: I_STAT bits clear on a written 0 and are preserved by a written 1,
  // so the complement clears exactly this source.
  *irqRegister(PSX_IRQ_STAT_OFF) = ~mask;
}

uint32_t psxDicrRead() { return *reinterpret_cast<volatile uint32_t*>(PSX_DICR); }

void psxDicrWrite(uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(PSX_DICR) = value;
}

void psxCdIrqMaskWrite(uint32_t value) { *irqRegister(PSX_IRQ_MASK_OFF) = value; }

// CDC-16: the reference reaches these two through two more pointers in CDI-2's ROM table,
// which is why they are here rather than open-coded where CDC-12b rewrites them.
void psxCdDelayWrite(int32_t which, uint32_t value) {
  const uint32_t offset =
      which == 0 ? PSX_MEMCTL_CDROM_DELAY_OFF : PSX_MEMCTL_COM_DELAY_OFF;
  *reinterpret_cast<volatile uint32_t*>(PSX_MEMCTL_BASE + offset) = value;
}

uint32_t psxDpcrRead() { return *reinterpret_cast<volatile uint32_t*>(PSX_DPCR); }

void psxDpcrWrite(uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(PSX_DPCR) = value;
}

void psxDma3Write(void* madr, uint32_t bcr, uint32_t chcr) {
  *reinterpret_cast<volatile uint32_t*>(PSX_DMA3_MADR) =
      static_cast<uint32_t>(reinterpret_cast<uintptr_t>(madr));
  *reinterpret_cast<volatile uint32_t*>(PSX_DMA3_BCR) = bcr;
  // Last, and it is what starts the transfer.
  *reinterpret_cast<volatile uint32_t*>(PSX_DMA3_CHCR) = chcr;
}

void psxCdSettle() {
  // CDI-4a: four word stores to address zero, leaving 3 there. That is the R3000's
  // TLB-refill vector, which this machine has no TLB to use, and the loop is plainly
  // there to let the flag register settle after a write. The reference's own instruction
  // sequence, kept because the delay is what the drive needs and nothing reads the word.
  volatile uint32_t* vector = reinterpret_cast<volatile uint32_t*>(0);
  for (uint32_t i = 0; i < 4; ++i) {
    *vector = i;
  }
}

void psxRomSysEnqIntRP(int32_t chain, PsxExcNode* node) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x02;
  register int32_t a0 __asm__("$4") = chain;
  register PsxExcNode* a1 __asm__("$5") = node;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

void psxRomSysDeqIntRP(int32_t chain, PsxExcNode* node) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x03;
  register int32_t a0 __asm__("$4") = chain;
  register PsxExcNode* a1 __asm__("$5") = node;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

void psxRomEnterCriticalSection() {
  // CDC-16: a `syscall`, the same one src/kernel/card_shim.cpp raises. An instruction, not
  // a `jal`, so it needs no cross-region thunk and this is only here to keep the four
  // target-only calls together.
  register int32_t a0 __asm__("$4") = 1;
  __asm__ volatile("syscall" : : "r"(a0) : "$2", "memory");
}

void psxRomExitCriticalSection() {
  register int32_t a0 __asm__("$4") = 2;
  __asm__ volatile("syscall" : : "r"(a0) : "$2", "memory");
}

void psxRomReturnFromException() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x17;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

}  // extern "C"
