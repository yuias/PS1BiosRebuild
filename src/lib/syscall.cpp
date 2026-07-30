// The syscall chain handler's decision logic.
//
// Implements docs/spec/13-syscall-handler.md, SYSC-3 through SYSC-8.
//
// Portable and host-tested. The actions this returns are performed by
// src/kernel/syscall_shim.cpp, which needs assembly and a hardware register (SYSC-12).

#include <psx/syscall.hpp>

namespace {

// Register indices in the TCB save area, from EXC-3.
constexpr int kRegV0 = 2;
constexpr int kRegA0 = 4;
constexpr int kRegA1 = 5;

constexpr uint32_t kSyscallCount = 4;

enum Syscall : uint32_t {
  kReturnFromException = 0,
  kEnterCriticalSection = 1,
  kExitCriticalSection = 2,
  kChangeThread = 3,
};

}  // namespace

extern "C" {

PsxExceptionAction psxDispatchException(PsxThreadControlBlock* tcb, uint32_t* pcb,
                                        int32_t* out_event_spec) {
  *out_event_spec = 0;

  const uint32_t code = tcb->cause & kPsxCauseMaskExcCode;

  if (code == kPsxExcCodeInterrupt) {
    // SYSC-4: must not claim interrupts. Claiming them here would starve every interrupt
    // handler registered in the chains.
    return kPsxExcNotMine;
  }
  if (code != kPsxExcCodeSyscall) {
    *out_event_spec = kPsxEventSpecFault;
    return kPsxExcSystemError;
  }

  // SYSC-5: advance past the `syscall` before validating the number. A bad number must
  // not re-execute the instruction -- that is the difference between a diagnosable error
  // and a hang.
  tcb->epc += 4;

  const uint32_t number = tcb->reg[kRegA0];
  if (number >= kSyscallCount) {
    *out_event_spec = kPsxEventSpecBadSyscall;
    return kPsxExcResume;
  }

  switch (number) {
    case kReturnFromException:
      break;

    case kEnterCriticalSection:
      // Reports the previous state through the thread's saved $v0, then disables.
      tcb->reg[kRegV0] =
          (tcb->sr & kPsxSrCriticalMask) == kPsxSrCriticalMask ? 1 : 0;
      tcb->sr &= ~kPsxSrCriticalMask;
      break;

    case kExitCriticalSection:
      // No previous-state report, unlike enter.
      tcb->sr |= kPsxSrCriticalMask;
      break;

    case kChangeThread:
      // SYSC-7: one store. ReturnFromException re-derives the TCB from 0x108, so it
      // restores from the new thread. $v0 goes to the *outgoing* thread's save area,
      // which is what it sees when something switches back to it.
      *pcb = tcb->reg[kRegA1];
      tcb->reg[kRegV0] = 1;
      break;
  }

  return kPsxExcResume;
}

}  // extern "C"
