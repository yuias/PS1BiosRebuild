#pragma once

// Memory primitives, A0(27h) through A0(2Eh).
//
// Implements docs/spec/03-memory-primitives.md.
//
// The names mirror the C library functions these slots correspond to, which is
// the STL/external-convention exception to the project's camelCase rule -- the
// argument orders and quirks only make sense against the familiar names. A `psx`
// prefix keeps them from colliding with the host libc when tests/ builds them
// natively, and gives the jump tables an unmangled symbol to reference.
//
// Two things to keep in mind at every call site:
//
//   * psxBcopy takes (src, dst, n). psxMemcpy takes (dst, src, n).
//   * `n` is signed. A negative count is a no-op, not a 4 GiB transfer.

#include <stdint.h>

extern "C" {

// Copies n bytes from src to dst. Forward only; overlapping ranges are corrupted.
// Returns src, or nullptr if src is null. Does not check dst.
void* psxBcopy(const void* src, void* dst, int32_t n);

// Zeroes n bytes at dst. Returns dst, or nullptr if dst is null OR n <= 0.
void* psxBzero(void* dst, int32_t n);

// Compares n bytes. Returns the unsigned-byte difference at the first mismatch,
// or 0 if equal, if n <= 0, or if either pointer is null.
int32_t psxBcmp(const void* a, const void* b, int32_t n);

// Copies n bytes from src to dst. Forward only; overlapping ranges are corrupted.
// Returns dst, or nullptr if dst is null. Does not check src.
void* psxMemcpy(void* dst, const void* src, int32_t n);

// Fills n bytes at dst with the low byte of c.
// Returns dst, or nullptr if dst is null OR n <= 0 -- unlike C's memset.
void* psxMemset(void* dst, int32_t c, int32_t n);

// Copies n bytes, handling overlap. Returns dst, or nullptr if dst is null.
void* psxMemmove(void* dst, const void* src, int32_t n);

// Compares n bytes. Same result convention as psxBcmp.
int32_t psxMemcmp(const void* a, const void* b, int32_t n);

// Finds the low byte of c within the first n bytes of s.
// Returns a pointer to it, or nullptr if absent, if n <= 0, or if s is null.
void* psxMemchr(const void* s, int32_t c, int32_t n);

}  // extern "C"
