// Host-side definitions of the file functions' target-only calls (FILE-13).

#include "file_stub.hpp"

#include <cstdlib>

RecordedOp g_ops[kMaxRecordedOps];
uint32_t g_opCount = 0;
int32_t g_opResult = 0;
PsxDirEntry* g_listResult = nullptr;
PsxFileControlBlock* g_renameSecondFile = nullptr;
const char* g_renameSecondName = nullptr;
uint32_t g_zeroBlockTraps = 0;
char g_writtenBytes[kMaxWrittenBytes];
uint32_t g_writtenCount = 0;
int32_t g_lastWriteFd = -1;
bool g_captureWrites = false;

namespace {

constexpr uint32_t kMaxBuffers = 32;
const void* g_buffers[kMaxBuffers];
uint32_t g_bufferCount = 0;

// A registered buffer is a base and an offset, not just an index, because a DEVICE walks
// the control block's buffer field a byte at a time (SIO-7) and `address + 1` has to
// resolve to the next byte. The stride bounds how far one buffer can be walked; nothing
// in tests/ comes close.
constexpr PsxTargetAddr kBufferStride = 0x10000;

// Copy what a write is carrying while the caller's buffer is still in scope.
void captureWrite(PsxFileControlBlock* file, const void* buffer, int32_t length) {
  g_lastWriteFd = file->descriptor;
  if (!g_captureWrites || buffer == nullptr) {
    return;
  }
  for (int32_t i = 0; i < length && g_writtenCount < kMaxWrittenBytes; ++i) {
    g_writtenBytes[g_writtenCount++] = static_cast<const char*>(buffer)[i];
  }
}

int32_t record(PsxTargetAddr op, PsxFileControlBlock* file, int32_t a1, int32_t a2,
               const char* name) {
  // Overflow is counted but not stored, so a test expecting N calls still fails loudly
  // if a dispatch runs away -- the same convention as device_stub.cpp.
  if (g_opCount < kMaxRecordedOps) {
    g_ops[g_opCount] = RecordedOp{op, file, a1, a2, name};
  }
  ++g_opCount;
  return g_opResult;
}

}  // namespace

PsxTargetAddr testBuffer(const void* pointer) {
  // Bounded rather than growing: psxPutchar hands psxWrite the address of a local, so a
  // long diagnostic registers a fresh entry per character once the stack depth varies.
  // The registry only exists so a test can read a buffer back, and captureWrite has
  // already copied the bytes by then, so recycling the last slot loses nothing.
  if (g_bufferCount == kMaxBuffers) {
    g_buffers[kMaxBuffers - 1] = pointer;
    return kMaxBuffers * kBufferStride;
  }
  // 1-based, so 0 keeps meaning "none" -- psxIsatty's null check depends on it.
  g_buffers[g_bufferCount] = pointer;
  return ++g_bufferCount * kBufferStride;
}

const void* testBufferPointer(PsxTargetAddr address) {
  const PsxTargetAddr index = address / kBufferStride;
  if (index == 0 || index > g_bufferCount) {
    return nullptr;
  }
  return static_cast<const char*>(g_buffers[index - 1]) + (address % kBufferStride);
}

const char* g_readScript;
uint32_t g_readIndex;

void resetTestFileOps() {
  g_readScript = nullptr;
  g_readIndex = 0;
  for (auto& op : g_ops) {
    op = RecordedOp{};
  }
  g_opCount = 0;
  g_opResult = 0;
  g_listResult = nullptr;
  g_renameSecondFile = nullptr;
  g_renameSecondName = nullptr;
  g_zeroBlockTraps = 0;
  g_bufferCount = 0;
  g_writtenCount = 0;
  g_lastWriteFd = -1;
}

extern "C" {

// Devices live in the table, so their index is a round-trippable address. 1-based for
// the same reason testBuffer is.
PsxTargetAddr psxDeviceAddr(const PsxDevice* device) {
  return static_cast<PsxTargetAddr>(device - psxDeviceTable()) + 1;
}

PsxDevice* psxDeviceFromAddr(PsxTargetAddr address) {
  return psxDeviceTable() + (address - 1);
}

PsxTargetAddr psxBufferAddr(const void* buffer) {
  if (buffer == nullptr) {
    return 0;
  }
  for (uint32_t i = 0; i < g_bufferCount; ++i) {
    if (g_buffers[i] == buffer) {
      return (i + 1) * kBufferStride;
    }
  }
  return testBuffer(buffer);
}

int32_t psxInvokeDeviceOpen(PsxTargetAddr op, PsxFileControlBlock* file,
                            const char* name, uint32_t mode) {
  return record(op, file, static_cast<int32_t>(mode), 0, name);
}

int32_t psxInvokeDeviceTransfer(PsxTargetAddr op, PsxFileControlBlock* file, int32_t dir) {
  if (dir == 2) {
    captureWrite(file, testBufferPointer(file->buffer), file->length);
  }
  // STD-2: a scripted read delivers one byte per call into the caller's own buffer, which
  // is what lets a test drive psxGets. Through the TRANSFER path, not the read one: the
  // dummy console does not set kPsxDeviceBlock, so FILE-8 dispatches its reads here.
  if (dir == 1 && g_readScript != nullptr && g_readScript[g_readIndex] != '\0') {
    void* const target = const_cast<void*>(testBufferPointer(file->buffer));
    if (target != nullptr) {
      *static_cast<char*>(target) = g_readScript[g_readIndex];
      ++g_readIndex;
    }
  }
  return record(op, file, dir, 0, nullptr);
}

int32_t psxInvokeDeviceClose(PsxTargetAddr op, PsxFileControlBlock* file) {
  return record(op, file, 0, 0, nullptr);
}

int32_t psxInvokeDeviceIoctl(PsxTargetAddr op, PsxFileControlBlock* file, int32_t cmd,
                             int32_t arg) {
  return record(op, file, cmd, arg, nullptr);
}

int32_t psxInvokeDeviceReadWrite(PsxTargetAddr op, PsxFileControlBlock* file,
                                 PsxTargetAddr buffer, int32_t length) {
  return record(op, file, static_cast<int32_t>(buffer), length, nullptr);
}

int32_t psxInvokeDeviceDirName(PsxTargetAddr op, PsxFileControlBlock* file,
                               const char* name) {
  return record(op, file, 0, 0, name);
}

PsxDirEntry* psxInvokeDeviceFirstFile(PsxTargetAddr op, PsxFileControlBlock* file,
                                      const char* name, PsxDirEntry* entry) {
  record(op, file, 0, 0, name);
  // The device decides; g_listResult is how a test plays one. `entry` is recorded through
  // the pointer a successful listing hands back, which is the device's own convention.
  return g_listResult == nullptr ? nullptr : entry;
}

PsxDirEntry* psxInvokeDeviceNextFile(PsxTargetAddr op, PsxFileControlBlock* file,
                                     PsxDirEntry* entry) {
  record(op, file, 0, 0, nullptr);
  return g_listResult == nullptr ? nullptr : entry;
}

int32_t psxInvokeDeviceRename(PsxTargetAddr op, PsxFileControlBlock* file1,
                              const char* name1, PsxFileControlBlock* file2,
                              const char* name2) {
  // One dispatch, four arguments. RecordedOp holds one control block and one name, so the
  // second pair goes into globals of its own rather than becoming a second entry.
  g_renameSecondFile = file2;
  g_renameSecondName = name2;
  return record(op, file1, 0, 0, name1);
}

[[noreturn]] void psxTrapZeroBlockSize() {
  // The target takes a breakpoint here and never comes back; returning would let the
  // caller reach the division this exists to prevent, so the host stops too. Counted
  // first so a crash dump still says which condition it was.
  ++g_zeroBlockTraps;
  std::abort();
}

}  // extern "C"
