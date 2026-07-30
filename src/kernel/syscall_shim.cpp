// The syscall chain node and the target-side actions.
//
// Implements docs/spec/13-syscall-handler.md, SYSC-1, SYSC-2, SYSC-9 and SYSC-10.
//
// Separated from the decision logic in src/lib/syscall.cpp because the actions need
// assembly (ReturnFromException) and a hardware register, neither of which tests/ can
// reach (SYSC-12).

#include <psx/event.hpp>
#include <psx/exception_chain.hpp>
#include <psx/syscall.hpp>
#include <psx/thread.hpp>

#include <psx/hardware.inc>

extern "C" {
// src/kernel/exception_entry.S. Does not return -- it `rfe`s into the thread.
[[noreturn]] void kernelReturnFromException();
}

namespace {

// SYSC-2: verifier only. The chain walk skips the handler call when it is null, so the
// verifier does everything and its return value serves only as "did this node claim it".
PsxExcNode g_syscallNode;

[[noreturn]] void systemError() {
  // SYSC-10 deviation. The reference stops by calling A0(40h), whose table entry is a
  // thunk that re-enters A0(40h) -- a deliberate infinite loop. That slot is unbound here
  // (HEAP-9), so we supply our own stop, and post first: same observable outcome, but
  // visible from outside without a debugger, which is what the register is for.
  *reinterpret_cast<volatile uint8_t*>(PSX_POST_REGISTER) =
      PSX_POST_UNHANDLED_EXCEPTION;
  for (;;) {
  }
}

int32_t syscallVerifier() {
  auto* pcb =
      *reinterpret_cast<uint32_t* volatile*>(PSX_KSEG1_BASE + PSX_EXC_PCB_PTR);
  auto* tcb = reinterpret_cast<PsxThreadControlBlock*>(*pcb);

  int32_t event_spec = 0;
  const PsxExceptionAction action = psxDispatchException(tcb, pcb, &event_spec);

  // SYSC-8/SYSC-10, DLV-8: delivered before the action, as the reference does -- so a
  // callback runs before ReturnFromException, and before systemError() stops the machine.
  //
  // DLV-8a: the core reports 0 on the paths that deliver nothing. The reference has no
  // such value; it simply does not reach a DeliverEvent call there. Passing 0 through
  // would notify anything opened on this class with spec 0, on every syscall.
  if (event_spec != 0) {
    psxDeliverEvent(kPsxEventClassException, event_spec);
  }

  switch (action) {
    case kPsxExcNotMine:
      return 0;
    case kPsxExcSystemError:
      systemError();
    case kPsxExcResume:
      // SYSC-9: does not return, so the walk is not rejoined and the exit buffer is not
      // consulted. Deliberate -- later nodes have nothing to do with a syscall, and
      // software may have redirected that buffer.
      kernelReturnFromException();
  }
  return 0;
}

}  // namespace

extern "C" void psxEnqueueSyscallHandler(int32_t priority) {
  g_syscallNode.next = nullptr;
  g_syscallNode.handler = nullptr;
  g_syscallNode.verifier = syscallVerifier;
  psxSysEnqIntRP(priority, &g_syscallNode);
}

namespace psx {

void initSyscallHandler() {
  // Priority 0, as the reference's init sequence does.
  psxEnqueueSyscallHandler(0);
}

}  // namespace psx
