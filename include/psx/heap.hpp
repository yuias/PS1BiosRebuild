#pragma once

// Heap allocator, A0(33h), A0(34h), A0(37h), A0(38h), A0(39h).
//
// Implements docs/spec/06-heap-and-random.md.
//
// The block format is part of the interface, not an implementation detail: the
// header sits immediately below the pointer malloc returns, so anything reading
// *(uint32_t*)((char*)p - 4) sees it.
//
//   H:      header -- size in `& ~3`, bit 0 set means available
//   H+4:    payload, the pointer malloc returns
//   H+4+n:  next header, n = header & ~3
//
// 0xFFFFFFFE terminates the chain.
//
// Two behaviours that differ from a conventional allocator:
//
//   * free() only sets the availability bit. Merging adjacent free blocks happens
//     inside malloc, while it walks the chain.
//   * free() does not check for null, matching the reference. free(nullptr) is
//     undefined here as it is on the console.

#include <stdint.h>

namespace psx {

// Block header bits, exposed because the format is observable.
constexpr uint32_t kHeapAvailable = 0x1;
constexpr uint32_t kHeapSizeMask = ~static_cast<uint32_t>(0x3);
constexpr uint32_t kHeapSentinel = 0xFFFFFFFE;

}  // namespace psx

extern "C" {

// Records the arena and resets the allocator. Calling it again discards every
// outstanding allocation without freeing anything.
void psxInitHeap(void* base, int32_t size);

// Returns a 4-aligned pointer, or nullptr when the arena cannot satisfy the request.
// A size of 0 yields a valid pointer to a zero-length block.
void* psxMalloc(int32_t size);

// Marks the block available. No null check, no validation -- see the header comment.
void psxFree(void* p);

// n * size is computed in 32 bits and is allowed to wrap, matching the reference: an
// overflowing product allocates a smaller block than the caller asked for.
void* psxCalloc(int32_t n, int32_t size);

// p == nullptr behaves as malloc; size == 0 frees and returns nullptr. Grows in place
// where it can, otherwise moves the min(old, new) bytes a caller can observe.
void* psxRealloc(void* p, int32_t size);

}  // extern "C"
