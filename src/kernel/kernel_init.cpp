// Kernel initialisation.
//
// Entered from src/boot/reset.S through the uncached alias of the kernel base,
// with a valid stack, a zeroed BSS, the syscall vectors installed and the A0
// table in place. Still executing uncached at this point; the trampoline that
// got us here jumped to a kuseg address, which is what switches over to cached
// execution.

extern "C" {
// C0(07h) and C0(1Ch). Called by number rather than directly once the tables are
// live, but during init the addresses are all we have.
void installExceptionVectors();
void adjustA0Table();
}

namespace psx {
namespace {

// Halt in a way that leaves a stable PC for an emulator trace, so it is obvious
// from a disassembly window whether boot got this far.
[[noreturn]] void halt() {
  for (;;) {
  }
}

}  // namespace

[[noreturn]] void kernelInit() {
  // Exception vectors first. Until they are installed, any exception -- an
  // unaligned access, a reserved instruction, an interrupt that slipped through
  // -- vectors into uninitialised memory, and the failure is unattributable.
  installExceptionVectors();

  // Publish the kernel's file and character I/O behind their A0 numbers. The A0
  // master that ROM installed has stubs in those slots; the real implementations
  // live in the B0 table.
  adjustA0Table();

  // Nothing further is implemented yet. See docs/spec/02-syscall-layer.md for
  // what the remaining tables still need.
  halt();
}

}  // namespace psx

extern "C" [[noreturn]] void kernelInit() { psx::kernelInit(); }
