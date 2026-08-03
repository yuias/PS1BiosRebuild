#pragma once

// SYSTEM.CNF parsing, and the boot configuration it fills in.
//
// Implements docs/spec/46-boot-tail.md, TAIL-7 and TAIL-8.
//
// Three things catch callers out, all reproduced from the reference:
//
//   * Values are hexadecimal whatever they look like: `TCB = 10` is sixteen TCBs.
//   * A matched key whose line is malformed abandons that key's whole pass, so a
//     later well-formed line for the same key is never seen.
//   * The key match is a prefix match at line start; "TCBX = 4" matches "TCB" and
//     then abandons the pass at the 'X'.

#include <stdint.h>

extern "C" {

// TAIL-6: the read bound, and the argument copy's bound (TAIL-7).
inline constexpr int32_t kPsxCnfBufferBytes = 0x800;
inline constexpr int32_t kPsxCnfArgumentBytes = 0x80;

// TAIL-8: the defaults, from the reference's ROM constant.
inline constexpr uint32_t kPsxCnfDefaultTcbs = 4;
inline constexpr uint32_t kPsxCnfDefaultEvents = 0x10;
inline constexpr uint32_t kPsxCnfDefaultStackTop = 0x801FFF00;

// The config word order is the reference's: [0] TCB count, [1] event count,
// [2] the program's stack top. Note SetConf's argument order does NOT match it
// (TAIL-13).
inline constexpr int32_t kPsxCnfTcbs = 0;
inline constexpr int32_t kPsxCnfEvents = 1;
inline constexpr int32_t kPsxCnfStackTop = 2;

// TAIL-7. buffer must be NUL-terminated. Clears config, name[0] and argument[0],
// then runs one pass per key. name receives the BOOT token verbatim; argument
// receives at most kPsxCnfArgumentBytes of what follows it, by strncpy. On target
// the argument buffer is the low-memory string at 0x180 the loaded program reads.
void psxParseSystemCnf(const char* buffer, uint32_t* config, char* name,
                       char* argument);

}  // extern "C"
