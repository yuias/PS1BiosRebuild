// The file control block table: B0(54h), B0(55h).
//
// Implements docs/spec/21-file-descriptor-table.md.
//
// FD-9: entirely portable. No hardware register, no low-memory address and no indirect
// call through a target address, so this is the first group since the string library
// with no shim translation unit to split off. That changes with read and write, which
// dispatch through the device descriptor and hit DLV-7's problem again.
//
// These are B-functions, so kernel-resident -- no PSX_ROM_UNIT.

#include <psx/file.hpp>

namespace {

PsxFileControlBlock g_files[kPsxFileCount];

// FD-6: an ordinary kernel variable, like the table base and unlike the event and
// thread table pointers, which low memory publishes. Nothing outside the kernel is
// shown reading it -- callers go through B0(54h).
int32_t g_errno;

}  // namespace

extern "C" {

PsxFileControlBlock* psxFileTable() { return g_files; }

int32_t psxGetErrno() {
  // FD-7, FD-6a: returned, not consumed. The variable keeps its value.
  return g_errno;
}

void psxSetErrno(int32_t value) { g_errno = value; }

PsxFileControlBlock* psxFileControlBlock(int32_t fd) {
  // FD-4: bounds only, and null rather than -1 out of range. Whether the block is live
  // is the caller's question; tightening it here would change six call sites at once.
  if (fd < 0 || fd >= kPsxFileCount) {
    return nullptr;
  }
  return &g_files[fd];
}

PsxFileControlBlock* psxAllocFileControlBlock() {
  for (auto& slot : g_files) {
    // FD-2a: free is the whole word being zero -- not the absence of an open bit.
    if (slot.flags != 0) {
      continue;
    }
    // FD-5: returned uninitialised, as the previous owner left it. Same convention as
    // psxCloseEvent (EVT-6) and psxRemoveDevice (DEV-5): releasing clears one word.
    return &slot;
  }
  // FD-5a: the reference prints a diagnostic before returning. Deferred, not dropped --
  // printf does not exist yet (DEV-1, STR-9). The return value is the same either way.
  return nullptr;
}

int32_t psxGetError(int32_t fd) {
  PsxFileControlBlock* file = psxFileControlBlock(fd);
  // FD-8: `flags == 0`, not `flags & 0x1000`. A block whose mode never contained the
  // open bit still passes here.
  if (file == nullptr || file->flags == 0) {
    // FD-8a: this destroys what a caller may have been about to read with psxGetErrno.
    // Deliberate -- asking for the error of a bad descriptor is itself an error.
    g_errno = kPsxEBadF;
    return -1;
  }
  return file->error;
}

}  // extern "C"
