#pragma once

// The kernel's own allocator: B0(00h), B0(01h), C0(08h).
//
// Implements docs/spec/44-kernel-allocator.md.
//
// This is NOT psx/heap.hpp's allocator. Different heap, different init, different search,
// different tag convention, different failure values -- see KMEM-7. Neither may be used
// to implement the other.
//
// Three things catch callers out:
//
//   * Bit 0 of a block tag means the block is FREE, not in use (KMEM-2).
//   * Failure is 0 from one path and -1 from another (KMEM-4c), so one comparison cannot
//     test the result.
//   * It is inert until psxSysInitMemory is called, and nothing in the image calls it
//     (KMEM-7a).

#include <stdint.h>

extern "C" {

// KMEM-2: the end-of-heap sentinel. Bit 0 clear, so a scan reads it as an allocated block
// of absurd size and stops.
inline constexpr uint32_t kPsxKernelHeapSentinel = 0xFFFFFFFEu;
// KMEM-2: set in a tag means free.
inline constexpr uint32_t kPsxKernelHeapFreeBit = 1;
// KMEM-4: how many ends of the heap the scan tolerates before it carves.
inline constexpr int32_t kPsxKernelHeapRetries = 2;

// C0(08h). No validation, no return value.
void psxSysInitMemory(void* base, int32_t size);

// B0(00h). KMEM-4c: 0 or -1 on failure, depending on which branch found the sentinel.
void* psxKernelMalloc(int32_t n);

// B0(01h). KMEM-4a: sets one bit. No merge, no validation, no return value.
void psxKernelFree(void* p);

// KMEM-4c: what the second failure path answers, as a value rather than a pointer -- a
// caller cannot test the result with one comparison, which is the point.
inline constexpr uintptr_t kPsxKernelMallocFailed = ~static_cast<uintptr_t>(0);

// The state, for tests.
uintptr_t psxKernelHeapCursor();
uintptr_t psxKernelHeapLimit();
uintptr_t psxKernelHeapRover();
int32_t psxKernelHeapCarved();

}  // extern "C"
