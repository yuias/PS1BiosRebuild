// The CD-ROM file system's target-only calls, ROM side.
//
// Implements docs/spec/39-cdrom-file-system.md, CDF-19.
//
// SYS-11a: ROM-resident, and it has to be. src/boot/cdrom_fs.cpp calls into this, and a
// `jal` cannot cross between ROM and the relocated kernel -- putting these in a kernel
// shim would reintroduce exactly the fault SYS-11 exists to catch.
//
// Eleven thunks and nothing else. This group issues no command and touches no register:
// its whole target surface is other people's vectors, which is what leaves everything in
// cdrom_fs.cpp host-testable against a synthetic ISO image.
//
// The reference's own thunks for these sit at 0xBFC0D950-0xBFC0DC40 and take the same
// route through the same vectors (SYS-11b).

#include <psx/cdrom_fs.hpp>

#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

// $t0 and $t1 are the dispatcher's scratch (SYS-4), and it ends in `jr`, so $ra is ours
// to lose. Everything else the callee may touch is named on each call below.

extern "C" {

// -- Group 2's three asynchronous commands, A0(78h), A0(7Eh), A0(7Ch) -----------------

int32_t psxRomCdAsyncSeek(const uint8_t* msf) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x78;
  register const uint8_t* a0 __asm__("$4") = msf;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

int32_t psxRomCdAsyncRead(int32_t count, void* dest, int32_t mode) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x7E;
  register int32_t a0 __asm__("$4") = count;
  register void* a1 __asm__("$5") = dest;
  register int32_t a2 __asm__("$6") = mode;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1), "+r"(a2)
                   : [vector] "r"(vector)
                   : "$3", "$7", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25",
                     "$31", "memory");
  return result;
}

int32_t psxRomCdAsyncGetStatus(uint8_t* status) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x7C;
  register uint8_t* a0 __asm__("$4") = status;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

int32_t psxRomCdInitDriver() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0x95;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
  return result;
}

// -- Group 1's two chain-node calls, A0(A2h) and A0(A3h) ------------------------------

void psxRomCdFsEnqueueIntr() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0xA2;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

void psxRomCdFsDequeueIntr() {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0xA3;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$4", "$5", "$6", "$7", "$10", "$11", "$12", "$13",
                     "$14", "$15", "$24", "$25", "$31", "memory");
}

// -- The four event calls, B0(08h), B0(0Ch), B0(09h), B0(0Bh) -------------------------

int32_t psxRomCdFsOpenEvent(int32_t class_, int32_t spec) {
  // CDF-16: mode 0x2000 is marking rather than callback, so everything above polls
  // TestEvent, and the fourth argument is unused.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x08;
  register int32_t a0 __asm__("$4") = class_;
  register int32_t a1 __asm__("$5") = spec;
  register int32_t a2 __asm__("$6") = 0x2000;
  register int32_t a3 __asm__("$7") = 0;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3)
                   : [vector] "r"(vector)
                   : "$3", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "$31",
                     "memory");
  return result;
}

void psxRomCdFsEnableEvent(int32_t handle) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x0C;
  register int32_t a0 __asm__("$4") = handle;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
}

void psxRomCdFsCloseEvent(int32_t handle) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x09;
  register int32_t a0 __asm__("$4") = handle;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14",
                     "$15", "$24", "$25", "$31", "memory");
}

int32_t psxRomCdFsTestEvent(int32_t handle) {
  register uint32_t vector __asm__("$8") = PSX_VECTOR_B0;
  register int32_t number __asm__("$9") = 0x0B;
  register int32_t a0 __asm__("$4") = handle;
  register int32_t result __asm__("$2");
  __asm__ volatile("jalr %[vector]"
                   : "=r"(result), "+r"(vector), "+r"(number), "+r"(a0)
                   : [vector] "r"(vector)
                   : "$3", "$5", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
  return result;
}

// -- CDF-3: the diagnostic, A0(A1h) ---------------------------------------------------

void psxRomCdFsSystemError(int32_t letter, int32_t code) {
  // HEAP-9 keeps A0(A1h) on the unimplemented stub, which RETURNS. In the reference the
  // table entry is the thunk that calls A0(A1h), so this call never comes back and every
  // error return in cdrom_fs.cpp is dead code. Ours are live -- CDF-18d.
  register uint32_t vector __asm__("$8") = PSX_VECTOR_A0;
  register int32_t number __asm__("$9") = 0xA1;
  register int32_t a0 __asm__("$4") = letter;
  register int32_t a1 __asm__("$5") = code;
  __asm__ volatile("jalr %[vector]"
                   : "+r"(vector), "+r"(number), "+r"(a0), "+r"(a1)
                   : [vector] "r"(vector)
                   : "$2", "$3", "$6", "$7", "$10", "$11", "$12", "$13", "$14", "$15",
                     "$24", "$25", "$31", "memory");
}

// CDF-19a. kseg1, so the load misses the cache and sees what the DMA actually wrote.
void* psxRomUncachedAlias(void* address) {
  return reinterpret_cast<void*>(reinterpret_cast<uint32_t>(address) | PSX_KSEG1_BASE);
}

}  // extern "C"
