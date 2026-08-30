#pragma once

// String functions, A0(15h) through A0(24h).
//
// Implements docs/spec/04-string-functions.md.
//
// Naming follows the C library, the same external-convention exception the memory
// primitives take, with a psx prefix so the host libc does not collide when
// tests/ builds these natively.
//
// Three things that differ from the C library and will bite otherwise:
//
//   * Comparison is signed-char here, but unsigned-byte in <psx/mem.hpp>.
//   * psxStrspn, psxStrcspn, psxStrpbrk and psxStrstr do NOT check for null.
//   * psxStrpbrk and psxStrstr reproduce defects in the reference BIOS. See
//     STR-8; the tests assert the defective results on purpose.

#include <stdint.h>

extern "C" {

// Appends src to dst. Returns dst, or nullptr if either pointer is null.
char* psxStrcat(char* dst, const char* src);

// Appends at most n characters of src to dst and always terminates.
// Returns dst, or nullptr if either pointer is null.
char* psxStrncat(char* dst, const char* src, int32_t n);

// Compares as signed char. Returns the difference at the first mismatch.
// Both null -> 0; a null -> -1; b null -> +1.
int32_t psxStrcmp(const char* a, const char* b);

// As psxStrcmp, over at most n characters. n <= 0 -> 0.
int32_t psxStrncmp(const char* a, const char* b, int32_t n);

// Copies src including its terminator. Returns dst, or nullptr if either is null.
char* psxStrcpy(char* dst, const char* src);

// Copies at most n characters, zero-padding the remainder. Does not terminate when
// src is n or more characters long. Returns dst, or nullptr if either is null.
char* psxStrncpy(char* dst, const char* src, int32_t n);

// Returns the length of s, or 0 if s is null.
int32_t psxStrlen(const char* s);

// Finds the first occurrence of the low byte of c. Returns nullptr if absent or if
// s is null. psxIndex is the same function under its BSD name.
char* psxStrchr(const char* s, int32_t c);
char* psxIndex(const char* s, int32_t c);

// Finds the last occurrence of the low byte of c. Searching for 0 returns a
// pointer to the terminator. psxRindex is the same function under its BSD name.
char* psxStrrchr(const char* s, int32_t c);
char* psxRindex(const char* s, int32_t c);

// Finds the first character of s that appears in accept.
//
// Returns nullptr only when s is empty. When no character matches it returns s,
// NOT nullptr -- this reproduces a defect in the reference (STR-8a).
// Does not check for null.
char* psxStrpbrk(const char* s, const char* accept);

// Length of the initial run of characters of s that are in accept.
// Does not check for null.
int32_t psxStrspn(const char* s, const char* accept);

// Length of the initial run of characters of s that are NOT in reject.
// Does not check for null.
int32_t psxStrcspn(const char* s, const char* reject);

// Tokenises a private copy of s: the first call copies s into a fixed 256-byte kernel
// buffer and returns a pointer into that copy, so the caller's string is never modified.
// Later calls pass s == nullptr to continue.
//
// This is NOT C's strtok and is not a variant of one -- it reproduces the reference's,
// defects included (STR-9, STR-9a):
//
//   * a one-character delimiter set destroys the first character of every token after
//     the first, so ("a,b,c", ",") yields "a" then "" then nullptr;
//   * a set of two or more characters never collapses a run of delimiters, so
//     consecutive delimiters yield empty tokens;
//   * there is no skip-leading-delimiters step, so (",a", ",") yields "" first;
//   * after the last token the saved position is one past the terminator, so a further
//     call tokenises whatever follows the copy rather than answering nullptr.
//
// The copy is unbounded, as the reference's is. delim is not checked for null.
char* psxStrtok(const char* s, const char* delim);

// Finds needle within haystack.
//
// The search does not backtrack, so it misses matches that begin inside a failed
// candidate: psxStrstr("aab", "ab") returns nullptr. An empty needle returns
// nullptr rather than haystack. Both reproduce the reference (STR-8b).
// Does not check for null.
char* psxStrstr(const char* haystack, const char* needle);

}  // extern "C"
