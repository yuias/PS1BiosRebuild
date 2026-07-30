// Kernel initialisation.
//
// Entered from src/boot/reset.S through the uncached alias of the kernel base,
// with a valid stack, a zeroed BSS, the syscall vectors installed and the A0
// table in place. Still executing uncached at this point; the trampoline that
// got us here jumped to a kuseg address, which is what switches over to cached
// execution.

#include <psx/console.hpp>

#include <psx/hardware.inc>

// <stdint.h>, not <cstdint>: the latter is a libc++ header and there is no libc++
// for this target. clang supplies stdint.h itself for freestanding builds.
#include <stdint.h>

extern "C" {
// C0(07h) and C0(1Ch). Called by address rather than by number because the
// reference ROMs' own init does the same until the tables are proven live, and
// because a wrong table entry would otherwise fail here rather than at the call
// site that has the wrong number.
void installExceptionVectors();
void adjustA0Table();
}

namespace psx {

// src/kernel/exception_state.cpp
void initExceptionEntry();

// src/kernel/event_table.cpp
void initEventTable();

// src/kernel/thread_table.cpp
void initThreadTable();

// src/kernel/syscall_shim.cpp
void initSyscallHandler();

// src/kernel/interrupt_shim.cpp
void initInterruptNodes();

// src/kernel/defint_shim.cpp
void initDefaultInterrupts();

#if defined(PSX_SELF_TEST)
// src/kernel/self_test.cpp
void runSelfTest();
#endif

namespace {

// SYS-11b: the kernel's own copy of src/boot/post.S's postCode, rather than a call to
// it. That one is in ROM and this is in the relocated kernel, which `jal` cannot reach
// across -- and the linker wraps the target instead of diagnosing it. Duplicating four
// instructions is cheaper than a vector round trip, and the register has no residency
// requirement of its own the way flushCache does (SYS-10).
void postCode(uint32_t code) {
  *reinterpret_cast<volatile uint8_t*>(PSX_POST_REGISTER) =
      static_cast<uint8_t>(code & 0xFF);
}

// Halt with a distinguishable POST code. Spinning leaves a stable PC for a
// debugger, and the code tells anyone watching the boot-status register that the
// stop was deliberate rather than a crash.
[[noreturn]] void halt(uint32_t code) {
  postCode(code);
  for (;;) {
  }
}

}  // namespace

[[noreturn]] void kernelInit() {
  postCode(PSX_POST_KERNEL_ENTERED);

  // Threads first: the process control block at 0x108 lives with the TCB table, and the
  // exception handler dereferences it on entry with no fallback if it is null.
  initThreadTable();

  // The handler's remaining state: the chain table it walks, and the exit buffer pointer
  // it leaves through. EXC-7a in particular -- an exception with a null exit pointer is
  // unrecoverable.
  initExceptionEntry();

  // The event table's pointers are ABI-visible too, and a handler installed in a chain
  // may deliver an event, so the table has to exist before the vectors go live.
  initEventTable();

  // Exception vectors next. Until they are installed, any exception -- an
  // unaligned access, a reserved instruction, an interrupt that slipped through
  // -- vectors into uninitialised memory and the failure is unattributable.
  //
  // The reference ROMs run adjustA0Table() before this; neither depends on the
  // other, and having a handler in place earlier is worth more than matching the
  // order.
  installExceptionVectors();
  postCode(PSX_POST_VECTORS_READY);

  // Register the syscall node. Until this runs no exception is handled at all: a fault
  // returns to the same instruction and loops, because nothing advances EPC.
  initSyscallHandler();

  // The timer and VBLANK nodes. These acknowledge their sources, which is what stops an
  // enabled interrupt from re-firing immediately -- without them the first timer tick
  // wedges the machine.
  initInterruptNodes();

  // DEFI-7a: after the timer nodes, deliberately. Chains are front-inserted, so this is
  // consulted first -- registering it earlier would let a timer node claim the exception
  // and leave every other source unreported.
  initDefaultInterrupts();

  // Publish the kernel's file and character I/O behind their A0 numbers. The A0
  // master that ROM installed holds stubs in those slots; the implementations
  // live in the B0 table.
  adjustA0Table();

  // CON-7: the file system, which publishes both tables, clears the file table and
  // installs the dummy console. After this open("tty00:") succeeds, stdin is descriptor
  // 0 and stdout is 1 -- the first time the boot leaves an open file behind.
  //
  // After adjustA0Table, not before: installing the console reaches A0(99h) through the
  // vector (CON-3), so every slot it might read has to be final first.
  psxInitFileSystem(kPsxConsoleDummy);

#if defined(PSX_SELF_TEST)
  // SELF-6: last, so a failure cannot disturb anything above it. Exercises the syscall
  // round trip, a timer interrupt and an event delivery -- none of which tests/ can
  // reach. See docs/spec/18-boot-self-test.md.
  runSelfTest();
#endif

  // Nothing further is implemented yet. See docs/spec/02-syscall-layer.md.
  halt(PSX_POST_HALTED);
}

}  // namespace psx

extern "C" [[noreturn]] void kernelInit() { psx::kernelInit(); }
