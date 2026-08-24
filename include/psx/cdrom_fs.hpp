#pragma once

// The CD-ROM's file system: the "cdrom" device, and the ten A0 slots around it.
//
// Implements docs/spec/39-cdrom-file-system.md, which is group 3 of the three
// docs/analysis/43-cdrom-survey.md names. Group 1 (<psx/cdrom.hpp>) owns every register
// access and group 2 (<psx/cdrom_cmd.hpp>) owns issuing a command; nothing here touches
// either. It reaches the drive through A0(78h)/A0(7Ch)/A0(7Eh) and finds out what
// happened through TestEvent.
//
// Five things catch callers out:
//
//   * A0(A4h) tests the lookup's answer against 0 where open tests -1 (CDF-10), so the
//     first directory entry is reported missing and it does not upper-case the name.
//   * read measures EVERYTHING against 0x800 -- length, position and the file's own size
//     -- and reading past the end is -1, not 0 (CDF-13).
//   * A file listing shares its cursor with open (CDF-8a), so an open between two
//     nextfile calls moves the listing.
//   * A disc change permanently breaks the listing (CDF-14): nextfile reports it and
//     then writes the old volume stamp back over the freshly loaded one.
//   * A filename is a PATTERN: '?' matches any character, and firstfile turns a trailing
//     '*' into '?' padding (CDF-9).

#include <psx/device.hpp>
#include <psx/file.hpp>

#include <stdint.h>

extern "C" {

// -- CDF-6, CDF-7: the two on-disc formats -------------------------------------------

inline constexpr int32_t kPsxCdSectorBytes = 0x800;

// CDF-6: where loadVolume looks. LBA 0x10 and "CD001" are ISO 9660's.
inline constexpr int32_t kPsxCdVolumeLba = 0x10;
// CDF-5a: CD-DA's two-second pre-gap, added before the address becomes an MSF triple.
inline constexpr int32_t kPsxCdLbaOffset = 150;

// Primary volume descriptor offsets, all little-endian.
inline constexpr int32_t kPsxCdPvdVolumeSize = 0x50;
inline constexpr int32_t kPsxCdPvdPathTableBytes = 0x84;
inline constexpr int32_t kPsxCdPvdPathTableLba = 0x8C;
// CDF-6: unaligned, so it is assembled a byte at a time. Not a byte-order quirk.
inline constexpr int32_t kPsxCdPvdRootExtent = 0x9E;

// CDF-7: the directory entry cache. 0x18 bytes each, and the array stops where the
// reference's collides with the path table.
inline constexpr int32_t kPsxCdDirEntries = 40;
inline constexpr int32_t kPsxCdDirEntryBytes = 0x18;
inline constexpr int32_t kPsxCdDirLbaOffset = 0x04;
inline constexpr int32_t kPsxCdDirSizeOffset = 0x08;
inline constexpr int32_t kPsxCdDirNameOffset = 0x0C;
// CDF-7a: twelve bytes in the entry plus the next entry's four-byte hole, which nothing
// writes and nothing reads. Fifteen characters and a terminator, and ISO 9660 level 1's
// longest name is fourteen.
inline constexpr int32_t kPsxCdDirNameBytes = 16;

// CDF-6b: the path table. Its name field holds ISO's 31-character maximum exactly, so
// this is the one structure here that cannot overrun.
inline constexpr int32_t kPsxCdPathEntries = 44;
inline constexpr int32_t kPsxCdPathNameBytes = 0x20;

struct PsxCdPathEntry {
  int32_t number;  // 0x00 -- its own one-based number. Written here, read by nothing.
  int32_t parent;  // 0x04 -- CDF-6c: the SUM of the field's two bytes, not their join
  int32_t lba;     // 0x08
  char name[kPsxCdPathNameBytes];  // 0x0C
};

// -- CDF-18a: the buffer lengths, which are the reference's --------------------------

inline constexpr int32_t kPsxCdPathBytes = 0x80;       // the current directory, and the
                                                       // absolute path resolveName builds
inline constexpr int32_t kPsxCdComponentBytes = 0x2C;  // one path component
inline constexpr int32_t kPsxCdOpenNameBytes = 0x20;   // open's upper-cased copy
inline constexpr int32_t kPsxCdPatternBytes = 20;      // firstfile's search pattern
inline constexpr int32_t kPsxCdMaxPathParts = 8;       // CDF-8: counted after the walk

// -- CDF-5b: the retry bounds --------------------------------------------------------

inline constexpr int32_t kPsxCdIssueTries = 99999;   // bounds OFFERING a command
inline constexpr int32_t kPsxCdStatusTries = 9;      // A0(A6h)'s, and the same idea
inline constexpr int32_t kPsxCdCommandTries = 10;    // A0(A5h)'s outer loop
inline constexpr int32_t kPsxCdInitSettle = 50000;   // CDF-16's delay

// -- The five events (CDF-16) --------------------------------------------------------
//
// Indices into the handle array. The specs themselves are group 1's and group 2's --
// kPsxCdSpecComplete, kPsxCdSpecDone, kPsxCdSpecDataReady, kPsxCdSpecDataEnd,
// kPsxCdSpecError. CDF-5b: only Done, DataEnd and Error are ever tested.
enum PsxCdFsEvent : int32_t {
  kPsxCdEventComplete = 0,  // spec 0x0010 -- opened, enabled, tested by nothing
  kPsxCdEventDone = 1,      // spec 0x0020
  kPsxCdEventDataReady = 2, // spec 0x0040 -- opened, enabled, tested by nothing
  kPsxCdEventDataEnd = 3,   // spec 0x0080
  kPsxCdEventError = 4,     // spec 0x8000
  kPsxCdEventCount = 5,
};

inline constexpr int32_t kPsxCdFsEventClass = static_cast<int32_t>(0xF0000003);

// SHELL-4: the handles psxCdFsOpenEvents obtained, so the boot shell can wait on the same
// two events the file system's own waits use. Ours; the reference keeps them in RAM at a
// fixed address and every reader inside its image is in this file. Out of range gives -1,
// which no TestEvent will match.
int32_t psxCdFsEventHandle(int32_t which);

// -- CDF-2: the error codes this group produces --------------------------------------
//
// The same numbers open and read put in the file control block. A0(A4h), firstfile and
// nextfile write them to a word of their own that nothing in the reference reads.
inline constexpr int32_t kPsxCdErrNoDisc = 0x10;   // the shell is open, or the disc moved
inline constexpr int32_t kPsxCdErrNoEntry = 2;
inline constexpr int32_t kPsxCdErrInval = 0x16;

// -- CDF-1: the published slots ------------------------------------------------------

// A0(96h). AddDevice of the "cdrom" record. NOTHING in the reference calls this, so the
// device exists only when software asks for it (CDF-17).
void psxAddCdRomDevice();

// A0(54h) and A0(71h), which are the same function. Opens the five events, starts the
// driver, waits, and loads the volume.
void psxCdFsInit();

// A0(56h) and A0(72h), and the device's +0x48. CDF-16: it enters a critical section it
// never exits, which is the mirror of psxCdFsInit exiting one it never entered.
void psxCdFsDeinit();

// A0(A6h). One status byte from the drive. Nine tries to ask; the wait for the answer is
// unbounded (CDF-4). Callers test bit 0x10, the shell-open bit, and nothing else.
int32_t psxCdWaitDrive();

// A0(A5h). Seek to `lba`, then read `count` sectors of 0x800 bytes into `dest`.
// CDF-5c: the answer is `count`, not what the driver reported, so a short read cannot be
// observed. Returns -1 when every attempt failed.
int32_t psxCdReadSectors(int32_t count, int32_t lba, void* dest);

// A0(A4h). The first sector of a named file, or -1.
//
// CDF-10: this does NOT upper-case the name and does NOT append ";1", both of which open
// does -- so A0(A4h)("system.cnf") and open(fcb, "system.cnf") do not look for the same
// thing. CDF-18b: the reference reads below the cache when the name is not found; ours
// returns -1.
int32_t psxCdFileFirstSector(const char* name);

// -- CDF-1: the device entry points, three of them published as slots too ------------

// The device's +0x14. CDF-11: `mode` is read by nothing here.
int32_t psxCdFsOpen(PsxFileControlBlock* file, const char* name, uint32_t mode);

// The device's +0x1C. CDF-12: returns 0 and looks at nothing.
int32_t psxCdFsClose(PsxFileControlBlock* file);

// The device's +0x24. CDF-13: length, position and the file's size are all measured
// against 0x800, and reading past the end is -1 rather than 0.
int32_t psxCdFsRead(PsxFileControlBlock* file, void* dest, int32_t length);

// The device's +0x34, and A0(62h). CDF-1: `file` is read by nothing.
PsxDirEntry* psxCdFsFirstFile(PsxFileControlBlock* file, const char* name,
                              PsxDirEntry* entry);

// The device's +0x38, and A0(63h). CDF-1: `file` is read by nothing.
PsxDirEntry* psxCdFsNextFile(PsxFileControlBlock* file, PsxDirEntry* entry);

// The device's +0x40, and A0(64h). CDF-15: it stores the string and validates nothing,
// so what it returns is whether a disc is readable, not whether the path exists.
int32_t psxCdFsSetDir(PsxFileControlBlock* file, const char* name);

// -- CDF-2, CDF-20: the state, for tests ---------------------------------------------
//
// CDF-7a: the cache is one flat byte array, not an array of structs, so that an entry's
// name spilling into the next entry's hole stays defined. These are how it is read.
int32_t psxCdEntryLba(int32_t index);
int32_t psxCdEntrySize(int32_t index);
const char* psxCdEntryName(int32_t index);

int32_t psxCdDirCount();
int32_t psxCdDirNumber();
int32_t psxCdPathCount();
const PsxCdPathEntry* psxCdPathTable();
int32_t psxCdVolumeStamp();
int32_t psxCdFsError();
const char* psxCdCurrentDir();

// CDF-6. Exposed because psxCdFsInit calls it last and tests need it alone.
int32_t psxCdLoadVolume();

// CDF-16. psxCdFsInit's two halves, so a test can open the events without spinning
// 50000 times or waiting on a driver that is not there.
void psxCdFsOpenEvents();

// Drops every cached volume, so one test binary can load several discs in a row.
void psxCdFsResetState();

// -- CDF-19: the shim -----------------------------------------------------------------
//
// SYS-11b: every vector crossing goes through a psxRom* wrapper, which is what tests
// substitute. src/boot/cdrom_fs_rom_shim.cpp is the target's;
// tests/cdrom_fs_stub.cpp is the host's.

int32_t psxRomCdAsyncSeek(const uint8_t* msf);
int32_t psxRomCdAsyncRead(int32_t count, void* dest, int32_t mode);
int32_t psxRomCdAsyncGetStatus(uint8_t* status);
int32_t psxRomCdInitDriver();
void psxRomCdFsEnqueueIntr();
void psxRomCdFsDequeueIntr();
int32_t psxRomCdFsOpenEvent(int32_t class_, int32_t spec);
void psxRomCdFsEnableEvent(int32_t handle);
void psxRomCdFsCloseEvent(int32_t handle);
int32_t psxRomCdFsTestEvent(int32_t handle);
void psxRomCdFsSystemError(int32_t letter, int32_t code);

// CDF-19a: the uncached alias of a RAM address. A0(7Eh) delivers a sector by DMA, which
// writes RAM and not the cache, so anything that reads a buffer the drive filled has to
// read it uncached. Every buffer address in the reference is already a 0xA000xxxx one
// (docs/analysis/49 3); ours are ordinary objects, so the alias is applied here. The host
// substitutes the identity.
void* psxRomUncachedAlias(void* address);

// CDF-16's two syscalls are group 2's psxRomEnterCriticalSection and
// psxRomExitCriticalSection, declared in <psx/cdrom_cmd.hpp>. Not duplicated here: a
// `syscall` is an instruction, so there is one right way to raise it and no reason for
// this group to own a second copy.

}  // extern "C"
