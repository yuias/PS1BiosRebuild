// Host-side definitions of the console's target-only calls (CON-9).
//
// The target reaches AddDevice through the B0 vector and A0(99h) through the A0 vector,
// because ROM and the relocated kernel cannot jump at each other (CON-3). Neither
// boundary exists here, so both become direct calls -- and the two address round trips
// become a registry, since a 64-bit host pointer does not fit in a PsxTargetAddr.

#include "console_stub.hpp"

#include "device_stub.hpp"

#include <psx/console_ring.hpp>
#include <psx/device.hpp>
#include <psx/stdio.hpp>

#include <csetjmp>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr uint32_t kMaxOps = 16;
const void* g_ops[kMaxOps] = {};
uint32_t g_opAddrCount = 0;

std::jmp_buf g_ioAbortJmp;
bool g_ioAbortArmed = false;

}  // namespace

uint32_t g_addDummyTtyCalls = 0;
uint32_t g_ioAborts = 0;

bool testAborts(void (*body)()) {
  g_ioAbortArmed = true;
  if (setjmp(g_ioAbortJmp) == 0) {
    body();
    g_ioAbortArmed = false;
    return false;
  }
  g_ioAbortArmed = false;
  return true;
}

const char* testDeviceText(PsxTargetAddr address) {
  return address == 0 ? nullptr : psxDeviceNameText(address);
}

int32_t (*testDeviceOp(PsxTargetAddr address))() {
  return address == 0 ? nullptr
                      : reinterpret_cast<int32_t (*)()>(
                            const_cast<void*>(g_ops[address - 1]));
}

const void* testDeviceEntry(PsxTargetAddr address) {
  return address == 0 ? nullptr : g_ops[address - 1];
}

uint32_t g_addCdRomCalls;
uint32_t g_addMemCardCalls;
uint32_t g_resetFindModeCalls;
uint32_t g_systemError3ACalls;
int32_t g_lastExitCode;

void resetTestConsole() {
  g_opAddrCount = 0;
  g_addDummyTtyCalls = 0;
  g_addCdRomCalls = 0;
  g_addMemCardCalls = 0;
  g_resetFindModeCalls = 0;
  g_systemError3ACalls = 0;
  g_lastExitCode = 0;
  g_ioAborts = 0;
  g_ioAbortArmed = false;
  // The text registry is device_stub.cpp's; resetTestDevices() owns clearing it.
}

extern "C" {

// device_stub.cpp's registry, not a second one. A PsxTargetAddr handed out here is read
// back by psxRemoveDevice through psxDeviceNameText, so the two must be the same table --
// two registries numbering from 1 independently is a stale pointer waiting to happen.
PsxTargetAddr psxDeviceTextAddr(const char* text) { return testName(text); }

PsxTargetAddr psxDeviceOpAddr(int32_t (*op)()) {
  return psxDeviceEntryAddr(reinterpret_cast<const void*>(op));
}

PsxTargetAddr psxDeviceEntryAddr(const void* entry) {
  // One registry for both, so an entry point registered through either accessor comes
  // back as the same address -- the shared do-nothing stub reaches it both ways.
  for (uint32_t i = 0; i < g_opAddrCount; ++i) {
    if (g_ops[i] == entry) {
      return i + 1;
    }
  }
  g_ops[g_opAddrCount] = entry;
  return ++g_opAddrCount;
}

void psxRomAddDevice(const PsxDevice* device) { psxAddDevice(device); }

// ABORT-2: a longjmp on the target. Here, a longjmp to whatever testAborts armed --
// and, with nothing armed, a stop, because the target would jump through a zeroed
// buffer to address 0 (ABORT-2b) and a test that reaches one has already failed.
[[noreturn]] void psxVectorIoAbortExit(int32_t code) {
  ++g_ioAborts;
  if (g_ioAbortArmed) {
    std::longjmp(g_ioAbortJmp, code != 0 ? code : 1);
  }
  std::fprintf(stderr, "FAIL: an unexpected I/O abort (code %d)\n", code);
  std::abort();
}

void psxVectorAddDummyTty() {
  ++g_addDummyTtyCalls;
  psxAddDummyTtyDevice();
}

// STD-5: counted, not performed. See console_stub.hpp for why these two differ from the
// tty above.
void psxVectorAddCdRomDevice() { ++g_addCdRomCalls; }

void psxVectorAddMemCardDevice() { ++g_addMemCardCalls; }

// STD-4: counted for the same reason -- performing it would link the card in.
void psxVectorResetCardFindMode() { ++g_resetFindModeCalls; }

// STD-7a: the reference's A0(3Ah) does not come back and ours does, so this returns too.
void psxVectorSystemError3A(int32_t code) {
  ++g_systemError3ACalls;
  g_lastExitCode = code;
}

// FD-2b, DEV-2a: four stores to absolute low-memory addresses on the target. Nothing to
// do here, and nothing a host test could observe if there were.
void psxPublishTablePointers() {}

}  // extern "C"
