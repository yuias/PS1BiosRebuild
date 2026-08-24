// The boot tail: SYSTEM.CNF, the kernel table setup, and the launch.
//
// Implements docs/spec/46-boot-tail.md, TAIL-1 through TAIL-14 and TAIL-16.
//
// ROM-resident, like the reference's (it survives the kernel being re-set-up under
// it, and the warm path re-relocates the kernel entirely). Kernel services are
// reached through the vectors, exactly as the reference's thunks do; ROM neighbours
// -- the loader, printf, setjmp, the parser, the CD re-arms -- are direct calls.

#include <psx/boot_tail.hpp>

#include <psx/boot_shell.hpp>
#include <psx/cdrom.hpp>
#include <psx/cdrom_cmd.hpp>
#include <psx/cdrom_fs.hpp>
#include <psx/console_ring.hpp>
#include <psx/event.hpp>
#include <psx/hardware.inc>
#include <psx/loader.hpp>
#include <psx/mem.hpp>
#include <psx/printf.hpp>
#include <psx/rom_section.hpp>
#include <psx/setjmp.hpp>
#include <psx/string.hpp>
#include <psx/system_cnf.hpp>
#include <psx/thread.hpp>

PSX_ROM_UNIT

// src/boot/post.S.
extern "C" void postCode(uint32_t code);

// TAIL-9 publishes byte counts the reference's allocators compute from these.
static_assert(sizeof(PsxEventDescriptor) == 0x1C,
              "the published event table size would not be the reference's");
static_assert(sizeof(PsxThreadControlBlock) == 0xC0,
              "the published TCB table size would not be the reference's");

namespace {

// TAIL-11's wording rule: the reference's diagnostics, their argument lists, our
// words. The stack line's size conversion has no letter, deliberately (TAIL-11):
// the reference passes s_size to a "%08)" and never prints it, and spec 25's printf
// defines a letterless spec as printing its own letter.
const char kBanner[] = "tail: boot loader\n";
const char kSetupFile[] = "tail: setup file %s\n";
const char kBootFile[] = "tail: boot file %s\n";
const char kExecLine[] = "tail: pc %08x text %08x +%08x\n";
const char kStackLine[] = "tail: stack %08x size %08)\n";
const char kEndLine[] = "tail: the program returned\n";
const char kCnfName[] = "cdrom:SYSTEM.CNF;1";
const char kDefaultBootFile[] = "cdrom:PSX.EXE;1";

// TAIL-6: one byte over the read bound, because the reference NUL-terminates at
// buffer + n and a full read has n == 0x800. Its own store lands on the kernel data
// after its buffer; giving the byte a home is HEAP-0's line between an observable
// result and a stray write.
char g_cnfBuffer[kPsxCnfBufferBytes + 1];

// TAIL-11: the boot's own header, separate from A0(51h)'s (the reference keeps them
// apart too).
PsxExecHeader g_header;

// TAIL-5: the init wait's bound and sentinel, the self-test's own (step 17). The
// limit is minutes of emulated time -- a drive that has not answered by then is not
// going to, and POST 0x0F beats a silent hang.
constexpr uint32_t kCdInitPollLimit = 1u << 20;
constexpr uint8_t kCdInitStatusMarker = 0xA5;

void writeWord(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(PSX_KSEG1_BASE + address) = value;
}

// TAIL-4: POST 0x0F and no progress, which is all the reference's SystemError hang
// amounts to -- A0(A1h) is self-calling, so its letter and code never surface.
[[noreturn]] void bootStop() {
  postCode(PSX_POST_BOOT_ERROR);
  for (;;) {
  }
}

// -- Vector calls (SELF-9a's rules; the reference reaches all of these through its
// -- own sixteen-byte thunks) -----------------------------------------------------

void vectorSysInitMemory(uint32_t base, int32_t size) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = 0x08;
  register uint32_t a0 __asm__("$4") = base;
  register int32_t a1 __asm__("$5") = size;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

void* vectorKernelMalloc(int32_t n) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x00;
  register int32_t a0 __asm__("$4") = n;
  register void* result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

// The three re-registrations, one C0 slot each (TAIL-9). Priority 0 for all three:
// the reference passes chain numbers here, ours is specs 13/14/19's arrangement.
void vectorC0(int32_t slot) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_C0;
  register int32_t number __asm__("$9") = slot;
  register int32_t a0 __asm__("$4") = 0;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
}

// LOAD-6b's shape with $a0 = 1.
void enterCriticalSection() {
  register int32_t a0 __asm__("$4") = 1;
  __asm__ volatile("syscall" : : "r"(a0) : "$2", "memory");
}

// -- TAIL-9: the kernel's tables come from the kernel heap -------------------------

void kernelSetup() {
  // Ours, not the reference's: the carve empties the chain table, and an interrupt
  // taken before the re-registration below would walk a table being replaced.
  enterCriticalSection();
  vectorSysInitMemory(PSX_KSEG1_BASE + 0xE000, 0x2000);

  // The exception chain table: four chains, zeroed empty.
  void* chains = vectorKernelMalloc(PSX_EXC_CHAIN_TABLE_BYTES);
  psxBzero(chains, PSX_EXC_CHAIN_TABLE_BYTES);
  writeWord(PSX_EXC_CHAIN_TABLE_PTR, reinterpret_cast<uint32_t>(chains));
  writeWord(PSX_EXC_CHAIN_TABLE_BYTES_PTR, PSX_EXC_CHAIN_TABLE_BYTES);

  // The event table. Status words only, as the reference: a descriptor's other
  // fields keep whatever was there, which is EVT's reuse behaviour one table over.
  const uint32_t events = psxBootConfig[kPsxCnfEvents];
  const uint32_t event_bytes = events * sizeof(PsxEventDescriptor);
  auto* event_table =
      static_cast<PsxEventDescriptor*>(vectorKernelMalloc(event_bytes));
  writeWord(PSX_EVENT_TABLE_PTR, reinterpret_cast<uint32_t>(event_table));
  writeWord(PSX_EVENT_TABLE_BYTES_PTR, event_bytes);
  for (uint32_t i = 0; i < events; i += 1) {
    event_table[i].status = kPsxEventFree;
  }

  // The process control block and the TCB table. The two byte counts go out before
  // the allocations, as the reference's does; no allocation is checked, also as the
  // reference's (an absurd SYSTEM.CNF gets the same absurd result).
  const uint32_t tcbs = psxBootConfig[kPsxCnfTcbs];
  const uint32_t tcb_bytes = tcbs * sizeof(PsxThreadControlBlock);
  writeWord(PSX_EXC_PCB_BYTES_PTR, 4);
  writeWord(PSX_THREAD_TABLE_BYTES_PTR, tcb_bytes);
  auto* pcb = static_cast<uint32_t*>(vectorKernelMalloc(4));
  auto* tcb_table =
      static_cast<PsxThreadControlBlock*>(vectorKernelMalloc(tcb_bytes));
  psxBzero(pcb, 4);
  psxBzero(tcb_table, static_cast<int32_t>(tcb_bytes));
  for (uint32_t i = 0; i < tcbs; i += 1) {
    tcb_table[i].status = kPsxThreadFree;  // THR-6: free is 0x1000, not zero.
  }
  tcb_table[0].status = kPsxThreadAllocated;
  pcb[0] = reinterpret_cast<uint32_t>(&tcb_table[0]);
  writeWord(PSX_EXC_PCB_PTR, reinterpret_cast<uint32_t>(pcb));
  writeWord(PSX_THREAD_TABLE_PTR, reinterpret_cast<uint32_t>(tcb_table));

  // What survives the wipe is what gets re-registered: the syscall node, the timer
  // and VBLANK nodes, the default interrupt node (that order -- DEFI-7a), then the
  // CD's two chain nodes and its five events -- psxCdFsOpenEvents is the reference's
  // cdEvents() whole: it enqueues the nodes itself and ends in the unpaired
  // ExitCriticalSection, which is what re-enables interrupts here.
  vectorC0(0x01);
  vectorC0(0x00);
  vectorC0(0x0C);
  psxCdFsOpenEvents();
}

// -- TAIL-6: the disc's configuration ----------------------------------------------

void applyDefaults() {
  psxBootConfig[kPsxCnfTcbs] = kPsxCnfDefaultTcbs;
  psxBootConfig[kPsxCnfEvents] = kPsxCnfDefaultEvents;
  psxBootConfig[kPsxCnfStackTop] = kPsxCnfDefaultStackTop;
  psxStrcpy(psxBootName, kDefaultBootFile);
}

void readConfig() {
  if (psxSetjmp(psxIoAbortBuf) != 0) {  // the reference's 0x387
    bootStop();
  }
  const int32_t fd = psxVectorOpen(kCnfName, 1);
  if (fd >= 0) {
    psxPrintf(kSetupFile, kCnfName);
    if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x38F
      bootStop();
    }
    const int32_t n = psxVectorRead(fd, g_cnfBuffer, kPsxCnfBufferBytes);
    // The reference takes this path for any non-zero return. A negative one would
    // put its terminator below the buffer and parse a stale one; that stray store
    // is HEAP-0's line, so a failed read takes the defaults here instead.
    if (n > 0) {
      g_cnfBuffer[n] = '\0';
      psxVectorClose(fd);
      if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x390
        bootStop();
      }
      psxParseSystemCnf(g_cnfBuffer, psxBootConfig, psxBootName,
                        reinterpret_cast<char*>(PSX_BOOT_ARGUMENT_ADDR));
      return;
    }
    // TAIL-6: a zero-byte read leaves the argument at 0x180 alone, and leaks fd --
    // the reference closes only on the parse path.
  } else {
    if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x391
      bootStop();
    }
    *reinterpret_cast<volatile char*>(PSX_BOOT_ARGUMENT_ADDR) = '\0';
  }
  applyDefaults();
}

// -- TAIL-10: nothing of the previous program survives ------------------------------

void clearUserRam() {
  uint32_t sp;
  __asm__ volatile("move %0, $sp" : "=r"(sp));
  auto* cursor = reinterpret_cast<volatile uint32_t*>(PSX_KSEG1_BASE + 0x10000);
  auto* end = reinterpret_cast<volatile uint32_t*>(sp | PSX_KSEG1_BASE);
  while (cursor != end) {
    *cursor = 0;
    cursor += 1;
  }
}

// -- TAIL-11, TAIL-12: the launch ---------------------------------------------------

[[noreturn]] void launch() {
  // Direct calls: the reference jals the loader's addresses rather than its slots.
  if (psxLoad(psxBootName, &g_header) == 0) {
    bootStop();  // the reference's 0x38A
  }
  psxPrintf(kExecLine, g_header.pc0, g_header.text_addr, g_header.text_size);
  // The stack patch is what makes SYSTEM.CNF's STACK mean anything (LOAD-5).
  g_header.stack_addr = psxBootConfig[kPsxCnfStackTop];
  g_header.stack_size = 0;
  psxPrintf(kStackLine, g_header.stack_addr, g_header.stack_size);
  // The reference's Exec wrapper, its dead CD handshake omitted (TAIL-11): the
  // program is entered inside a critical section, and enabling interrupts is its
  // own job.
  psxVectorExitCriticalSection();
  enterCriticalSection();
  psxExec(&g_header, 1, 0);
  psxPrintf(kEndLine);
  bootStop();  // 0x38C: returning is an error (TAIL-12)
}

}  // namespace

extern "C" {

// TAIL-16: A0(51h)'s fallback target. LOAD-6e carried an empty placeholder until
// the writer of the reference's word was found (docs/analysis/61 §3).
const char* psxBootFileName() { return psxBootName; }

// -- The four A0 slots (TAIL-13, TAIL-14; TAIL-15 is warm_boot.S) -------------------

void psxSetConf(uint32_t events, uint32_t tcbs, uint32_t stack_top) {
  psxBootConfig[kPsxCnfEvents] = events;
  psxBootConfig[kPsxCnfTcbs] = tcbs;
  psxBootConfig[kPsxCnfStackTop] = stack_top;
  kernelSetup();
}

void psxGetConf(uint32_t* events, uint32_t* tcbs, uint32_t* stack_top) {
  *events = psxBootConfig[kPsxCnfEvents];
  *tcbs = psxBootConfig[kPsxCnfTcbs];
  *stack_top = psxBootConfig[kPsxCnfStackTop];
}

void psxSetMem(uint32_t megabytes) {
  auto* ram_size = reinterpret_cast<volatile uint32_t*>(PSX_MEMCTL_BASE +
                                                        PSX_MEMCTL_RAM_SIZE_OFF);
  const uint32_t cleared = *ram_size & ~static_cast<uint32_t>(0x700);
  if (megabytes == 2) {
    *ram_size = cleared;
  } else if (megabytes == 8) {
    *ram_size = cleared | 0x300;
  } else {
    // TAIL-14: refused, and nothing changes -- no register write, no [0x60] store,
    // no return value.
    psxPrintf("setmem: 2 or 8 MB only\n");
    return;
  }
  writeWord(PSX_RAM_MEGABYTES_ADDR, megabytes);
  psxPrintf("setmem: %d MB\n", megabytes);
}

// -- TAIL-1: the tail itself ---------------------------------------------------------

[[noreturn]] void psxBootTail(uint32_t warm) {
  // Each arm is a fresh setjmp on the ioabort buffer, in this frame, which lives
  // until Exec (ABORT-4a). The stage numbers in comments are the reference's; all
  // of them surface as POST 0x0F (TAIL-4).
  if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x385
    bootStop();
  }
  postCode(PSX_POST_TAIL_ENTERED);
  // TAIL-2, SHELL-1: the reference copies its shell out of ROM and calls it here. Ours
  // reproduces the one thing that shell owes the boot -- it does not come back until the
  // drive reports a disc. Everything below this line may therefore assume one, which is
  // the assumption the reference's own ordering has always made (TAIL-5a).
  psxBootShell();
  postCode(PSX_POST_TAIL_SHELL_DONE);
  // TAIL-5: the reference calls A0(54h) here. But A0(54h)'s completion poll re-issues
  // Init on every retry, and from a cold drive on this emulator that never converges
  // (docs/emulator-harness.md §5a-ii). So the tail assembles A0(54h) out of its parts,
  // exactly as the self-test's step 17 does: one discarded Init, and CDC-4c's rule --
  // the first command the driver ACCEPTS is the first proof the Init completed. On the
  // console both shapes converge; the drive ends in the same state.
  //
  // SHELL-3: A0(54h)'s other load-bearing half, psxCdFsOpenEvents -- the events, the
  // nodes, and the unpaired ExitCriticalSection (CDF-13) that turns interrupts on -- has
  // already run, in the shell above. Calling it again here would open five more event
  // descriptors and lose the first five (CDF-18c). kernelSetup's call further down is a
  // different matter: it re-opens them because it has just re-carved the table they
  // lived in.
  //
  // TAIL-3: the two PIO probes are not performed at all.
  (void)psxCdInitDriver();
  {
    volatile uint8_t status = kCdInitStatusMarker;
    uint32_t polls = 0;
    while (psxCdAsyncGetStatus(const_cast<uint8_t*>(&status)) != 1) {
      if (++polls > kCdInitPollLimit) {
        bootStop();
      }
    }
    // Its INT3 too, so the driver is idle before the CNF open asks for it.
    polls = 0;
    while (status == kCdInitStatusMarker) {
      if (++polls > kCdInitPollLimit) {
        bootStop();
      }
    }
  }
  // A0(54h)'s last act. The result is not examined: a drive with no readable disc
  // fails here, the CNF open then fails, and the default boot file's load turns
  // that into the reference's own ending -- POST 0x0F.
  (void)psxCdLoadVolume();
  psxPrintf(kBanner);
  if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x386
    bootStop();
  }
  postCode(PSX_POST_TAIL_CONFIG);
  if (warm == 0) {
    readConfig();
  }
  if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x388
    bootStop();
  }
  kernelSetup();
  psxPrintf(kBootFile, psxBootName);
  if (psxSetjmp(psxIoAbortBuf) != 0) {  // 0x389
    bootStop();
  }
  clearUserRam();
  launch();
}

}  // extern "C"
