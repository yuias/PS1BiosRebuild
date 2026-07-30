// Tests for docs/spec/13-syscall-handler.md.
//
// Covers the dispatch core. The actions it returns are performed by the target shim, which
// needs assembly and a hardware register -- see SYSC-12.

#include <psx/syscall.hpp>
#include <psx/thread.hpp>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n",
                static_cast<int>(what.size()), what.data(), actual, expected);
    ++failures;
  }
}

constexpr int kRegV0 = 2;
constexpr int kRegA0 = 4;
constexpr int kRegA1 = 5;

constexpr uint32_t kEpc = 0x80010000;

// The dispatch core never dereferences the process control block's contents or the TCB
// address it stores there -- it only copies the value across. So the tests use sentinels
// rather than real addresses, which also keeps them working on a 64-bit host.
constexpr uint32_t kIncomingTcb = 0x80020000;
constexpr uint32_t kPcbInitial = 0x80030000;

struct Fixture {
  PsxThreadControlBlock tcb{};
  uint32_t pcb = kPcbInitial;
  int32_t event_spec = -1;

  // `cause_code` is the pre-masked ExcCode, as the verifier compares it.
  void arm(uint32_t cause_code, uint32_t syscall_number = 0, uint32_t sr = 0) {
    tcb = PsxThreadControlBlock{};
    tcb.cause = cause_code;
    tcb.epc = kEpc;
    tcb.sr = sr;
    tcb.reg[kRegA0] = syscall_number;
    pcb = kPcbInitial;
    event_spec = -1;
  }

  PsxExceptionAction dispatch() {
    return psxDispatchException(&tcb, &pcb, &event_spec);
  }
};

// -- SYSC-4: interrupts are not claimed -----------------------------------------

void testInterruptNotClaimed() {
  Fixture f;
  f.arm(kPsxExcCodeInterrupt);

  expectEq(f.dispatch(), kPsxExcNotMine,
           "SYSC-4: an interrupt is not this node's business");
  expectEq(f.tcb.epc, kEpc, "SYSC-4: an interrupt does not advance EPC");
  expectEq(f.event_spec, 0, "SYSC-4: no event for an interrupt");
}

void testFaultIsSystemError() {
  Fixture f;
  // ExcCode 4 (address error on load) -> masked value 0x10.
  f.arm(0x10);

  expectEq(f.dispatch(), kPsxExcSystemError,
           "SYSC-4: an unrecognised exception is a system error");
  expectEq(f.event_spec, kPsxEventSpecFault,
           "SYSC-10: the fault spec is selected");
  expectEq(f.tcb.epc, kEpc,
           "SYSC-4: a fault does not advance EPC -- there is nothing to skip");
}

// -- SYSC-5: EPC advances before the range check ---------------------------------

void testEpcAdvances() {
  Fixture f;
  f.arm(kPsxExcCodeSyscall, /*syscall_number=*/0);
  expectEq(f.dispatch(), kPsxExcResume, "syscall 0 resumes");
  expectEq(f.tcb.epc, kEpc + 4, "SYSC-5: EPC advances past the `syscall`");
}

void testBadSyscallStillAdvances() {
  Fixture f;
  f.arm(kPsxExcCodeSyscall, /*syscall_number=*/99);

  expectEq(f.dispatch(), kPsxExcResume,
           "SYSC-8: a bad number still resumes rather than stopping");
  // This is the check that matters: without it the thread re-executes the syscall
  // forever.
  expectEq(f.tcb.epc, kEpc + 4,
           "SYSC-5: EPC advances even for an out-of-range number");
  expectEq(f.event_spec, kPsxEventSpecBadSyscall,
           "SYSC-8: the bad-syscall spec is selected");
  expectEq(f.tcb.reg[kRegV0], 0, "SYSC-8: $v0 is left untouched");
}

// -- SYSC-6: critical sections manipulate IEp, not IEc ---------------------------

void testEnterCriticalSection() {
  Fixture f;

  // Interrupts enabled: both IEp (0x4) and Im[2] (0x400) set.
  f.arm(kPsxExcCodeSyscall, /*syscall_number=*/1, /*sr=*/0x404);
  expectEq(f.dispatch(), kPsxExcResume, "enter resumes");
  expectEq(f.tcb.reg[kRegV0], 1,
           "SYSC-6: enter reports 1 when interrupts were enabled");
  expectEq(f.tcb.sr, 0, "SYSC-6: enter clears IEp and Im[2]");

  // Only one of the two bits set counts as disabled.
  f.arm(kPsxExcCodeSyscall, 1, /*sr=*/0x004);
  f.dispatch();
  expectEq(f.tcb.reg[kRegV0], 0,
           "SYSC-6: IEp alone does not count as enabled");

  f.arm(kPsxExcCodeSyscall, 1, /*sr=*/0x400);
  f.dispatch();
  expectEq(f.tcb.reg[kRegV0], 0,
           "SYSC-6: Im[2] alone does not count as enabled");

  // Other Status bits must survive. IEc (bit 0) in particular is NOT the bit being
  // manipulated -- rfe pops IEp into it, so touching IEc here would be discarded.
  f.arm(kPsxExcCodeSyscall, 1, /*sr=*/0xF0F5);
  f.dispatch();
  expectEq(f.tcb.sr, 0xF0F5 & ~0x404,
           "SYSC-6: enter clears only IEp and Im[2]");
  expect((f.tcb.sr & 0x1) != 0, "SYSC-6: IEc is left alone");
}

void testExitCriticalSection() {
  Fixture f;
  f.arm(kPsxExcCodeSyscall, /*syscall_number=*/2, /*sr=*/0x0001);

  expectEq(f.dispatch(), kPsxExcResume, "exit resumes");
  expectEq(f.tcb.sr, 0x0405, "SYSC-6: exit sets IEp and Im[2], keeping the rest");
  // Unlike enter, exit reports nothing.
  expectEq(f.tcb.reg[kRegV0], 0, "SYSC-6: exit does not report a previous state");
}

// -- SYSC-7: the thread switch --------------------------------------------------

void testChangeThread() {
  Fixture f;
  f.arm(kPsxExcCodeSyscall, /*syscall_number=*/3);
  f.tcb.reg[kRegA1] = kIncomingTcb;

  expectEq(f.dispatch(), kPsxExcResume, "the switch resumes");
  expectEq(f.pcb, kIncomingTcb,
           "SYSC-7: the process control block points at the new TCB");
  // $v0 goes to the OUTGOING thread, which is what it sees when switched back to.
  expectEq(f.tcb.reg[kRegV0], 1,
           "SYSC-7: the outgoing thread's $v0 is set to 1");
  expectEq(f.tcb.epc, kEpc + 4, "SYSC-7: the outgoing thread resumes after the syscall");
}

// -- SYSC-5: syscall 0 changes nothing but EPC ----------------------------------

void testReturnFromExceptionSyscall() {
  Fixture f;
  f.arm(kPsxExcCodeSyscall, /*syscall_number=*/0, /*sr=*/0x404);
  const uint32_t pcb_before = f.pcb;

  expectEq(f.dispatch(), kPsxExcResume, "syscall 0 resumes");
  expectEq(f.tcb.sr, 0x404, "syscall 0 leaves Status alone");
  expectEq(f.tcb.reg[kRegV0], 0, "syscall 0 leaves $v0 alone");
  expectEq(f.pcb, pcb_before, "syscall 0 does not switch threads");
  expectEq(f.event_spec, 0, "syscall 0 delivers no event");
}

// -- boundary of the range check ------------------------------------------------

void testRangeBoundary() {
  Fixture f;

  // 3 is the last valid number.
  f.arm(kPsxExcCodeSyscall, 3);
  f.tcb.reg[kRegA1] = kIncomingTcb;
  f.dispatch();
  expectEq(f.event_spec, 0, "syscall 3 is in range");

  // 4 is the first invalid one.
  f.arm(kPsxExcCodeSyscall, 4);
  f.dispatch();
  expectEq(f.event_spec, kPsxEventSpecBadSyscall, "syscall 4 is out of range");
}

}  // namespace

int main() {
  testInterruptNotClaimed();
  testFaultIsSystemError();
  testEpcAdvances();
  testBadSyscallStillAdvances();
  testEnterCriticalSection();
  testExitCriticalSection();
  testChangeThread();
  testReturnFromExceptionSyscall();
  testRangeBoundary();

  if (failures != 0) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all syscall handler checks passed\n");
  return 0;
}
