#pragma once

// The CD-ROM's command interface: A0(78h), A0(7Ch), A0(7Eh), A0(81h), A0(94h), A0(95h),
// and the five interrupt causes group 1 dispatches to.
//
// Implements docs/spec/38-cdrom-commands.md, which is group 2 of the three
// docs/analysis/43-cdrom-survey.md names. Group 1 (<psx/cdrom.hpp>) owns every register
// access and the five-way dispatch; this header owns what the five causes do.
//
// Four things catch callers out:
//
//   * Nothing works until psxCdInitDriver has run. The token starts at 0, not idle, so
//     every entry point refuses (CDC-2a) -- and a failed init leaves it that way for good
//     (CDC-4a).
//   * A refused command and a busy drive both answer 0, and neither records anything.
//   * The token is not a command number. What makes A0(7Eh)'s first command a read rather
//     than a SetMode is the token, not the byte they both send (CDC-2).
//   * Eighteen token values are reachable only from outside this image (CDC-15). They are
//     implemented, and the setters below are how tests reach them.

#include <stdint.h>

extern "C" {

// -- CDC-2: the token ----------------------------------------------------------------------

inline constexpr int32_t kPsxCdTokenIdle = 0xFFFF;
inline constexpr int32_t kPsxCdTokenSeek = 0xF2;     // SetLoc issued, the seek to follow
inline constexpr int32_t kPsxCdTokenRead = 0xFE;     // SetMode issued, the read to follow
inline constexpr int32_t kPsxCdTokenReadAlt = 0xEE;  // the same, for a caller-driven read
inline constexpr int32_t kPsxCdTokenReadNDrv = 0xF6;
inline constexpr int32_t kPsxCdTokenReadSDrv = 0xFB;
inline constexpr int32_t kPsxCdTokenReadNCli = 0xE6;
inline constexpr int32_t kPsxCdTokenReadSCli = 0xEB;
inline constexpr int32_t kPsxCdTokenPause = 0xFFF;  // the Pause that ends a read
inline constexpr int32_t kPsxCdTokenGetTd0 = 0xF14;  // the TOC walk's first step
inline constexpr int32_t kPsxCdTokenInit = 0xCCC;
inline constexpr int32_t kPsxCdTokenReinit = 0xDDD;

// -- CDC-14: the specs ---------------------------------------------------------------------
//
// kPsxCdSpecComplete (0x0010) is CDI-5's and lives in <psx/cdrom.hpp>.

inline constexpr int32_t kPsxCdSpecDone = 0x0020;       // a command has finished
inline constexpr int32_t kPsxCdSpecDataReady = 0x0040;  // a sector the driver has NOT moved
inline constexpr int32_t kPsxCdSpecDataEnd = 0x0080;
inline constexpr int32_t kPsxCdSpecUnused = 0x0100;    // undelivered everywhere, produced nowhere
inline constexpr int32_t kPsxCdSpecSpurious = 0x0200;  // an interrupt with nothing running
inline constexpr int32_t kPsxCdSpecError = 0x8000;

// -- Command bytes, named by the convention 43 and 47 use ---------------------------------

inline constexpr uint8_t kPsxCdCmdGetStat = 0x01;
inline constexpr uint8_t kPsxCdCmdSetLoc = 0x02;
inline constexpr uint8_t kPsxCdCmdReadN = 0x06;
inline constexpr uint8_t kPsxCdCmdPause = 0x09;
inline constexpr uint8_t kPsxCdCmdInit = 0x0A;
inline constexpr uint8_t kPsxCdCmdSetMode = 0x0E;
inline constexpr uint8_t kPsxCdCmdGetTn = 0x13;
inline constexpr uint8_t kPsxCdCmdGetTd = 0x14;
inline constexpr uint8_t kPsxCdCmdSeekL = 0x15;
inline constexpr uint8_t kPsxCdCmdSeekP = 0x16;
// The token value the reference's 0x1A arms test, and now also a command this image
// issues (SHELL-5).
inline constexpr uint8_t kPsxCdCmdGetId = 0x1A;
inline constexpr uint8_t kPsxCdCmdReadS = 0x1B;

// CDC-2a: the index register's PRMWRDY bit -- the parameter FIFO is writable.
inline constexpr uint8_t kPsxCdParamReady = 0x10;

// CDC-7: two mode bits pick the sector size, and one more picks the read command.
inline constexpr int32_t kPsxCdModeSectorFull = 0x10;
inline constexpr int32_t kPsxCdModeSectorRaw = 0x20;
inline constexpr int32_t kPsxCdModeReadS = 0x100;

// CDC-4a: the init's completion state.
inline constexpr int32_t kPsxCdInitPending = 0;
inline constexpr int32_t kPsxCdInitDone = 1;
inline constexpr int32_t kPsxCdInitFailed = 2;

// CDC-4: iterations of the init's poll before it gives up.
inline constexpr int32_t kPsxCdInitPollLimit = 30000;

// -- CDC-1: the six published slots --------------------------------------------------------

// A0(78h). `loc` is three bytes written to the parameter FIFO in order. The only entry
// point that may start while something else is running, and only a caller-driven read
// (CDC-8).
int32_t psxCdAsyncSeek(const uint8_t* loc);

// A0(7Ch). One status byte, delivered through `dest` when INT3 arrives.
int32_t psxCdAsyncGetStatus(uint8_t* dest);

// A0(7Eh). `count` sectors of `mode` into `dest`. Begins with a SetMode (CDC-7).
int32_t psxCdAsyncRead(int32_t count, void* dest, int32_t mode);

// A0(81h). CDC-6: the mode is recorded even when the command is then refused.
int32_t psxCdAsyncSetMode(int32_t mode);

// A0(94h). CDC-10: the last error, not the last command. No bounds, no return value.
void psxCdGetLastError(uint8_t* first, uint8_t* second);

// A0(95h). The whole driver's init, and the only synchronous call in it. 1 on success.
int32_t psxCdInitDriver();

// -- CDC-11: the five causes, which replace CDI-9's stub -----------------------------------
//
// Not published, so not slots. psxCdOnInterrupt dispatches causes 1-5 to these.

void psxCdOnDataReady();     // INT1
void psxCdOnComplete();      // INT2
void psxCdOnAcknowledge();   // INT3
void psxCdOnDataEnd();       // INT4
void psxCdOnError();         // INT5

// -- Ours, not the reference's -------------------------------------------------------------

// SHELL-5. The reference has GetID's receive arms (CDC-15) and no issuer, because the
// issuer is the shell -- a program outside the image. This project's shell lives inside
// it, so the issuer has to exist here. Shaped exactly like psxCdAsyncGetStatus, and
// deliberately NOT published: the reference has no slot number for it.
int32_t psxCdAsyncGetId(uint8_t* dest, uint8_t* err_dest);

// CDC-15: the token and the six destinations are RAM at fixed addresses in the reference,
// so a caller outside the image reaches every arm by writing them. These are how tests do
// the same thing.

int32_t psxCdToken();
void psxSetCdToken(int32_t token);
int32_t psxCdSavedToken();
void psxSetCdSavedToken(int32_t token);
int32_t psxCdPreemptible();
int32_t psxCdInitState();
int32_t psxCdReinitTried();
int32_t psxCdMode();
int32_t psxCdWordsPerSector();
int32_t psxCdSectorsToStart();
void* psxCdReadDest();

// The six destinations CDC-15 names, and the TOC walk's three counters.
void psxSetCdParamDest(uint8_t* dest);   // token 0x0F
void psxSetCdLocDest(uint8_t* dest);     // tokens 0x10, 0x11
void psxSetCdTocBuffer(uint8_t* dest);   // the TOC walk
void psxSetCdTestDest(uint8_t* dest);    // token 0x19
void psxSetCdIdDest(uint8_t* dest);      // token 0x1A on INT2
void psxSetCdIdErrDest(uint8_t* dest);   // token 0x1A on INT5
int32_t psxCdFirstTrack();
int32_t psxCdLastTrack();
int32_t psxCdTrackCursor();
const uint8_t* psxCdReport();  // the eight-byte CD-DA report buffer

// Zeroes everything this group owns, which is the state a fresh image has -- so the token
// is 0 and not idle, and psxCdInitDriver is the only way out of it (CDC-4a).
void psxInitCdCmdState();

// -- Per-configuration ---------------------------------------------------------------------
//
// CDC-16. src/boot/cdrom_rom_shim.cpp on the target, tests/cdrom_stub.cpp on the host.

// The two memory-controller delay registers CDC-12b rewrites per sector. `which` is 0 for
// the CD's and 1 for COM_DELAY.
void psxCdDelayWrite(int32_t which, uint32_t value);

uint32_t psxDpcrRead();
void psxDpcrWrite(uint32_t value);
// The address stays a pointer so that the 32-bit truncation happens on the target and
// not in portable code, which a host cannot do meaningfully.
void psxDma3Write(void* madr, uint32_t bcr, uint32_t chcr);

// CDI-2's I_MASK, which group 1 only ever reads. CDC-4 is the first thing to write it.
void psxCdIrqMaskWrite(uint32_t value);

// The critical section, raised as a `syscall` with 1 or 2 in $a0 -- the same pair
// src/kernel/card_shim.cpp raises, and not a vector call.
void psxRomEnterCriticalSection();
void psxRomExitCriticalSection();

// B0(08h), already defined for the memory card in src/boot/card_dir_rom_shim.cpp, the same
// way <psx/cdrom.hpp> redeclares B0(07h).
void psxRomUnDeliverEvent(int32_t class_, int32_t spec);

// CDC-13. Portable, and listed here because it is the other half of CDC-7's word count.
void psxCdStartDma(void* dest, int32_t words);

}  // extern "C"
