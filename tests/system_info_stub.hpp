#pragma once

#include <psx/system_info.hpp>

// The two accesses src/lib/system_info.cpp cannot make on a host: reading [0x60] and
// turning a pointer into a target address. docs/spec/51-system-info.md, SINF-3.

// What the next psxRamMegabytes() answers. The boot writes 2 (SINF-4) and SetMem can
// make it 8, so a test that only ever saw one value would not notice a hard-coded shift.
void setTestRamMegabytes(uint32_t megabytes);

// The address psxRomIdAddr() handed out for `field`, so a test can compare against it
// without needing the value to be a usable pointer.
PsxTargetAddr testRomIdAddr(const void* field);
