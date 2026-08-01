#pragma once

// The CD-ROM's interrupt plumbing: A0(90h)-A0(93h), A0(9Eh), A0(A2h), A0(A3h).
//
// Implements docs/spec/37-cdrom-interrupts.md, which is group 1 of the three
// docs/analysis/43-cdrom-survey.md names.
//
// This is the whole of the subsystem's hardware surface. The command interface and the
// "cdrom" file system above it reach the drive only through the events delivered here.
//
// Three things catch callers out:
//
//   * Both handler halves do NOTHING until psxSetCdIrqAutoAck turns them on (CDI-6), and
//     both flags start clear. Until then the driver claims the drive's interrupt and
//     never acknowledges it.
//   * The verifiers claim the interrupt on every path past their source test, including
//     an interrupt cause that dispatches to nothing (CDI-4).
//   * psxEnqueueCdIntr does not deregister first, so calling it twice enqueues both nodes
//     twice (CDI-3).

#include <psx/exception_chain.hpp>

#include <stdint.h>

extern "C" {

// CDI-8: the class the driver delivers on, which is the one C0(0Ch)'s default node
// already reports the CD-ROM under.
inline constexpr int32_t kPsxCdEventClass = static_cast<int32_t>(0xF0000003);
// CDI-5: "the transfer you asked for has finished". The other four specs are group 2's.
inline constexpr int32_t kPsxCdSpecComplete = 0x0010;

// CDI-4: the drive's five interrupt causes, as the flag register's low three bits report
// them. What each one means to a command is group 2's.
inline constexpr int32_t kPsxCdCauseCount = 5;

// A0(A2h), A0(A3h). Neither is idempotent (CDI-3).
void psxEnqueueCdIntr();
void psxDequeueCdIntr();

// A0(90h), A0(91h). 1 claims the interrupt.
int32_t psxCdIrqVerifier();
int32_t psxCdDmaIrqVerifier();

// A0(92h), A0(93h). The argument is the chain walk's and is not read.
void psxCdIrqHandler(int32_t unused);
void psxCdDmaIrqHandler(int32_t unused);

// A0(9Eh). Stores and returns the previous value; `which` is 0 for the drive's node and
// 1 for the DMA's. CDI-6a: the bound is ours, the reference has none.
int32_t psxSetCdIrqAutoAck(int32_t which, int32_t value);

// CDI-7. Index 1, then all five causes into the enable register.
void psxCdEnableIrqs();

// CDI-9: group 2's, and a stub. It records what it was handed and does nothing with it,
// which is what makes group 1's dispatch observable at all; group 2 replaces the body.
void psxCdOnInterrupt(int32_t cause);
int32_t psxCdLastCause();
int32_t psxCdCauseCount();

// CDI-4, CDI-5: for tests. The whole of I_STAT at the last CD or CD-DMA interrupt, and
// how many sectors the DMA still owes.
int32_t psxCdLastStatus();
void psxSetCdSectorCount(int32_t sectors);
// CDC-4 clears this, which is the only writer besides CDI-5's verifier.
void psxSetCdDmaBusy(int32_t busy);
int32_t psxCdSectorCount();
// The chain nodes, so a test can see what was enqueued.
PsxExcNode* psxCdIrqNode(int32_t which);
// Zeroes everything this group owns. Not the reference's -- ours, for tests and for the
// group above to reset the driver.
void psxInitCdIrqState();

// -- Per-configuration -------------------------------------------------------------------
//
// CDI-10. Defined in src/boot/cdrom_rom_shim.cpp on the target and tests/cdrom_stub.cpp
// on the host: the registers, the settle delay, and three vector crossings.

uint8_t psxCdRegRead(int32_t reg);
void psxCdRegWrite(int32_t reg, uint8_t value);
uint32_t psxCdIrqStat();
uint32_t psxCdIrqMask();
void psxCdIrqAck(uint32_t mask);
uint32_t psxDicrRead();
void psxDicrWrite(uint32_t value);

// CDI-4a: four stores to address zero. The delay is the point and the address is not an
// object, so the decision lives here rather than inside the logic.
void psxCdSettle();

// C0(02h), C0(03h), B0(17h) from ROM code, which SYS-11b makes vector calls.
void psxRomSysEnqIntRP(int32_t chain, PsxExcNode* node);
void psxRomSysDeqIntRP(int32_t chain, PsxExcNode* node);
void psxRomReturnFromException();

// B0(07h), already defined for the memory card in src/boot/card_dir_rom_shim.cpp and
// declared in <psx/card_dir.hpp>. Redeclared rather than included: this group needs one
// function of that header and none of its types.
void psxRomDeliverEvent(int32_t class_, int32_t spec);

}  // extern "C"
