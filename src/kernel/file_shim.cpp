// The file functions' target-only halves.
//
// Implements docs/spec/22-file-functions.md, FILE-13.
//
// Seven dispatches through a bare address held in a caller-supplied struct, two address
// round trips, and one trap. Split out for DLV-7's reason: a 64-bit host cannot make any
// of these calls, and cannot round-trip a pointer through 32 bits either.
//
// FILE-2b: no null check anywhere here. Every reference device points its unimplemented
// entries at a shared do-nothing stub, so a null entry point is the device author's bug
// and the resulting fault is the reference's behaviour.

#include <psx/file.hpp>

extern "C" {

PsxTargetAddr psxDeviceAddr(const PsxDevice* device) {
  return reinterpret_cast<PsxTargetAddr>(device);
}

PsxDevice* psxDeviceFromAddr(PsxTargetAddr address) {
  return reinterpret_cast<PsxDevice*>(address);
}

PsxTargetAddr psxBufferAddr(const void* buffer) {
  return reinterpret_cast<PsxTargetAddr>(buffer);
}

int32_t psxInvokeDeviceOpen(PsxTargetAddr op, PsxFileControlBlock* file,
                            const char* name, uint32_t mode) {
  // FILE-2a: the remainder of the filename names the file, and `mode` is live in $a2 at
  // the reference's dispatch. Passing it explicitly is the same call.
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*, const char*, uint32_t)>(op)(
      file, name, mode);
}

int32_t psxInvokeDeviceTransfer(PsxTargetAddr op, PsxFileControlBlock* file, int32_t dir) {
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*, int32_t)>(op)(file, dir);
}

int32_t psxInvokeDeviceClose(PsxTargetAddr op, PsxFileControlBlock* file) {
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*)>(op)(file);
}

int32_t psxInvokeDeviceIoctl(PsxTargetAddr op, PsxFileControlBlock* file, int32_t cmd,
                             int32_t arg) {
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*, int32_t, int32_t)>(op)(
      file, cmd, arg);
}

int32_t psxInvokeDeviceReadWrite(PsxTargetAddr op, PsxFileControlBlock* file,
                                 PsxTargetAddr buffer, int32_t length) {
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*, PsxTargetAddr, int32_t)>(op)(
      file, buffer, length);
}

// DAPI-12: the directory API's four. The first serves five slots -- +0x2C, +0x30, +0x3C,
// +0x40 and +0x4C all take the same two arguments.
int32_t psxInvokeDeviceDirName(PsxTargetAddr op, PsxFileControlBlock* file,
                               const char* name) {
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*, const char*)>(op)(file, name);
}

PsxDirEntry* psxInvokeDeviceFirstFile(PsxTargetAddr op, PsxFileControlBlock* file,
                                      const char* name, PsxDirEntry* entry) {
  // DAPI-3: a pointer, not a status. The reference tail-calls, so this value is what the
  // B0 slot's caller receives.
  return reinterpret_cast<PsxDirEntry* (*)(PsxFileControlBlock*, const char*,
                                           PsxDirEntry*)>(op)(file, name, entry);
}

PsxDirEntry* psxInvokeDeviceNextFile(PsxTargetAddr op, PsxFileControlBlock* file,
                                     PsxDirEntry* entry) {
  return reinterpret_cast<PsxDirEntry* (*)(PsxFileControlBlock*, PsxDirEntry*)>(op)(
      file, entry);
}

int32_t psxInvokeDeviceRename(PsxTargetAddr op, PsxFileControlBlock* file1,
                              const char* name1, PsxFileControlBlock* file2,
                              const char* name2) {
  return reinterpret_cast<int32_t (*)(PsxFileControlBlock*, const char*,
                                      PsxFileControlBlock*, const char*)>(op)(
      file1, name1, file2, name2);
}

[[noreturn]] void psxTrapZeroBlockSize() {
  // FILE-8c: the same breakpoint the reference's divu guard takes, so a device that
  // advertises a block size of zero stops here rather than dividing. Code 7 is what
  // clang emits for a division guard, which is what makes this indistinguishable from
  // the reference at the exception handler.
  __asm__ volatile("break 7");
  __builtin_unreachable();
}

}  // extern "C"
