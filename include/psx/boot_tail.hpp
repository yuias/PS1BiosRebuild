#pragma once

// The boot tail -- what runs after the self-test -- and the four A0 slots on it.
//
// Implements docs/spec/46-boot-tail.md.
//
// Three things catch callers out:
//
//   * psxSetConf re-runs the kernel table setup: every open event is closed and
//     every chain node not re-registered by TAIL-9's list is gone (the reference's
//     behaves the same way).
//   * psxSetMem changes nothing on an argument other than 2 or 8, and none of the
//     four report anything: no return values anywhere.
//   * psxWarmBoot does not return, and it reuses the configuration, boot name and
//     0x180 argument still in RAM rather than re-reading SYSTEM.CNF.

#include <stdint.h>

extern "C" {

// TAIL-15a: the persist block (src/boot/warm_boot.S), outside the zeroed BSS so a
// warm boot inherits it. Word order is <psx/system_cnf.hpp>'s kPsxCnf* indices.
extern uint32_t psxBootConfig[3];
extern char psxBootName[0x80];

// TAIL-1: entered from kernelInit, never returns. warm != 0 skips the SYSTEM.CNF
// read and reuses the persist block.
[[noreturn]] void psxBootTail(uint32_t warm);

// A0(9Ch). TAIL-13: the argument order is events/tcbs/stack -- NOT the config
// word order -- exactly as the reference has it.
void psxSetConf(uint32_t events, uint32_t tcbs, uint32_t stack_top);

// A0(9Dh).
void psxGetConf(uint32_t* events, uint32_t* tcbs, uint32_t* stack_top);

// A0(9Fh). TAIL-14.
void psxSetMem(uint32_t megabytes);

// A0(A0h). TAIL-15. Assembly (src/boot/warm_boot.S): re-enters reset.S at stage 5.
[[noreturn]] void psxWarmBoot();

}  // extern "C"
