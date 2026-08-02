// The serial console's target-only calls, ROM side.
//
// Implements docs/spec/27-serial-console.md, SIO-13.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/serial_console.cpp calls into this,
// and a `jal` cannot cross between ROM and the relocated kernel -- putting these in a
// kernel shim would reintroduce exactly the fault SYS-11 exists to catch.
//
// The four C0 calls are the reference's thunks at 0xBFC0DBB0-0xBFC0DBE0, written as
// inline asm instead: same vector, same function numbers, same route (SYS-11b).

#include <psx/serial.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// SIO-2a's sink. In .bss, so it is in RAM at a kuseg address, and every access below
// goes through its kseg1 alias -- an uncached store is a bus cycle the write buffer
// cannot collapse, which is the whole point of the delay.
volatile uint32_t g_busSink;

volatile uint8_t* duartRegister(int32_t unit, uint32_t reg) {
  // SIO-2b: computed rather than cached. The reference keeps the two channel bases in
  // variables it fills at init; nothing outside the driver reads them, so the difference
  // is unobservable and this leaves one accessor to substitute.
  return reinterpret_cast<volatile uint8_t*>(
      PSX_DUART_BASE + static_cast<uint32_t>(unit) * PSX_DUART_CHANNEL_STRIDE + reg);
}

void busDelay() {
  auto* sink = reinterpret_cast<volatile uint32_t*>(
      PSX_KSEG1_BASE | reinterpret_cast<uint32_t>(&g_busSink));
  *sink = 0;
  *sink = 0;
  *sink = 0;
  *sink = 0;
}

}  // namespace

extern "C" {

uint8_t psxDuartRead(int32_t unit, uint32_t reg) { return *duartRegister(unit, reg); }

void psxDuartWrite(int32_t unit, uint32_t reg, uint8_t value) {
  *duartRegister(unit, reg) = value;
  busDelay();
}

void psxDuartWriteShared(uint32_t reg, uint8_t value) {
  // SIO-6b: the part's own registers live at the base, whichever channel is in hand.
  *duartRegister(0, reg) = value;
  busDelay();
}

void psxDuartSpin(int32_t count) {
  // The reference's counted waits. Volatile so the decrement survives the optimiser --
  // this is not busDelay and is never a substitute for it.
  volatile int32_t remaining = count;
  while (remaining > 0) {
    remaining = remaining - 1;
  }
}

void psxSerialPostCode(int32_t code) {
  *reinterpret_cast<volatile uint8_t*>(PSX_POST_REGISTER) = static_cast<uint8_t>(code);
}

char* psxBufferPointer(PsxTargetAddr buffer) {
  // SIO-7: a cast, and it has to survive `+ 1` -- which on the target it does for free.
  return reinterpret_cast<char*>(buffer);
}

void psxRomCdevInput(PsxConsoleRing* ring, int32_t c) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x15;
  register PsxConsoleRing* a0 __asm__("$4") = ring;
  register int32_t a1 __asm__("$5") = c;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

void psxRomCdevScan() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x16;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

int32_t psxRomCircGetc(PsxConsoleRing* ring) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x17;
  register PsxConsoleRing* a0 __asm__("$4") = ring;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

void psxRomIoAbort(const char* a, const char* b) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x19;
  register const char* a0 __asm__("$4") = a;
  register const char* a1 __asm__("$5") = b;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

}  // extern "C"
