// The boot self-test.
//
// Implements docs/spec/18-boot-self-test.md.
//
// Not a reimplementation of anything: the reference ROMs have no equivalent. This exists
// because tests/ cannot reach a `syscall`, an `rfe`, a hardware register or an interrupt,
// and until this ran, nothing ever had.
//
// Compiled only when PSX_SELF_TEST is defined (SELF-5). Kernel-resident: it calls B/C
// functions and touches the exception path.

#if defined(PSX_SELF_TEST)

#include <psx/card.hpp>
#include <psx/gpu.hpp>
#include <psx/pad.hpp>
#include <psx/card_dir.hpp>
#include <psx/console.hpp>
#include <psx/defint.hpp>
#include <psx/device.hpp>
#include <psx/event.hpp>
#include <psx/file.hpp>
#include <psx/interrupt.hpp>
#include <psx/rcnt.hpp>
#include <psx/stdio.hpp>
#include <psx/thread.hpp>

#include <psx/cdrom_fs.hpp>
#include <psx/hardware.inc>

#include <stdint.h>

// ALIAS-6: the two stubs, by name. Both are assembly in src/kernel/vectors.S and neither
// has a header, because until this step nothing in C++ needed to recognise one.
extern "C" {
void syscallUnimplemented();
void syscallNoOp();
}

// SELF-10: the GPU step, which is ROM-resident and so has no header either.
extern "C" int32_t psxSelfTestGpu(uint32_t* scratch);

namespace psx {
namespace {

void postCode(uint32_t code) {
  *reinterpret_cast<volatile uint8_t*>(PSX_POST_REGISTER) =
      static_cast<uint8_t>(code & 0xFF);
}

// SELF-2: the same syscalls a game uses, raised the way psxChangeTh raises its own.
// $a0 selects the operation; $v0 is only meaningful for `enter`, which reports the
// previous state.
int32_t criticalSection(int32_t operation) {
  register int32_t v0 __asm__("$2");
  register int32_t a0 __asm__("$4") = operation;
  __asm__ volatile("syscall" : "=r"(v0) : "r"(a0) : "memory");
  return v0;
}

// Read a published low-memory word. Through the uncached alias, the way the boot path
// writes them, so a stale cache line cannot make a missing store look like a present one.
uint32_t readWord(uint32_t address) {
  return *reinterpret_cast<volatile uint32_t*>(PSX_KSEG1_BASE + address);
}

// SELF-7: a B0 call made the way software makes it -- the function number in $t1 and a
// jump to the vector -- so what runs is the dispatcher and the table entry, not just the
// function. Calling psxGetError by name would exercise neither.
//
// $t0 and $t1 are the dispatcher's scratch (SYS-4), so they are the inputs; everything
// else caller-saved is clobbered because the dispatched function is free to use it.
int32_t callB0(int32_t number, int32_t arg) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t function __asm__("$9") = number;
  register int32_t a0 __asm__("$4") = arg;
  // SELF-9a: the argument registers are "+r" and not "r". The dispatcher destroys $t0 and
  // $t1 (SYS-4) and the callee is free to destroy $a0-$a3, so declaring them read-only
  // lets the compiler believe a value it put in $a0 for one call is still there for the
  // next -- which is a wrong-argument bug that only appears when the register allocator
  // happens to reuse one.
  __asm__ volatile("jalr %[vector]"
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return v0;
}

// SELF-8: printf reached the way software reaches it. A0(3Fh) is ROM-resident and this
// is kernel code, so a direct call cannot be encoded (SYS-11) -- and calling it by name
// would prove nothing about its table slot either.
//
// One vararg is enough for every case step 13 checks; more would need a second helper,
// since the vector call has to lay the arguments out itself.
int32_t callA0Printf(const char* fmt, int32_t arg) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = 0x3F;
  register const char* a0 __asm__("$4") = fmt;
  register int32_t a1 __asm__("$5") = arg;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24",
                     "$25", "$31", "memory");
  return v0;
}

// CDC-17: the CD-ROM's slots, reached the same way. All three take no argument and only
// the init returns anything, so one helper covers them.
int32_t callA0NoArgs(int32_t number) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function)
                   : [vector] "r"(vector)
                   : "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  return v0;
}

// ALIAS-6: the C0 vector, which no step had used. C0(13h) takes no argument and returns
// nothing; the helper reads $v0 anyway so that a slot wired to the wrong arity is not
// silently indistinguishable from one wired right.
int32_t callC0NoArgs(int32_t number) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t function __asm__("$9") = number;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function)
                   : [vector] "r"(vector)
                   : "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  return v0;
}

// GPU-10: the same again with one argument. The GPU's slots are ROM-resident and this is
// kernel code, so SYS-11 forbids a direct call -- and going through the vector is what
// proves the table entry as well as the function.
int32_t callA0OneArg(int32_t number, uint32_t arg) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  register uint32_t a0 __asm__("$4") = arg;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return v0;
}

// SELF-9: the same shape for two, three and four arguments. Between them these reach
// every A-function the library groups publish that takes no device and no callback.
int32_t callA0Two(int32_t number, uint32_t arg0, uint32_t arg1) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  register uint32_t a0 __asm__("$4") = arg0;
  register uint32_t a1 __asm__("$5") = arg1;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24",
                     "$25", "$31", "memory");
  return v0;
}

int32_t callA0Three(int32_t number, uint32_t arg0, uint32_t arg1, uint32_t arg2) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  register uint32_t a0 __asm__("$4") = arg0;
  register uint32_t a1 __asm__("$5") = arg1;
  register uint32_t a2 __asm__("$6") = arg2;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0), "+r"(a1), "+r"(a2)
                   : [vector] "r"(vector)
                   : "$3", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25",
                     "$31", "memory");
  return v0;
}

int32_t callA0Four(int32_t number, uint32_t arg0, uint32_t arg1, uint32_t arg2,
                   uint32_t arg3) {
  register int32_t v0 __asm__("$2");
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t function __asm__("$9") = number;
  register uint32_t a0 __asm__("$4") = arg0;
  register uint32_t a1 __asm__("$5") = arg1;
  register uint32_t a2 __asm__("$6") = arg2;
  register uint32_t a3 __asm__("$7") = arg3;
  __asm__ volatile("jalr %[vector]"                          /* SELF-9a */
                   : "=r"(v0), "+r"(vector), "+r"(function), "+r"(a0), "+r"(a1),
                     "+r"(a2), "+r"(a3)
                   : [vector] "r"(vector)
                   : "$3", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "$31",
                     "memory");
  return v0;
}

// SELF-9: an address as an A0 argument.
uint32_t asArg(const void* p) {
  return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
}

// CDF-20a. One sector, because CDF-13 transfers whole sectors however few bytes it then
// reports. kSystemCnfBytes is tools/makeiso.py's file, and the two have to agree.
alignas(4) uint8_t g_cdSector[kPsxCdSectorBytes];
constexpr int32_t kSystemCnfBytes = 62;

// CDC-17: A0(7Ch)'s destination, and a value the drive cannot report -- the status byte's
// top bit is never set on an idle drive, so a change proves INT3 wrote it.
constexpr uint8_t kCdStatusUnset = 0xA5;
// volatile because INT3 writes it from the interrupt path: a wait that only reads it,
// with no call in the loop to force a reload, is otherwise hoisted into a spin on a
// register that nothing can change.
volatile uint8_t g_cdStatus;

// CDF-20a: a ROM function that is not a published slot. A direct call would emit `jal`,
// which cannot cross into ROM (SYS-11); the address goes through a register instead, so
// the compiler emits `jalr` and the crossing is legal. The same shape as
// psxInvokeDeviceHook, which is how AddDevice already reaches a device's init.
int32_t callRomFunction(const void* entry) {
  register int32_t v0 __asm__("$2");
  register uint32_t target __asm__("$25") = reinterpret_cast<uint32_t>(entry);
  __asm__ volatile("jalr %[vector]"
                   : "=r"(v0), "+r"(target)
                   : [vector] "r"(target)
                   : "$3", "$4", "$5", "$6", "$7", "$8", "$9", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$31", "memory");
  return v0;
}

// STD-5a: how many slots are taken. Removing the duplicates C0(12h) leaves would be the
// obvious tidy-up and is not safe: psxRemoveDevice runs the device's deinit, and the CD
// file system's closes five event handles it has not opened -- which frees event
// descriptor 0 five times (CDF-16). So the self-test counts them instead and lives within
// the ten.
int32_t countDevices() {
  int32_t used = 0;
  for (uint32_t i = 0; i < kPsxDeviceCount; ++i) {
    if (psxDeviceTable()[i].name != 0) {
      ++used;
    }
  }
  return used;
}

// Plausible values for a thread we never switch to -- OpenTh only stores them.
constexpr PsxTargetAddr kDummyPc = 0x80010000;
constexpr PsxTargetAddr kDummySp = 0x801FFF00;
constexpr PsxTargetAddr kDummyGp = 0x80020000;

// SELF-4: generous enough that a working timer always lands well inside it, small enough
// that a broken one fails in seconds rather than looking like a hang.
constexpr uint32_t kDeliveryPollLimit = 1u << 20;

// DEV-7's target-only halves: reaching flushCache through the A0 vector, and casting a
// descriptor's hook into a call. Neither is reachable from tests/.
uint32_t g_deviceHookRan;

void deviceHook() { g_deviceHookRan = 1; }

// At file scope, not a local: a zero-initialised local of this size makes clang emit a
// call to memset, which a freestanding build has no libc to supply. BSS is already
// cleared by the reset path.
PsxDevice g_device;

// PROTO-11's destination. Nothing ever arrives in it -- there is no card -- but the
// driver stores the address and a step would write through it.
uint8_t g_cardSector[kPsxCardSectorBytes];

// SELF-9: the A-function library's scratch. File scope for the same reason g_device is,
// and the heap needs somewhere to live that this step owns outright -- nothing else in
// the image calls InitHeap, so there is no heap to disturb.
//
// The heap is sized to what step 21 actually asks of it -- a 16-byte malloc, a 16-byte
// calloc and qsort's four-byte scratch, none of them live at the same time -- rather than
// to a round number. TAIL-9's ceiling is close enough that a test buffer has to justify
// every byte it holds; this one was 512 for no stated reason.
uint8_t g_libScratch[64];
uint8_t g_libHeap[128];
int32_t g_libSort[5];

// ALIAS-6: A0(6Fh)'s argument. A control block of this project's own, never in the file
// table -- the function reads nothing but +0x18 and a real descriptor would put the step
// in the way of whatever owns it.
PsxFileControlBlock g_aliasBlock;

// SELF-9: qsort's comparison. It is kernel-resident and qsort is in ROM, so the call is
// through a register and SYS-11 does not apply -- which is itself worth proving.
int32_t compareInts(const void* a, const void* b) {
  const int32_t x = *static_cast<const int32_t*>(a);
  const int32_t y = *static_cast<const int32_t*>(b);
  return x - y;
}

// PAD-10: the pad's two buffers, at the bound PAD-4b says nothing enforces. File scope
// for the same reason g_device is, and volatile because the frame interrupt is what
// writes them and step 19's wait is a spin (WAIT-3's reasoning, one driver along).
volatile uint8_t g_padBuffer[kPsxPadPorts][kPsxPadBufferBytes];

// Two frames have to pass before SCHED-4 fires, and a frame is most of a million cycles.
// Generous enough that a working VBLANK always lands inside it, small enough that a
// missing one fails in seconds rather than looking like a hang -- kDeliveryPollLimit's
// reasoning, one interrupt source further out.
constexpr uint32_t kCardPollLimit = 1u << 24;

// PROTO-11: which of the five outcomes arrived, or -1. Bounded for the same reason every
// other wait here is: a driver that says nothing has to fail rather than hang.
int32_t waitForCardEvent(const int32_t* ev) {
  for (uint32_t polls = 0; polls < kCardPollLimit; ++polls) {
    for (int32_t i = 0; i < 5; ++i) {
      if (psxTestEvent(ev[i]) == 1) {
        return kPsxCardEventSpecs[i];
      }
    }
  }
  return -1;
}

// FILE-13's other half: a device whose entry points actually run on a CPU. Each records
// what it was handed, so step 10 can prove the dispatch reached the right one with the
// right arguments rather than merely that something was called.
PsxFileControlBlock* g_seenFile;
const char* g_seenName;
int32_t g_seenDirection;
int32_t g_seenIoctlCmd;
uint32_t g_seenCloses;

int32_t fileOpen(PsxFileControlBlock* file, const char* name) {
  g_seenFile = file;
  g_seenName = name;
  return 0;
}

int32_t fileTransfer(PsxFileControlBlock* file, int32_t direction) {
  g_seenFile = file;
  g_seenDirection = direction;
  // A positive result, so the position advance is exercised too.
  return 4;
}

int32_t fileClose(PsxFileControlBlock*) {
  ++g_seenCloses;
  return 0;
}

int32_t fileIoctl(PsxFileControlBlock*, int32_t cmd, int32_t) {
  g_seenIoctlCmd = cmd;
  return 0;
}

// The direct path's entry points (FILE-8a). Separate from fileTransfer so a dispatch to
// the wrong offset shows up as the wrong recorded length rather than as nothing.
int32_t g_seenDirectLength;

int32_t fileDirectRead(PsxFileControlBlock*, PsxTargetAddr, int32_t length) {
  g_seenDirectLength = length;
  return length;
}

// FILE-2b: a real device populates every entry, so the ones we never reach still point
// somewhere valid rather than at null.
int32_t fileUnused(PsxFileControlBlock*) { return -1; }

// The second device, on the direct path. At file scope for the same reason g_device is.
PsxDevice g_directDevice;

// SELF-10: how the call reaches it. SYS-11b's two routes into ROM are a syscall vector
// and a kernel copy, and this step has neither -- publishing a diagnostic in a table
// software reads would be worse than the problem, and a copy is what there is no room
// for. So the crossing is a register call, which is the instruction the vectors' own
// trampolines use and the one thing SYS-11 does not forbid. `volatile` is what stops the
// compiler folding it back into the `jal` SYS-11c would then reject.
int32_t (*const volatile g_gpuStep)(uint32_t*) = &psxSelfTestGpu;

[[noreturn]] void fail() {
  postCode(PSX_POST_SELFTEST_FAILED);
  for (;;) {
  }
}

}  // namespace

// SELF-6: runs last. It leaves the timer running and interrupts enabled, which costs
// nothing while the halt is the next thing to happen -- anything added after this must
// stop the timer first.
void runSelfTest() {
  postCode(PSX_POST_SELFTEST_STARTED);

  // 1. Threads. Mostly a check on THR-6: a table initialised to 0 instead of 0x1000 has
  // no free entries and this returns -1 forever, which neither tests/ nor checkimage sees.
  // Compared against -1, not `< 0`: a successful handle is `index | 0xFF000000` (THR-5),
  // which is negative as an int32_t. The event handles have the same shape.
  const int32_t thread = psxOpenTh(kDummyPc, kDummySp, kDummyGp);
  if (thread == -1) {
    fail();
  }
  psxCloseTh(thread);
  postCode(PSX_POST_SELFTEST_THREAD);

  // 2. A syscall round trip. Reaching the next instruction at all proves the exception
  // entry saved state, the chain walk found the syscall node, the verifier advanced EPC
  // past the `syscall` (SYSC-5), and ReturnFromException restored through `rfe` (EXC-8).
  //
  // SELF-2: `exit` is also what turns interrupts on, by setting IEp|Im[2] in the saved
  // Status and letting `rfe` pop IEp into IEc. Writing Status here directly would work
  // and would prove nothing.
  criticalSection(1);
  criticalSection(2);
  postCode(PSX_POST_SELFTEST_SYSCALL);

  // 3. An event on timer 0's class and spec, armed. OpenEvent leaves it disabled (EVT-4),
  // so the EnableEvent is not optional.
  const int32_t event =
      psxOpenEvent(psxIrqEventClass(kPsxIrqTimer0), kPsxIrqEventSpec,
                   kPsxEventModeNoCallback, 0);
  if (event == -1) {
    fail();
  }
  psxEnableEvent(event);

  // DEFI-9: the same tick is reported twice, under two class families (DEFI-7). This one
  // comes from the default node, which runs first (DEFI-7a) and returns 0, so the timer
  // node still gets to claim the exception afterwards.
  const int32_t defaultEvent =
      psxOpenEvent(psxDefIntEventClass(6), kPsxDefIntEventSpec,
                   kPsxEventModeNoCallback, 0);
  if (defaultEvent == -1) {
    fail();
  }
  psxEnableEvent(defaultEvent);
  postCode(PSX_POST_SELFTEST_EVENT);

  // 4. SELF-3: mode 0x1001 is counter mode word 0x58 by RCNT-4a. StartRCnt is what
  // unmasks the source -- C0(00h) deliberately never re-enables anything (IRQ-4).
  if (psxSetRCnt(kPsxIrqTimer0, 0x100, 0x1001) == 0) {
    fail();
  }
  psxResetRCnt(kPsxIrqTimer0);
  if (psxStartRCnt(kPsxIrqTimer0) == 0) {
    fail();
  }
  postCode(PSX_POST_SELFTEST_TIMER);

  // 5. The whole chain in one observation: the timer raises an interrupt, the exception
  // entry saves the thread, the chain walk reaches the timer verifier, the verifier
  // delivers the event, and the handler acknowledges with I_STAT = ~bit so the next tick
  // can arrive. Nothing here is reachable from tests/.
  //
  // SELF-4: bounded. psxWaitEvent expresses this better and is deliberately not used --
  // it cannot fail, only hang, and a gate that hangs reports nothing.
  for (uint32_t i = 0; i < kDeliveryPollLimit; ++i) {
    if (psxTestEvent(event) != 0) {
      postCode(PSX_POST_SELFTEST_DELIVERED);
      // DEFI-9: already delivered by the same tick, so this is a test rather than a wait.
      // If it is not set, the default node either was not consulted -- a timer node
      // claimed the exception first -- or it reported the wrong class.
      if (psxTestEvent(defaultEvent) == 0) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_DEFAULT_DELIVERED);

      // 7. The device table. Proves psxDeviceFlushCache actually reaches A0(44h) --
      // a wrong vector number faults rather than failing -- and that a descriptor's
      // hook can be called from a bare address (DEV-4, DEV-7).
      g_device.name = reinterpret_cast<PsxTargetAddr>("selftest");
      g_device.init = reinterpret_cast<PsxTargetAddr>(&deviceHook);
      g_device.deinit = reinterpret_cast<PsxTargetAddr>(&deviceHook);
      g_deviceHookRan = 0;
      if (psxAddDevice(&g_device) != 1 || g_deviceHookRan == 0) {
        fail();
      }
      // DEV-5: matched by text, from a different buffer than the one registered.
      g_deviceHookRan = 0;
      if (psxRemoveDevice("selftest") != 1 || g_deviceHookRan == 0) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_DEVICE);

      // 8. The file control block table, reached through the B0 vector. FD-9 makes the
      // logic entirely portable, so this step is not about the logic: it is about the
      // two table slots being wired to the right functions and the dispatcher's calling
      // convention holding for them. A wrong slot answers with someone else's function.
      //
      // CON-7a: the LAST descriptor, not the first. Descriptors 0 and 1 are stdin and
      // stdout now, so FD-8's rejection path would not run on 0 -- and clearing its
      // flags afterwards would silently close the console.
      constexpr int32_t kSpare = kPsxFileCount - 1;
      if (callB0(0x55, kSpare) != -1 || callB0(0x54, 0) != kPsxEBadF) {
        fail();
      }
      // And the success path, so a psxGetError that returned -1 unconditionally would
      // not pass. FD-8: any non-zero flags word counts as live, open bit or not.
      psxFileTable()[kSpare].flags = 0x1000;
      psxFileTable()[kSpare].error = 0x2A;
      if (callB0(0x55, kSpare) != 0x2A) {
        fail();
      }
      psxFileTable()[kSpare].flags = 0;
      postCode(PSX_POST_SELFTEST_FILE);

      // 9. FD-2b and DEV-2a. The publication exists only at run time -- checkimage can
      // see the stores in the image but not their effect, and tests/ cannot make them
      // at all -- so this is the only layer that can check it.
      //
      // Both halves matter: a base that never got written and a size given in entries
      // rather than bytes are the two ways to get this wrong, and EVT-2 is on record as
      // the trap for the second.
      if (readWord(PSX_FILE_TABLE_PTR) !=
              reinterpret_cast<uint32_t>(psxFileTable()) ||
          readWord(PSX_FILE_TABLE_BYTES_PTR) !=
              kPsxFileCount * sizeof(PsxFileControlBlock)) {
        fail();
      }
      if (readWord(PSX_DEVICE_TABLE_PTR) !=
              reinterpret_cast<uint32_t>(psxDeviceTable()) ||
          readWord(PSX_DEVICE_TABLE_BYTES_PTR) !=
              kPsxDeviceCount * sizeof(PsxDevice)) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_TABLES);

      // 10. A file opened, written and closed through a device whose entry points run on
      // the CPU. This is the first time any dispatch out of a caller-supplied struct has
      // executed -- tests/ records those calls instead of making them (FILE-13), so the
      // casts in file_shim.cpp have never been exercised until here.
      //
      // The device is a block device on the buffered path, which is the arithmetic-heavy
      // combination: FILE-8b's division and FILE-8's position advance both run.
      g_device.name = reinterpret_cast<PsxTargetAddr>("selftest");
      g_device.flags = kPsxDeviceBlock;
      g_device.block_size = 0x80;
      g_device.init = reinterpret_cast<PsxTargetAddr>(&deviceHook);
      g_device.deinit = reinterpret_cast<PsxTargetAddr>(&deviceHook);
      g_device.open = reinterpret_cast<PsxTargetAddr>(&fileOpen);
      g_device.transfer = reinterpret_cast<PsxTargetAddr>(&fileTransfer);
      g_device.close = reinterpret_cast<PsxTargetAddr>(&fileClose);
      g_device.ioctl = reinterpret_cast<PsxTargetAddr>(&fileIoctl);
      g_device.read = reinterpret_cast<PsxTargetAddr>(&fileUnused);
      g_device.write = reinterpret_cast<PsxTargetAddr>(&fileUnused);
      if (psxAddDevice(&g_device) != 1) {
        fail();
      }

      // FILE-4b: "selftest" ends in 't', so nothing is eaten as a unit number.
      // CON-7a: 2, not 0. stdin and stdout took the two lowest slots at init, and
      // CON-5a makes that numbering a consequence worth asserting rather than relaxing.
      const int32_t fd = psxOpen("selftest:FILE", kPsxFileOpen);
      if (fd != 2 || g_seenFile != &psxFileTable()[2]) {
        fail();
      }
      // FILE-2a: the second argument is the name past the ':'. Compared by its first
      // character rather than with strcmp -- that lives in ROM (SYS-11).
      if (g_seenName == nullptr || g_seenName[0] != 'F') {
        fail();
      }

      // FILE-8: 0x200 bytes is four blocks of 0x80, and the device's 4 advances the
      // position. FILE-9: the broadcast reaches this descriptor's own ioctl first.
      if (psxWrite(fd, "0123456789abcdef", 0x200) != 4) {
        fail();
      }
      if (g_seenDirection != kPsxDeviceWrite || g_seenIoctlCmd != kPsxIoctlSync ||
          psxFileTable()[fd].length != 4 || psxFileTable()[fd].position != 4) {
        fail();
      }

      if (psxLseek(fd, 0x100, 0) != 0x100 || psxIsatty(fd) != 0) {
        fail();
      }

      // FILE-8a: the direct path is a different entry point with a different signature,
      // so the buffered write above does not cover it. Its device is a tty as well, which
      // makes psxIsatty read a real device flag rather than only the absent one.
      g_directDevice.name = reinterpret_cast<PsxTargetAddr>("direct");
      g_directDevice.flags = kPsxDeviceDirect | kPsxDeviceTty;
      g_directDevice.block_size = 1;
      g_directDevice.init = reinterpret_cast<PsxTargetAddr>(&deviceHook);
      g_directDevice.deinit = reinterpret_cast<PsxTargetAddr>(&deviceHook);
      g_directDevice.open = reinterpret_cast<PsxTargetAddr>(&fileOpen);
      g_directDevice.transfer = reinterpret_cast<PsxTargetAddr>(&fileUnused);
      g_directDevice.close = reinterpret_cast<PsxTargetAddr>(&fileClose);
      g_directDevice.ioctl = reinterpret_cast<PsxTargetAddr>(&fileIoctl);
      g_directDevice.read = reinterpret_cast<PsxTargetAddr>(&fileDirectRead);
      g_directDevice.write = reinterpret_cast<PsxTargetAddr>(&fileUnused);
      if (psxAddDevice(&g_directDevice) != 1) {
        fail();
      }
      const int32_t direct = psxOpen("direct:", kPsxFileOpen);
      if (direct != 3 || psxIsatty(direct) != 1) {
        fail();
      }
      if (psxRead(direct, nullptr, 0x30) != 0x30 || g_seenDirectLength != 0x30) {
        fail();
      }
      // FILE-8a: the device owns all three, so the kernel left them alone.
      if (psxFileTable()[direct].length != 0 || psxFileTable()[direct].position != 0) {
        fail();
      }
      if (psxClose(direct) != direct || psxRemoveDevice("direct") != 1) {
        fail();
      }
      // Two, not one: both devices share fileClose, and the direct one closed above.
      if (psxClose(fd) != fd || g_seenCloses != 2 ||
          psxFileTable()[fd].flags != 0) {
        fail();
      }
      if (psxRemoveDevice("selftest") != 1) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_FILEIO);

      // 11. CON-5: the console the boot installed, and the two descriptors it left open.
      // Everything above built its own device; this is the one the machine actually has.
      //
      // CON-5a is the point: 0 and 1 are a consequence of first fit, not an assignment,
      // so asserting the numbers is asserting that the closes and the opens happened in
      // the right order.
      if (psxFileTable()[0].flags != kPsxStdinMode ||
          psxFileTable()[1].flags != kPsxStdoutMode) {
        fail();
      }
      // CON-2a: the dummy console is a "tty" that isatty denies -- 0x01, not 0x02.
      if (psxIsatty(1) != 0) {
        fail();
      }
      // CON-2b: every entry point returns 0, so a write reports nothing written and the
      // position does not move. A caller looping until its buffer drains would hang.
      if (psxWrite(1, "hello", 5) != 0 || psxFileTable()[1].position != 0) {
        fail();
      }
      // CON-4: idempotent. Re-running it removes the console, reinstalls it, and hands
      // back the same two descriptors -- which is only true because C0(12h) clears the
      // table first (CON-6a).
      psxInitFileSystem(kPsxConsoleDummy);
      if (psxFileTable()[0].flags != kPsxStdinMode ||
          psxFileTable()[1].flags != kPsxStdoutMode) {
        fail();
      }
      // STD-5a: "idempotent" is about DESCRIPTORS. Each call also registers "cdrom" and
      // "bu" without removing either first, so the device table grows by two every time.
      // The boot's own call left three; this is the second, so five.
      if (countDevices() != 5) {
        fail();
      }
      // CON-4a: an unrecognised selector leaves no console and no standard descriptors.
      psxInitFileSystem(0x7F);
      if (psxFileTable()[0].flags != 0 || psxOpen("tty00:", 1) != -1) {
        fail();
      }
      // CON-4a took the console away and STD-5a still added its two, so the count went
      // up while the descriptors went away.
      if (countDevices() != 6) {
        fail();
      }
      // Put the machine back the way the boot left it -- except the device table, which
      // no call puts back. A fourth C0(12h) would be the last one a ten-slot table fits.
      psxInitFileSystem(kPsxConsoleDummy);
      if (countDevices() != 9) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_CONSOLE);

      // 12. CHR-3. The column is the only state in the character group, and it is what
      // makes the expansion checkable without capturing the output: on the target the
      // bytes go into the dummy console and vanish, but the column does not.
      psxResetTerminalColumn();
      psxPutchar('a');
      psxPutchar('b');
      psxPutchar('c');
      // CHR-3a: to the next multiple of eight, and the tab is never written.
      psxPutchar('\t');
      if (psxTerminalColumn() != 8) {
        fail();
      }
      // CHR-3b: the carriage return does not advance, and the newline resets.
      psxPutchar('\n');
      if (psxTerminalColumn() != 0) {
        fail();
      }
      // CHR-3a: a tab at a stop still costs a full one.
      psxPutchar('\t');
      if (psxTerminalColumn() != 8) {
        fail();
      }
      // CHR-6a: putc is not putchar -- no expansion, and the column is untouched.
      psxPutc('\t', 1);
      if (psxTerminalColumn() != 8) {
        fail();
      }
      // CHR-7: through putchar, so "ab" advances two and nothing is appended.
      psxResetTerminalColumn();
      psxPuts("ab");
      if (psxTerminalColumn() != 2) {
        fail();
      }
      // CHR-7: and a null pointer prints six characters rather than faulting.
      psxResetTerminalColumn();
      psxPuts(nullptr);
      if (psxTerminalColumn() != 6) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_STDIO);

      // 13. printf, on a CPU. Its output goes into the dummy console and vanishes, so as
      // in step 12 the column is what is checked -- plus the return value, which is the
      // one thing printf reports back (PRN-6c).
      //
      // This is also the first A-function this project has ever CALLED. Everything in
      // src/boot has been reachable only through the A0 table until now, and printf is
      // ROM-resident while this is kernel code, so it goes through the vector (SYS-11b).
      psxResetTerminalColumn();
      // PRN-6b: five characters, not C's six -- the sign counts toward the precision.
      if (callA0Printf("%.5d", -42) != 5 || psxTerminalColumn() != 5) {
        fail();
      }
      // PRN-6a: the prefix re-reads the conversion character, so this is 0X2A.
      psxResetTerminalColumn();
      if (callA0Printf("%#X", 42) != 4 || psxTerminalColumn() != 4) {
        fail();
      }
      // PRN-2a: no floating point and no %% case -- both print their own letter.
      psxResetTerminalColumn();
      if (callA0Printf("%f%%", 0) != 2 || psxTerminalColumn() != 2) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_PRINTF);

      // 14. The serial console, as far as a machine without the part allows (SIO-13a).
      //
      // C0(1Bh)'s other selector reaches A0(98h) through the vector, and its two opens
      // run the whole channel setup on a CPU: every register write SIO-5 and SIO-6
      // specify, and FILE-8 dispatching into a real device entry point with a real
      // signature rather than into CON-2's do-nothing routine.
      //
      // What this step deliberately does NOT do is write. There is no SCN2681 here, and
      // the emulator maps the window as plain memory, so the status register reads back
      // the last clock-select value setBaud wrote to the same address -- which has both
      // the receiver-ready and the overrun bits set. SIO-9a's drain then runs to its
      // 0x270F bound on every poll of SIO-10b's 999, and the write takes hours rather
      // than failing. Neither path is the driver being wrong; both need a part.
      psxInitConsole(kPsxConsoleSerial);
      {
        const PsxDevice* tty = psxFindDevice("tty");
        // SIO-3a: 0x03, where CON-2a's console is 0x01.
        if (tty == nullptr || tty->flags != 0x03) {
          fail();
        }
      }
      // SIO-3a again, from the other side: this "tty" is one, and CON-2a's is not.
      if (psxIsatty(1) != 1) {
        fail();
      }
      // CON-5a's numbering held, and SIO-5b's open bit came from the device rather than
      // from psxOpen -- which is only true if psxSerialOpen actually ran.
      if ((psxFileTable()[1].flags & 0x1000) == 0) {
        fail();
      }
      // SIO-8: an unknown command reaches the device and is refused. Safe where a write
      // is not -- FILE-11 does not broadcast, so nothing polls the absent part.
      if (psxIoctl(1, 0x1234, 0) != 0 || psxGetErrno() != kPsxEInval) {
        fail();
      }
      // Back to the console that needs no hardware, so nothing after this depends on a
      // part that is not there.
      psxInitConsole(kPsxConsoleDummy);
      postCode(PSX_POST_SELFTEST_SERIAL);

      // 15. The memory card, as far as a machine with no card allows (PROTO-11).
      //
      // Nothing here needs a card. Starting the driver arms its VBLANK node; the next
      // frame schedules the queued request and runs the machine's first step against the
      // controller port; the frame after that finds the transfer still in flight and
      // SCHED-4's watchdog abandons it. So what this proves is the whole chain on a CPU:
      // the node claims VBLANK, the scheduler picks the request up, a protocol step
      // drives real registers, and the timeout is reported as an event.
      //
      // SCHED-2b is why the poll has to be a spin rather than a wait: the tick
      // undelivers all five specs at the top of every frame, so the event is only
      // visible for one of them.
      //
      // SELF-6's warning is load-bearing here and was found the hard way: step 4 left
      // timer 0 running with a target of 0x100, so an interrupt is pending almost all
      // the time. A `syscall` taken in that state is preempted, and the timer node
      // resumes the thread without advancing EPC past it (IRQ-6b), so the syscall runs
      // again and is preempted again -- a livelock, not a crash. StartCard's critical
      // section is the first syscall after step 2, which is why nothing before this
      // noticed.
      psxStopRCnt(0);

      psxInitCard(0);
      {
        // CARD-7d: five events, because a read against a card that is really there
        // reports twice -- once to say the card is new and once to say the transfer
        // finished -- and the two are different specs.
        int32_t ev[5];
        for (int32_t i = 0; i < 5; ++i) {
          ev[i] = psxOpenEvent(static_cast<int32_t>(kPsxCardEventClass),
                               kPsxCardEventSpecs[i], kPsxEventModeNoCallback, 0);
          if (ev[i] == -1) {
            fail();
          }
          psxEnableEvent(ev[i]);
        }
        psxStartCard();

        if (psxCardRead(0x00, 0, g_cardSector) != 1) {
          fail();
        }
        // PROTO-6: a fresh card answers step 3 with the "new card" bit and the transfer
        // stops there. Not a failure -- the channel stays usable.
        if (waitForCardEvent(ev) != kPsxCardEventNewCard) {
          fail();
        }
        if (psxCardState(0) != kPsxCardPresent) {
          fail();
        }

        // CARD-8: acknowledge it, and the same read runs to the end.
        psxNewCard();
        for (const int32_t spec : kPsxCardEventSpecs) {
          psxUnDeliverEvent(static_cast<int32_t>(kPsxCardEventClass), spec);
        }
        if (psxCardRead(0x00, 0, g_cardSector) != 1) {
          fail();
        }
        if (waitForCardEvent(ev) != kPsxCardEventDone) {
          fail();
        }
        if (psxCardState(0) != kPsxCardPresent) {
          fail();
        }

        // PROTO-11a: and it has to be stopped again. StartCard left VBLANK unmasked and
        // took its acknowledge from the timer node; StopCard gives the acknowledge back,
        // which is what keeps the frames after this one survivable (CARD-7b).
        psxStopCard();
        for (int32_t i = 0; i < 5; ++i) {
          psxCloseEvent(ev[i]);
        }
      }
      postCode(PSX_POST_SELFTEST_CARD);

      // Step 15's second half, DIR-14. This used to prove only that the wait ended:
      // the request timed out and the watchdog reported it. With CARD-7d's port start in
      // place the directory load actually runs, so what it proves now is the whole path
      // -- A0(97h)'s device resolves the filename, FILE-8's dispatch reaches
      // psxCardDeviceOpen through the descriptor, DIR-6 reads the card's header and
      // directory over the transport, and the name is not found.
      {
        // STD-5b: registered by C0(12h) at boot, so finding it here is itself a check.
        psxStartCard();
        const int32_t fd = psxOpen("bu00:SELFTEST", 0x0001);
        // Mode 0x0001 has no create bit (DIR-9), so a name that is not on the card is a
        // failure rather than an allocation. Nothing is written to the card by this.
        if (fd != -1) {
          fail();
        }
        psxStopCard();
      }
      postCode(PSX_POST_SELFTEST_CARD_DIR);

      // 16. CDC-17. The first step in this project that drives a device the emulator
      // actually has, end to end, with nothing of ours standing in for the part.
      //
      // A0(95h) is synchronous and answers 1 or 0, so one call proves the whole chain:
      // A0(A2h) put two nodes on chain 0, the init unmasked and enabled every cause and
      // issued an Init, the drive raised its interrupt, CDI-4's verifier read the flag
      // register and dispatched cause 2, and CDC-11b's 0xCCC arm wrote the completion
      // state the poll was waiting on. Every one of those is a real register.
      //
      // The poll bounds it: 30000 iterations, so a drive that never answers fails in
      // milliseconds rather than hanging. What it cannot survive is running with
      // interrupts masked, which is why the init leaves its critical section before
      // issuing the command (CDC-4) -- and why 45 §3 having that backwards would have
      // shown up here and nowhere else.
      {
        // CDC-4c: A0(95h) answers 0 here and that is not a failure. Its poll is 30000
        // iterations and the drive's INT2 for an Init arrives roughly 240000 iterations
        // of a four-instruction loop later -- measured, by a throwaway step that issued
        // the command by hand with interrupts masked and timed both causes. INT3 came
        // back at once, INT2 tens of milliseconds afterwards. So the init still completes;
        // the synchronous answer just gives up before it does.
        //
        // What proves completion is therefore a published slot rather than the return
        // value: A0(7Ch) refuses while anything is running (CDC-2a), so the first call it
        // accepts is the first moment INT2's 0xCCC arm has run.
        callA0NoArgs(0xA2);
        (void)callA0NoArgs(0x95);

        uint32_t polls = 0;
        while (callA0OneArg(0x7C, asArg(const_cast<uint8_t*>(&g_cdStatus))) != 1) {
          if (++polls > kDeliveryPollLimit) {
            fail();
          }
        }
        // And the second one it accepts is the first moment INT3 has stored the status
        // byte and taken the driver back to idle.
        g_cdStatus = kCdStatusUnset;
        polls = 0;
        while (callA0OneArg(0x7C, asArg(const_cast<uint8_t*>(&g_cdStatus))) != 1) {
          if (++polls > kDeliveryPollLimit) {
            fail();
          }
        }
        // The second GetStat is now outstanding, and this waits for ITS interrupt rather
        // than issuing a third -- step 17 found out the hard way why that matters.
        // A0(A3h) below removes the node that acknowledges the drive, and A0(95h) left
        // I_MASK bit 2 set: an interrupt arriving after the node is gone is never
        // acknowledged, so it is taken before every instruction forever and SELF-6's
        // trap stops the next `syscall` retiring. Nothing posts, so it reads as a hang
        // in whatever ran next.
        polls = 0;
        while (g_cdStatus == kCdStatusUnset) {
          if (++polls > kDeliveryPollLimit) {
            fail();
          }
        }
        // Leave the chain as it was found: CDI-3 makes a second enqueue additive.
        callA0NoArgs(0xA3);
        // And leave the drive unable to interrupt, which the dequeue alone does not.
        // A0(95h) unmasked I_STAT bits 2 and 3 and CDI-6's acknowledge lives in the node
        // just removed, so a later interrupt from the drive would never be acknowledged
        // -- and an unacknowledged source is taken before every instruction forever,
        // which SELF-6's trap turns into a `syscall` that cannot retire. Nothing posts,
        // so it reads as a hang in whatever ran next. Step 17 found it twice.
        //
        // A0(95h) unmasks both again, which is why step 17 can still use the drive.
        *reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + PSX_IRQ_MASK_OFF) &=
            ~static_cast<uint32_t>(PSX_IRQ_CD | PSX_IRQ_CD_DMA);
      }
      postCode(PSX_POST_SELFTEST_CDROM);

      // 17. CDF-20a. The whole file system against a real drive and a real disc, with
      // every wait in the step bounded -- which is why it does not go through A0(54h).
      //
      // A0(54h) polls A0(95h) until it answers non-zero, and on this emulator that loop
      // does not converge in any useful time (docs/emulator-harness.md 5a-ii): each call
      // re-issues Init, and the drive's INT2 lands about 240000 iterations later while
      // the poll gives up at 30000, so a call almost never sees its own completion. The
      // step therefore assembles A0(54h) out of its parts and uses CDC-4c's rule for the
      // one wait that matters -- the first command the driver ACCEPTS is the first proof
      // the Init has completed.
      //
      // What this proves that tests/test_cdrom_fs.cpp cannot: A0(96h)'s descriptor
      // reaches FILE-8's dispatch, A0(A5h)'s BCD address is one the drive accepts,
      // CDF-6's parse runs against an image a standard tool would also accept, and
      // CDC-7's driver-transferred read lands 0x800 bytes in RAM by DMA.
      {
        // A0(96h): nothing in the reference calls this, so the self-test is standing in
        // for the software that would (CDF-17).
        // STD-5b: "cdrom" is already registered -- C0(12h) does it, which is CDF-17's
        // correction. The step opening a file through it is what proves that.

        // The five events, and the chain nodes step 16 removed. Only psxCdFsOpenEvents
        // writes the file system's own handle array, and the reference's only route to
        // it is A0(54h) -- hence the indirect call rather than a slot.
        callRomFunction(reinterpret_cast<const void*>(&psxCdFsOpenEvents));

        // The driver, the bounded way. A0(95h)'s own answer is discarded for CDC-4c's
        // reason; what proves the Init landed is A0(7Ch) being accepted at all, since
        // CDC-2a refuses every command while the token is not idle.
        (void)callA0NoArgs(0x95);
        // The marker goes in BEFORE the command is issued, not after: INT3 answers a
        // GetStat almost at once (CDC-4c), so a marker written after the accepted call
        // can land on top of the byte it is waiting for and the wait never ends.
        g_cdStatus = kCdStatusUnset;
        uint32_t polls = 0;
        while (callA0OneArg(0x7C, asArg(const_cast<uint8_t*>(&g_cdStatus))) != 1) {
          if (++polls > kDeliveryPollLimit) {
            fail();
          }
        }
        // Then its own INT3, so the driver is idle before anything else asks for it.
        polls = 0;
        while (g_cdStatus == kCdStatusUnset) {
          if (++polls > kDeliveryPollLimit) {
            fail();
          }
        }

        // A0(54h)'s last act, which open would only repeat if the drive reported an open
        // shell -- and CDF-4a means a drive that answers normally does not.
        if (callRomFunction(reinterpret_cast<const void*>(&psxCdLoadVolume)) != 1) {
          fail();
        }

        const int32_t fd = psxOpen("cdrom:SYSTEM.CNF;1", 0x0001);
        if (fd < 0) {
          fail();
        }
        // CDF-13: the transfer is a whole sector and the count is clamped to the file,
        // so a 23-byte file read with a 0x800-byte request answers 23 -- and the rest of
        // the sector really did arrive.
        const int32_t moved = psxRead(fd, g_cdSector, kPsxCdSectorBytes);
        if (moved != kSystemCnfBytes) {
          fail();
        }
        // CDF-19a: the sector arrived by DMA, which writes RAM and not the cache, so
        // the check reads it through the uncached alias. A cached read here sees the
        // zeroes the kernel's own .bss clear left in the line.
        const volatile uint8_t* got = reinterpret_cast<const volatile uint8_t*>(
            PSX_KSEG1_BASE | reinterpret_cast<uint32_t>(g_cdSector));
        if (got[0] != 'B' || got[1] != 'O' || got[2] != 'O' || got[3] != 'T') {
          fail();
        }
        // CDF-12: the DEVICE's close returns 0 without looking at anything; FILE-6a's
        // close answers the descriptor. So this checks the file layer around it.
        if (psxClose(fd) != fd) {
          fail();
        }
        // A0(56h) closes the five events and takes the chain nodes back off. It also
        // enters a critical section it never leaves (CDF-16), which is why nothing but
        // the pass and the halt follows it.
        callA0NoArgs(0x56);
      }
      postCode(PSX_POST_SELFTEST_CDROM_FS);

      // 18. STD-8a. exit, which in the reference does not come back: it ends in A0(3Ah),
      // whose table entry is the thunk that calls A0(3Ah) (HEAP-9). Ours keeps that slot
      // on the unimplemented stub, so the call returns and so does psxExit -- which is
      // what makes this a step at all.
      //
      // gets is NOT here and cannot be: the dummy console's read reports zero bytes, so
      // CHR-6's getchar answers the same value forever and STD-2's loop never sees a
      // newline. It is host-tested against a scripted read instead (STD-8).
      {
        const int32_t spare = psxOpen("tty00:", 3);
        if (spare < 2) {
          fail();
        }
        psxExit(0x2A);
        // STD-3: sixteen closes by number, then C0(1Bh) again -- so the spare is gone and
        // the two standard descriptors are back.
        if (psxFileTable()[spare].flags != 0) {
          fail();
        }
        if (psxFileTable()[0].flags != kPsxStdinMode ||
            psxFileTable()[1].flags != kPsxStdoutMode) {
          fail();
        }
      }
      postCode(PSX_POST_SELFTEST_EXIT);

      // 19. PAD-10: the controller pad, as far as a machine with nothing plugged into it
      // allows -- which is further than it sounds. InitPad zeroes both buffers, StartPad
      // puts the shared node back on chain 2, and from then on every frame interrupt
      // runs PAD-6's poll against the real SIO registers.
      //
      // The observable is that a buffer stopped being zero. Both outcomes write: a
      // device that answers leaves 0 in buf[0] and its identifier in buf[1], and one that
      // does not leaves 0xFF in buf[0] after PAD-6b's 81 polls. Zero in both is the state
      // InitPad left, so seeing anything else proves the pad half of the node ran.
      //
      // PAD-2 is what makes this cheap: the node, the chain registration and the VBLANK
      // acknowledge are all step 15's, already proven. What is new is the poll.
      {
        psxInitPad(const_cast<uint8_t*>(g_padBuffer[0]), kPsxPadBufferBytes,
                   const_cast<uint8_t*>(g_padBuffer[1]), kPsxPadBufferBytes);
        psxStartPad();

        uint32_t polls = 0;
        while ((g_padBuffer[0][0] | g_padBuffer[0][1]) == 0) {
          if (++polls >= kCardPollLimit) {
            fail();
          }
        }
        // PAD-2e: this leaves the enable flag set, which is the reference's behaviour and
        // harmless here because nothing registers the node again.
        psxStopPad();
      }
      postCode(PSX_POST_SELFTEST_PAD);

      // 20. GPU-10. Six of the nine: A0(48h), A0(49h) and A0(4Dh)'s register accesses,
      // both of A0(4Eh)'s shapes, and both transfer paths. A0(46h) and A0(4Ah) run on
      // every boot from the boot screen (SCR-4), which leaves A0(4Ch)'s abort.
      //
      // The step itself is in src/boot/gpu_self_test.cpp (SELF-10), which is why this is
      // one call: it is ROM-resident, so it has room the relocated kernel does not. The
      // buffer it borrows is step 17's sector, finished with since, because the DMA needs
      // a source in RAM and this file has no spare .bss to be one.
      if (g_gpuStep(reinterpret_cast<uint32_t*>(const_cast<uint8_t*>(g_cdSector))) != 0) {
        fail();
      }
      postCode(PSX_POST_SELFTEST_GPU);

      // 21. SELF-9: the A-function library, reached the way software reaches it.
      //
      // Every one of these is host-tested already, so this step is not about the logic.
      // It is about the three things tests/ cannot see: that the slot holds the function,
      // that the function is ROM-resident and reachable through the vector, and that the
      // calling convention survives the round trip. SELF-8 proved the shape for one
      // A-function; this widens it to the six library groups.
      {
        // MEM-1. memset, then memcmp against what memcpy put there.
        callA0Three(0x2B, asArg(g_libScratch), 'A', 8);
        if (g_libScratch[0] != 'A' || g_libScratch[7] != 'A') {
          fail();
        }
        callA0Three(0x2A, asArg(g_libScratch + 8), asArg(g_libScratch), 8);
        if (callA0Three(0x2D, asArg(g_libScratch), asArg(g_libScratch + 8), 8) != 0) {
          fail();
        }
        // MEM-1: bzero, and memchr over what is left.
        callA0Two(0x28, asArg(g_libScratch), 4);
        if (g_libScratch[0] != 0 || g_libScratch[4] != 'A') {
          fail();
        }
        if (callA0Three(0x2E, asArg(g_libScratch), 'A', 8) !=
            static_cast<int32_t>(asArg(g_libScratch + 4))) {
          fail();
        }

        // STR-1. strcpy, strcat, strlen, strcmp, strchr.
        callA0Two(0x19, asArg(g_libScratch), asArg("abc"));
        callA0Two(0x15, asArg(g_libScratch), asArg("de"));
        if (callA0OneArg(0x1B, asArg(g_libScratch)) != 5) {
          fail();
        }
        if (callA0Two(0x17, asArg(g_libScratch), asArg("abcde")) != 0) {
          fail();
        }
        if (callA0Two(0x1E, asArg(g_libScratch), 'c') !=
            static_cast<int32_t>(asArg(g_libScratch + 2))) {
          fail();
        }

        // CVT-1. atoi, strtol with a base, abs, and the two case conversions.
        // STR-9: the only string function with state of its own in kernel RAM, which is
        // what makes it worth a slot here rather than leaving the group's sample at five.
        // tests/ owns the tokenising; what only a CPU shows is a ROM-resident function
        // reaching its own .bss at the relocated kernel's addresses.
        //
        // It leaves the saved position set, so on this build a program whose *first*
        // strtok call passes null continues this token rather than answering null
        // (STR-9c). Harmless, gated, and the same shape as InitHeap's and the card
        // state's -- but it is a difference between the two configurations.
        const int32_t token = callA0Two(0x23, asArg("a,b"), asArg(","));
        if (token == 0 || *reinterpret_cast<const volatile char*>(token) != 'a') {
          fail();
        }

        if (callA0OneArg(0x10, asArg("123")) != 123) {
          fail();
        }
        if (callA0Three(0x0D, asArg("ff"), 0, 16) != 255) {
          fail();
        }
        if (callA0OneArg(0x0E, static_cast<uint32_t>(-5)) != 5) {
          fail();
        }
        if (callA0OneArg(0x25, 'a') != 'A' || callA0OneArg(0x26, 'Z') != 'z') {
          fail();
        }

        // HEAP-1. Nothing else in the image calls InitHeap, so this region is the whole
        // heap and qsort's scratch allocation below depends on it.
        callA0Two(0x39, asArg(g_libHeap), sizeof(g_libHeap));
        const int32_t block = callA0OneArg(0x33, 16);
        if (block == 0) {
          fail();
        }
        callA0OneArg(0x34, static_cast<uint32_t>(block));
        const int32_t zeroed = callA0Two(0x37, 4, 4);
        if (zeroed == 0 || *reinterpret_cast<const uint32_t*>(zeroed) != 0) {
          fail();
        }
        callA0OneArg(0x34, static_cast<uint32_t>(zeroed));

        // RAND-1. The same seed twice has to give the same first value.
        callA0OneArg(0x30, 1);
        const int32_t first = callA0NoArgs(0x2F);
        callA0OneArg(0x30, 1);
        if (callA0NoArgs(0x2F) != first) {
          fail();
        }

        // SORT-1. qsort allocates its scratch from the heap InitHeap just built, and
        // calls back into kernel-resident code through a register.
        g_libSort[0] = 4;
        g_libSort[1] = 1;
        g_libSort[2] = 3;
        g_libSort[3] = 0;
        g_libSort[4] = 2;
        callA0Four(0x31, asArg(g_libSort), 5, sizeof(g_libSort[0]),
                   asArg(reinterpret_cast<const void*>(&compareInts)));
        for (int32_t i = 0; i < 5; ++i) {
          if (g_libSort[i] != i) {
            fail();
          }
        }
      }
      postCode(PSX_POST_SELFTEST_LIBRARY);

      // 22. ALIAS-6: the slots that publish something already reachable another way.
      //
      // checkimage pins which function each of these slots holds, so the logic and the
      // wiring are both covered at build time. What no build-time check can see is that
      // installA0Table actually copied the master into RAM at these numbers, and that the
      // dispatcher reaches them -- the SELF-9-shaped gap, one table further along.
      {
        // ALIAS-1: seventeen slots that must hold real code after the install. Comparing
        // against the two stubs rather than against the expected addresses is deliberate:
        // the addresses are checkimage's job, and duplicating them here would mean a
        // linker change had to be made in two places to stay true.
        const uint32_t* const a0_table = reinterpret_cast<const uint32_t*>(PSX_A0_TABLE);
        const uint32_t stub = asArg(reinterpret_cast<const void*>(&syscallUnimplemented));
        const uint32_t noop = asArg(reinterpret_cast<const void*>(&syscallNoOp));
        for (int32_t slot = 0x5B; slot <= 0x6F; ++slot) {
          const uint32_t entry = a0_table[slot];
          if (entry == stub || entry == noop || entry == 0) {
            fail();
          }
        }
        // ALIAS-4a: and the neighbours on either side must still be the no-op, so a table
        // shifted by one slot fails here instead of passing.
        if (a0_table[0x5A] != noop || a0_table[0x73] != noop) {
          fail();
        }

        // ALIAS-2: A0(6Fh) through the vector. The block carries a non-zero error in and
        // must not carry one out.
        g_aliasBlock.error = -1;
        if (callA0OneArg(0x6F, asArg(&g_aliasBlock)) != 0 || g_aliasBlock.error != 0) {
          fail();
        }

        // ALIAS-3: C0(13h). Closing stdin first is what makes this a test rather than a
        // no-op: if the slot still held a stub, descriptor 0 would stay free and the
        // open below would take it. A working slot reopens both, so the next free
        // descriptor is 2.
        //
        // isatty is not the check, deliberately. Step 18's exit put the dummy console
        // back and its flags say "not a tty" (CON-2), so isatty answers 0 here whether
        // the descriptors were reopened or not.
        psxClose(0);
        callC0NoArgs(0x13);
        const int32_t spare = psxOpen("tty00:", kPsxStdinMode);

        // SINF-5: and [0x60], which src/boot/reset.S writes on the cold path (SINF-4) and
        // nothing else in this project used to write at all. Read straight rather than
        // through A0(B4h) -- the function's fifteen arms are host-tested and its slot is
        // pinned, so the boot's store is the only part no other layer sees.
        //
        // Sharing the branch with the descriptor check above is not tidiness: TAIL-9
        // leaves the kernel about fifty bytes short of the heap, and a second `fail()`
        // arm here does not fit in them.
        if (spare != 2 || *reinterpret_cast<volatile const uint32_t*>(
                              PSX_KSEG1_BASE + PSX_RAM_MEGABYTES_ADDR) !=
                              PSX_RAM_MEGABYTES_VALUE) {
          fail();
        }
        psxClose(spare);
      }
      postCode(PSX_POST_SELFTEST_ALIASES);

      postCode(PSX_POST_SELFTEST_PASSED);
      return;
    }
  }
  fail();
}

}  // namespace psx

#endif  // PSX_SELF_TEST
