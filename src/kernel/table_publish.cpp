// Publishing the file control block and device tables in low memory.
//
// Implements docs/spec/21-file-descriptor-table.md FD-2b and
// docs/spec/20-device-table.md DEV-2a.
//
// Separated from src/lib/file.cpp and src/lib/device.cpp so those stay portable: this is
// four stores to absolute addresses, which tests/ cannot make. The two tables share a
// translation unit because they need the identical treatment and the reference publishes
// them in one routine, C0(12h).
//
// Write-only, and that is the whole design. The kernel's own lookups -- psxFileControlBlock
// and psxRemoveDevice's search -- use their own base, exactly as the reference's do, so
// repointing either word moves nothing. The event table (EVT-2) is the opposite case and
// reads 0x120 back on every access; do not generalise from it.

#include <psx/device.hpp>
#include <psx/file.hpp>

#include <psx/hardware.inc>

#include <stdint.h>

namespace {

void writeWord(uint32_t address, uint32_t value) {
  *reinterpret_cast<volatile uint32_t*>(address) = value;
}

}  // namespace

extern "C" {

// Called by psxInitFileSystem (CON-6).
void psxPublishTablePointers() {
  writeWord(PSX_FILE_TABLE_PTR, reinterpret_cast<uint32_t>(psxFileTable()));
  // FD-2b, DEV-2a: a byte count, not an entry count -- the same trap as EVT-2.
  writeWord(PSX_FILE_TABLE_BYTES_PTR, kPsxFileCount * sizeof(PsxFileControlBlock));

  writeWord(PSX_DEVICE_TABLE_PTR, reinterpret_cast<uint32_t>(psxDeviceTable()));
  writeWord(PSX_DEVICE_TABLE_BYTES_PTR, kPsxDeviceCount * sizeof(PsxDevice));
}

}  // extern "C"
