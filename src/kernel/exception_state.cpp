// State the exception entry path needs, and its initialisation.
//
// Implements docs/spec/09-exception-entry.md, EXC-2, EXC-5 and EXC-7a.
//
// Split from src/kernel/exception_entry.S because none of this is register-level work:
// it is storage plus the pointer wiring that has to be in place before the first
// exception can be taken.

#include <psx/hardware.inc>

#include <stdint.h>

extern "C" {

// src/kernel/exception_entry.S
void kernelReturnFromException();
void kernelSetDefaultExitFromException();

// Consumed by the assembly. Names are C-linkage so the .S file can reference them.
//
// psxExceptionStackTop holds an address rather than being the stack itself, matching
// the reference, whose handler does `lw $sp, 0(ptr)`.
uint32_t psxExceptionStackTop;
uint32_t* psxExceptionExitBuffer;
uint32_t psxDefaultExitBuffer[PSX_JMPBUF_WORDS];
}

namespace psx {
namespace {

// EXC-5: the chain walk runs here, not on the interrupted thread's stack.
//
// 1 KiB is a guess that wants revisiting once the event model exists and there is
// something real running in the chains -- the reference's stack sits at a fixed
// address whose extent the image does not reveal.
alignas(8) uint8_t g_exceptionStack[1024];

// EXC-2: the running thread's saved registers live here, and software follows
// **(0x108) to find them.
alignas(4) uint8_t g_threadControlBlock[PSX_TCB_BYTES];

// The process control block's first word points at the running TCB. A single entry for
// now; threads come with their own group.
uint32_t g_processControlBlock[1];

// EXC-6: four priority chains. Each table entry is two words, of which the handler only
// reads the first; the second is reserved, as in the reference.
uint32_t g_chainTable[PSX_EXC_CHAIN_COUNT * (PSX_EXC_CHAIN_STRIDE / 4)];

void writeWord(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(address) = value;
}

}  // namespace

// Called from kernelInit before the exception vectors go live.
void initExceptionEntry() {
  psxExceptionStackTop =
      reinterpret_cast<uint32_t>(g_exceptionStack + sizeof(g_exceptionStack));

  g_processControlBlock[0] = reinterpret_cast<uint32_t>(g_threadControlBlock);

  // Both pointers are ABI-visible: software reads 0x100 to install its own chain
  // nodes, and follows 0x108 to reach saved registers.
  writeWord(PSX_EXC_CHAIN_TABLE_PTR, reinterpret_cast<uint32_t>(g_chainTable));
  writeWord(PSX_EXC_PCB_PTR, reinterpret_cast<uint32_t>(g_processControlBlock));

  // EXC-7: a constructed buffer, not the result of a setjmp -- the reference ships an
  // equivalent one pre-baked in its image. Its only job is to land in
  // kernelReturnFromException with a usable stack.
  //
  // The slot order is JMP-2: $ra, $sp, $fp, $s0..$s7, $gp.
  psxDefaultExitBuffer[0] =
      reinterpret_cast<uint32_t>(&kernelReturnFromException);
  // One word below the top, matching the reference. ReturnFromException is a leaf and
  // builds no frame, so the exact value only has to be a valid stack address.
  psxDefaultExitBuffer[1] = psxExceptionStackTop - 4;
  for (int i = 2; i < PSX_JMPBUF_WORDS; ++i) {
    psxDefaultExitBuffer[i] = 0;
  }

  // EXC-7a: deviation. The reference leaves its exit pointer null until something calls
  // B0(18h), so an exception before that reads a jump buffer from address 0. Pointing
  // it at the default now costs nothing and removes an unrecoverable failure that
  // nothing could have depended on.
  kernelSetDefaultExitFromException();
}

}  // namespace psx
