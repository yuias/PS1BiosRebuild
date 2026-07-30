#pragma once

// The syscall chain handler.
//
// Implements docs/spec/13-syscall-handler.md.
//
// This is the node the reference registers in exception chain 0, and the only reason
// faults are survivable: it advances EPC past a `syscall` so the instruction is not
// re-executed forever.
//
// Everything it does happens in the interrupted thread's TCB save area, never to a live
// register -- the thread's registers were spilled before the chain walk started, and
// ReturnFromException reloads them afterwards.

#include <psx/thread.hpp>

#include <stdint.h>

extern "C" {

// What the caller must do once the core has decided.
//
// Split out so the decision logic stays portable and host-testable: the actions
// themselves need assembly (ReturnFromException) or hardware (the boot-status register).
enum PsxExceptionAction : int32_t {
  // Not a syscall. Return 0 so the chain walk continues to other nodes.
  kPsxExcNotMine = 0,
  // Handled. Resume the thread via ReturnFromException, which does not return.
  kPsxExcResume = 1,
  // Unrecognised exception. Stop.
  kPsxExcSystemError = 2,
};

// Cause.ExcCode, pre-shifted: the verifier masks Cause with 0x3C rather than extracting
// the field, so these are the masked values.
inline constexpr uint32_t kPsxCauseMaskExcCode = 0x3C;
inline constexpr uint32_t kPsxExcCodeInterrupt = 0x00;
inline constexpr uint32_t kPsxExcCodeSyscall = 0x20;  // ExcCode 8

// Status bits the critical-section syscalls manipulate: IEp (bit 2) and Im[2] (bit 10).
//
// IEp and not IEc: ReturnFromException ends with `rfe`, which pops IEp into IEc, so IEp
// is the bit that decides what the resumed thread gets.
inline constexpr uint32_t kPsxSrCriticalMask = 0x404;

// Event class and specs the reference reports exceptions with. The class's documented
// name is not established from the image, so the raw values stand.
inline constexpr int32_t kPsxEventClassException = static_cast<int32_t>(0xF0000010);
inline constexpr int32_t kPsxEventSpecFault = 0x1000;
inline constexpr int32_t kPsxEventSpecBadSyscall = 0x4000;

// Decides what to do about the current exception, mutating the TCB save area as needed.
//
// `pcb` is the process control block, whose first word a thread switch overwrites.
// Delivering an event is left to the caller, since the fault paths need it after the
// decision -- `out_event_spec` receives the spec to deliver, or 0 for none.
PsxExceptionAction psxDispatchException(PsxThreadControlBlock* tcb, uint32_t* pcb,
                                        int32_t* out_event_spec);

// C0(01h). Registers the syscall node in the given chain.
void psxEnqueueSyscallHandler(int32_t priority);

}  // extern "C"
