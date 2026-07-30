#pragma once

// Pseudo-random numbers, A0(2Fh) and A0(30h).
//
// Implements docs/spec/06-heap-and-random.md, RAND-1.
//
// The linear congruential generator published as a sample `rand` in the C standard.
// The constants and the shift are exact requirements: software that seeds the
// generator and expects a particular sequence would get a different one otherwise.

#include <stdint.h>

extern "C" {

// Returns 0..32767 -- bits 16..30 of the updated seed.
int32_t psxRand();

void psxSrand(uint32_t seed);

}  // extern "C"
