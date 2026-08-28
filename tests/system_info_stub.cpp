#include "system_info_stub.hpp"

namespace {

uint32_t g_megabytes = 2;

}  // namespace

void setTestRamMegabytes(uint32_t megabytes) { g_megabytes = megabytes; }

PsxTargetAddr testRomIdAddr(const void* field) {
  // The low half of the host pointer. Not a usable address anywhere, which is the point:
  // the only thing a test can ask of index 2 is that it names the right field, and an
  // equality against the same cast answers exactly that.
  return static_cast<PsxTargetAddr>(reinterpret_cast<uintptr_t>(field));
}

extern "C" {

uint32_t psxRamMegabytes() { return g_megabytes; }

PsxTargetAddr psxRomIdAddr(const void* field) { return testRomIdAddr(field); }

}  // extern "C"
