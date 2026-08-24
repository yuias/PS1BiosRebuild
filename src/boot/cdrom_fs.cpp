// The CD-ROM's file system: the "cdrom" device and the ten A0 slots around it.
//
// Implements docs/spec/39-cdrom-file-system.md, group 3 of the three
// docs/analysis/43-cdrom-survey.md names.
//
// SYS-11a: ROM-resident, and it has to be -- every entry point here is either an
// A-function or an address in a device record an A-function publishes, and a `jal`
// between them could not cross a region boundary.
//
// Nothing here touches a register or issues a command. The drive is reached through
// A0(78h)/A0(7Ch)/A0(7Eh) and answers through TestEvent, all of them via the psxRom*
// wrappers in cdrom_fs_rom_shim.cpp -- which is what makes the rest of this file
// host-testable against a synthetic ISO image (CDF-19).

#include <psx/cdrom_fs.hpp>

#include <psx/cdrom.hpp>      // kPsxCdSpecComplete
#include <psx/cdrom_cmd.hpp>  // the other four specs
#include <psx/console.hpp>    // psxDeviceTextAddr, psxDeviceOpAddr, psxRomAddDevice
#include <psx/ctype.hpp>
#include <psx/mem.hpp>
#include <psx/rom_section.hpp>
#include <psx/string.hpp>


PSX_ROM_UNIT

namespace {

// -- CDF-2: the state -----------------------------------------------------------------

// One buffer, three uses: the volume descriptor, then the path table, then whatever
// directory loadDirectory last read. Anything wanting the descriptor back has to re-read
// it, which is the reference's arrangement too.
alignas(4) uint8_t g_sector[kPsxCdSectorBytes];

// CDF-19a: A0(7Eh) fills g_sector by DMA, which writes RAM and leaves the cache holding
// whatever was there before -- and the kernel's own zeroing of .bss is enough to put it
// there. Every read of the buffer therefore goes through the uncached alias. The
// reference has the same requirement and meets it by addressing every one of its buffers
// as 0xA000xxxx in the first place (docs/analysis/49 3).
uint8_t* sector() { return static_cast<uint8_t*>(psxRomUncachedAlias(g_sector)); }

// CDF-7a: flat, not an array of structs. An entry's name runs from +0x0C and is allowed
// to spill into the NEXT entry's four-byte hole, which nothing writes and nothing reads;
// as separate objects that spill would be an out-of-bounds write. The four trailing
// bytes stand in for the reference's fortieth-entry spill into the path table, which
// lands on a field nothing reads and is harmless there.
uint8_t g_dirCache[kPsxCdDirEntries * kPsxCdDirEntryBytes + 4];
int32_t g_dirCount;
int32_t g_dirNumber;  // one-based; 0 means nothing is cached

PsxCdPathEntry g_pathTable[kPsxCdPathEntries];
int32_t g_pathCount;

// Written by loadVolume, read by nothing anywhere in the reference image (49 §3). Kept
// because a third party could read the reference's words, and because leaving them out
// would hide that the root's LBA is computed and then discarded -- PROTO-8's lesson.
int32_t g_pathTableBytes;
int32_t g_pathTableLba;
int32_t g_rootLba;

int32_t g_stamp;
int32_t g_error;

char g_currentDir[kPsxCdPathBytes];
char g_fullPath[kPsxCdPathBytes];
char g_pattern[kPsxCdPatternBytes + 1];

int32_t g_cursor;       // CDF-8a: written by EVERY successful lookup, open's included
int32_t g_listingDir;   // which directory firstfile was listing
int32_t g_listingFirst; // set by firstfile, cleared by nextfile

int32_t g_event[kPsxCdEventCount];

// -- Small helpers ---------------------------------------------------------------------

// CDF-18a: the reference bounds none of its string copies. Every one here stops at its
// buffer and terminates, so the excess is dropped rather than written into the next
// object. `capacity` counts the terminator.
int32_t copyBounded(char* dst, int32_t capacity, const char* src, int32_t upper) {
  int32_t n = 0;
  while (src[n] != '\0' && n < capacity - 1) {
    dst[n] = upper != 0 ? static_cast<char>(psxToupper(src[n])) : src[n];
    ++n;
  }
  dst[n] = '\0';
  return n;
}

// Appends what fits, for the same reason.
void appendBounded(char* dst, int32_t capacity, const char* src) {
  int32_t n = psxStrlen(dst);
  int32_t i = 0;
  while (src[i] != '\0' && n < capacity - 1) {
    dst[n] = src[i];
    ++n;
    ++i;
  }
  dst[n] = '\0';
}

// Both on-disc formats store their multi-byte fields twice, little-endian first. Every
// field this group reads is taken from the little-endian half.
int32_t leWord(const uint8_t* p) {
  return static_cast<int32_t>(static_cast<uint32_t>(p[0]) |
                              (static_cast<uint32_t>(p[1]) << 8) |
                              (static_cast<uint32_t>(p[2]) << 16) |
                              (static_cast<uint32_t>(p[3]) << 24));
}

uint8_t* entryAt(int32_t index) { return &g_dirCache[index * kPsxCdDirEntryBytes]; }

void storeEntryWord(int32_t index, int32_t offset, int32_t value) {
  uint8_t* e = entryAt(index) + offset;
  const uint32_t v = static_cast<uint32_t>(value);
  e[0] = static_cast<uint8_t>(v);
  e[1] = static_cast<uint8_t>(v >> 8);
  e[2] = static_cast<uint8_t>(v >> 16);
  e[3] = static_cast<uint8_t>(v >> 24);
}

int32_t loadEntryWord(int32_t index, int32_t offset) {
  return leWord(entryAt(index) + offset);
}

// -- CDF-5a: the address the drive takes ----------------------------------------------

// lba + 150 split by 4500 and 75, each field packed one decimal digit per nibble. The
// reference builds the two multiplications out of shifts because their multipliers are
// constants; the results are identical and HEAP-0 is about behaviour, not encoding.
void bcdMsf(int32_t lba, uint8_t* out) {
  const int32_t minutes = lba / 4500;
  const int32_t rest = lba - minutes * 4500;
  const int32_t seconds = rest / 75;
  const int32_t frames = rest - seconds * 75;

  out[0] = static_cast<uint8_t>((minutes / 10) * 16 + minutes % 10);
  out[1] = static_cast<uint8_t>((seconds / 10) * 16 + seconds % 10);
  out[2] = static_cast<uint8_t>((frames / 10) * 16 + frames % 10);
}

// -- CDF-5b: the waits ------------------------------------------------------------------

enum WaitResult : int32_t {
  kWaitDone = 0,
  kWaitError = 1,
  kWaitDataEnd = 2,
};

// Unbounded on purpose. kPsxCdIssueTries bounds OFFERING a command, because CDC-2a
// refuses with 0 while the token is not idle; nothing at all bounds the answer.
int32_t waitForDrive(int32_t withDataEnd) {
  for (;;) {
    if (psxRomCdFsTestEvent(g_event[kPsxCdEventDone]) == 1) {
      return kWaitDone;
    }
    if (psxRomCdFsTestEvent(g_event[kPsxCdEventError]) == 1) {
      return kWaitError;
    }
    if (withDataEnd != 0 && psxRomCdFsTestEvent(g_event[kPsxCdEventDataEnd]) == 1) {
      return kWaitDataEnd;
    }
  }
}

// -- CDF-6b, CDF-7: the two parsers ------------------------------------------------------

// CDF-6c: the parent number is the SUM of the field's two bytes where the field is a
// little-endian sixteen-bit value. It agrees for every parent below 256 and disagrees
// above -- and the loop below stops at 44 directories, so the input that would expose it
// cannot occur. Reproduced as written: it is exact arithmetic with no undefined
// behaviour, and rewriting it would leave the code disagreeing with the reference for a
// reason no reader could check.
int32_t pathParent(const uint8_t* rec) {
  return (static_cast<int32_t>(rec[6]) + static_cast<int32_t>(rec[7])) & 0xFFFF;
}

void parsePathTable() {
  const uint8_t* rec = sector();
  const uint8_t* end = rec + kPsxCdSectorBytes;
  int32_t n = 1;

  while (rec < end && rec[0] != 0 && n != kPsxCdPathEntries + 1) {
    PsxCdPathEntry* e = &g_pathTable[n - 1];
    e->number = n;
    e->parent = pathParent(rec);
    e->lba = leWord(rec + 2);

    // The name field holds ISO's 31-character maximum and its terminator exactly, so
    // this is the one copy in the group that cannot overrun (CDF-6b). Bounded anyway --
    // a malformed record may claim any length.
    int32_t len = rec[0];
    if (len > kPsxCdPathNameBytes - 1) {
      len = kPsxCdPathNameBytes - 1;
    }
    psxMemcpy(e->name, rec + 8, len);
    e->name[len] = '\0';

    // ISO pads a record to an even length.
    rec += rec[0] + 8 + (rec[0] & 1);
    ++n;
  }

  // Nothing distinguishes "the table ended" from "the forty-fifth record arrived" from
  // "the sector ran out", and loadVolume answers 1 for all three (CDF-6b).
  g_pathCount = n - 1;
}

// CDF-6c's other half: the first record whose parent matches and whose name compares
// equal, answered as its own one-based number. -1 when nothing matches.
int32_t findChildDirectory(int32_t parent, const char* name) {
  for (int32_t i = 0; i < g_pathCount; ++i) {
    if (g_pathTable[i].parent == parent && psxStrcmp(name, g_pathTable[i].name) == 0) {
      return i + 1;
    }
  }
  return -1;
}

// CDF-7. Returns 1, or -1 when the sector could not be read -- never 0, which is what
// CDF-7b's caller tests against.
int32_t loadDirectory(int32_t number) {
  if (number == g_dirNumber) {
    return 1;
  }
  if (number < 1 || number > g_pathCount) {
    return -1;
  }
  if (psxCdReadSectors(1, g_pathTable[number - 1].lba, g_sector) != 1) {
    return -1;
  }

  const uint8_t* rec = sector();
  const uint8_t* end = rec + kPsxCdSectorBytes;
  int32_t i = 0;

  while (rec[0] != 0) {
    storeEntryWord(i, kPsxCdDirLbaOffset, leWord(rec + 2));
    storeEntryWord(i, kPsxCdDirSizeOffset, leWord(rec + 10));

    // The name is length-prefixed at +0x20 and is NOT terminated in the record, so this
    // is a counted copy rather than a string one.
    //
    // CDF-7a: fifteen characters fit -- twelve in the entry and three in the next
    // entry's hole. The reference bounds nothing here and a level 2 disc corrupts its
    // own cache; CDF-18a truncates instead.
    int32_t len = rec[0x20];
    if (len > kPsxCdDirNameBytes - 1) {
      len = kPsxCdDirNameBytes - 1;
    }
    psxMemcpy(entryAt(i) + kPsxCdDirNameOffset, rec + 0x21, len);
    entryAt(i)[kPsxCdDirNameOffset + len] = '\0';

    rec += rec[0];
    ++i;
    if (rec >= end || i >= kPsxCdDirEntries) {
      break;
    }
  }

  // Both truncations answer success, and so does a directory whose first record has
  // length zero -- which caches as empty and sticks (CDF-7).
  g_dirNumber = number;
  g_dirCount = i;
  return 1;
}

// -- CDF-9: the wildcard compare ----------------------------------------------------------

// '?' is in the CALLER's name, matching any character of the entry's, so there is no way
// to ask for a literal '?'. One trailing '?' matches the whole rest of the entry, which
// is what makes firstfile's padding work.
int32_t matchEntryName(const char* entryName, const char* pattern) {
  int32_t i = 0;
  while (entryName[i] != '\0') {
    if (pattern[i] != '?' && pattern[i] != entryName[i]) {
      return 0;
    }
    ++i;
  }
  return (pattern[i] == '\0' || pattern[i] == '?') ? 1 : 0;
}

// -- CDF-8: the path walk -----------------------------------------------------------------

int32_t resolveName(int32_t start, const char* name) {
  // Separators are backslashes, and a relative name is joined to the current directory
  // unconditionally -- so with the initial empty current directory the result is
  // "\NAME", which is why the walk starts one character in.
  if (name[0] == '\\') {
    copyBounded(g_fullPath, kPsxCdPathBytes, name, 0);
  } else {
    copyBounded(g_fullPath, kPsxCdPathBytes, g_currentDir, 0);
    appendBounded(g_fullPath, kPsxCdPathBytes, "\\");
    appendBounded(g_fullPath, kPsxCdPathBytes, name);
  }

  char component[kPsxCdComponentBytes];
  component[0] = '\0';

  const char* p = &g_fullPath[1];
  int32_t dir = 1;  // the root, which is path table entry 1
  int32_t parts = 0;

  for (;;) {
    int32_t n = 0;
    while (p[n] != '\0' && p[n] != '\\' && n < kPsxCdComponentBytes - 1) {
      component[n] = p[n];
      ++n;
    }
    const char terminator = p[n];
    component[n] = '\0';
    p += n;

    if (terminator != '\\') {
      break;
    }
    p += 1;

    dir = findChildDirectory(dir, component);
    if (dir == -1) {
      component[0] = '\0';
      break;
    }
    // Only components followed by a separator are counted, so seven directories and a
    // file pass and eight directories and a file do not.
    ++parts;
    if (parts >= kPsxCdMaxPathParts) {
      break;
    }
  }

  if (parts >= kPsxCdMaxPathParts || component[0] == '\0') {
    return -1;
  }

  // CDF-7b: loadDirectory reports failure as -1 and this tests 0, so the guard never
  // fires. An unreadable directory falls through to a scan of the PREVIOUS directory's
  // entries, with its count still in place -- which can succeed. Reproduced: the outcome
  // is a wrong answer, not undefined behaviour.
  if (loadDirectory(dir) == 0) {
    return -1;
  }

  for (int32_t i = start; i < g_dirCount; ++i) {
    if (matchEntryName(psxCdEntryName(i), component) != 0) {
      // CDF-8a: every successful lookup writes the cursor, open's included, so an open
      // between two nextfile calls moves the listing. The memory card's defect exactly,
      // in code that shares nothing with it.
      g_cursor = i;
      return i;
    }
  }
  return -1;
}

// CDF-17: the shared do-nothing stub. Returns 0, which FILE-5 reads as success.
int32_t unimplementedOp() { return 0; }

}  // namespace

extern "C" {

// -- CDF-2: the accessors -----------------------------------------------------------------

int32_t psxCdEntryLba(int32_t index) { return loadEntryWord(index, kPsxCdDirLbaOffset); }

int32_t psxCdEntrySize(int32_t index) {
  return loadEntryWord(index, kPsxCdDirSizeOffset);
}

const char* psxCdEntryName(int32_t index) {
  return reinterpret_cast<const char*>(entryAt(index) + kPsxCdDirNameOffset);
}

int32_t psxCdDirCount() { return g_dirCount; }
int32_t psxCdDirNumber() { return g_dirNumber; }
int32_t psxCdPathCount() { return g_pathCount; }
const PsxCdPathEntry* psxCdPathTable() { return g_pathTable; }
int32_t psxCdVolumeStamp() { return g_stamp; }
int32_t psxCdFsError() { return g_error; }
const char* psxCdCurrentDir() { return g_currentDir; }

void psxCdFsResetState() {
  psxBzero(g_dirCache, static_cast<int32_t>(sizeof g_dirCache));
  psxBzero(g_pathTable, static_cast<int32_t>(sizeof g_pathTable));
  g_dirCount = 0;
  g_dirNumber = 0;
  g_pathCount = 0;
  g_pathTableBytes = 0;
  g_pathTableLba = 0;
  g_rootLba = 0;
  g_stamp = 0;
  g_error = 0;
  g_cursor = 0;
  g_listingDir = 0;
  g_listingFirst = 0;
  g_currentDir[0] = '\0';
  g_fullPath[0] = '\0';
  g_pattern[0] = '\0';
}

// -- CDF-4: A0(A6h) ------------------------------------------------------------------------

int32_t psxCdWaitDrive() {
  uint8_t status = 0;
  int32_t n = kPsxCdStatusTries;

  // The nine bound the ASKING: A0(7Ch) refuses with 0 while the driver is busy
  // (CDC-2a). What bounds the reply is nothing.
  while (psxRomCdAsyncGetStatus(&status) == 0) {
    if (--n <= 0) {
      break;
    }
  }
  if (n <= 0) {
    psxRomCdFsSystemError('D', 0x1F);
    return -1;
  }

  // The reference's trailing `if (n > 0) goto loop; return status` is not reproduced as
  // a branch: n cannot be <= 0 here, so the arm decides nothing. CDC-11d's precedent.
  if (waitForDrive(0) == kWaitError) {
    psxRomCdFsSystemError('D', 0x20);
    return -1;
  }
  // The byte was written asynchronously, by INT3 through the pointer passed above
  // (CDC-11a) -- so it belongs to the command this call issued, provided the event that
  // ended the wait does too. Nothing checks that.
  return status;
}

// -- CDF-5: A0(A5h) ------------------------------------------------------------------------

int32_t psxCdReadSectors(int32_t count, int32_t lba, void* dest) {
  for (int32_t attempt = 0; attempt < kPsxCdCommandTries; ++attempt) {
    uint8_t msf[3];
    bcdMsf(lba + kPsxCdLbaOffset, msf);

    int32_t n = kPsxCdIssueTries;
    while (psxRomCdAsyncSeek(msf) == 0) {
      if (--n <= 0) {
        break;
      }
    }
    if (n <= 0) {
      psxRomCdFsSystemError('D', 0x0B);
      return -1;
    }
  
    // The seek waits on done and error; the read below waits on data-end as well.
    // Neither tests 0x10 or 0x40, because both belong to paths a driver-transferred read
    // never takes (CDF-5b).
    if (waitForDrive(0) == kWaitError) {
      psxRomCdFsSystemError('D', 0x0C);
      continue;
    }
  
    n = kPsxCdIssueTries;
    // Mode 0x80 is double speed with 2048-byte sectors, and it is driver-transferred --
    // CDC-7 picks kPsxCdCmdReadN and DMAs each sector.
    while (psxRomCdAsyncRead(count, dest, 0x80) == 0) {
      if (--n <= 0) {
        break;
      }
    }
    if (n <= 0) {
      psxRomCdFsSystemError('D', 0x0C);
      return -1;
    }

      // Done here means the Pause CDC-12b issues once the last sector has landed, so one
    // event covers the whole transfer and the per-sector 0x10 is not needed.
    const int32_t wait = waitForDrive(1);
    if (wait == kWaitDone) {
      // CDF-5c: the ANSWER is the argument. A0(7Eh)'s own result is used only as "was
      // the command accepted", so a short read cannot be reported.
      return count;
    }
    if (wait == kWaitDataEnd) {
      psxRomCdFsSystemError('D', 0x17);
      return -1;
    }
    // An error retries the whole command, seek included.
    psxRomCdFsSystemError('D', 0x16);
  }

  psxRomCdFsSystemError('D', 0x0C);
  return -1;
}

// -- CDF-6: loadVolume ---------------------------------------------------------------------

int32_t psxCdLoadVolume() {
  if (psxCdReadSectors(1, kPsxCdVolumeLba, g_sector) != 1) {
    return 0;
  }
  // LBA 0x10 and "CD001" are ISO 9660's, at the standard place and with the standard
  // identifier, which is what settles the on-disc format.
  if (psxMemcmp(&sector()[1], "CD001", 5) != 0) {
    return 0;
  }

  g_pathTableBytes = leWord(&sector()[kPsxCdPvdPathTableBytes]);
  // Unaligned, at descriptor offsets 0x9E-0xA1, so the reference assembles it a byte at
  // a time. Little-endian like every other field -- the byte-wise read is about
  // alignment, not byte order.
  g_rootLba = leWord(&sector()[kPsxCdPvdRootExtent]);
  g_stamp = leWord(&sector()[kPsxCdPvdVolumeSize]);
  g_pathTableLba = leWord(&sector()[kPsxCdPvdPathTableLba]);

  // The second read is the type-L PATH TABLE. The root directory is never read here --
  // every directory including the root is reached through the table.
  if (psxCdReadSectors(1, g_pathTableLba, g_sector) != 1) {
    return 0;
  }

  // CDF-6a: seeded with the volume space size, then every word of the path table's first
  // sector. "The same disc" therefore means "the same total size and the same first
  // 0x800 bytes of path table".
  for (int32_t i = 0; i < kPsxCdSectorBytes; i += 4) {
    g_stamp ^= leWord(&sector()[i]);
  }

  parsePathTable();
  // One-based numbering is what lets 0 mean "nothing is cached".
  g_dirNumber = 0;
  return 1;
}

// -- CDF-10: A0(A4h) ------------------------------------------------------------------------

int32_t psxCdFileFirstSector(const char* name) {
  if ((psxCdWaitDrive() & 0x10) != 0) {
    if (psxCdLoadVolume() == 0) {
      g_error = kPsxCdErrNoDisc;
      return -1;
    }
  }

  // No upper-casing and no ";1", both of which open does -- so this and open do not look
  // for the same thing, and only open finds it.
  const int32_t index = resolveName(0, name);

  // resolveName reports failure as -1. open tests == -1 and is right; this tests == 0,
  // which is wrong in both directions. The half reproduced is entry 0 being reported
  // missing -- in a well-formed ISO directory that is the "." record, so no real file is
  // lost to it.
  if (index == 0) {
    g_error = kPsxCdErrNoEntry;
    return -1;
  }
  // CDF-18b: the other half would index the cache at -1, which is undefined and has no
  // result worth having. Refused instead. HEAP-0's two categories, in one function.
  if (index < 0) {
    return -1;
  }
  return psxCdEntryLba(index);
}

// -- CDF-11, CDF-12, CDF-13: open, close, read ------------------------------------------------

int32_t psxCdFsOpen(PsxFileControlBlock* file, const char* name, uint32_t mode) {
  static_cast<void>(mode);  // read by nothing here; FILE-2a's caller puts it in `flags`

  if ((psxCdWaitDrive() & 0x10) != 0) {
    if (psxCdLoadVolume() == 0) {
      file->error = kPsxCdErrNoDisc;
      return -1;
    }
  }

  char upper[kPsxCdOpenNameBytes];
  copyBounded(upper, kPsxCdOpenNameBytes, name, 1);

  // ";1" is appended only when the name has no ';' AT ALL, so "SYSTEM.CNF" and
  // "SYSTEM.CNF;1" are the same file and "X;" is left alone.
  int32_t hasSemicolon = 0;
  for (int32_t i = 0; upper[i] != '\0'; ++i) {
    if (upper[i] == ';') {
      hasSemicolon = 1;
      break;
    }
  }
  if (hasSemicolon == 0) {
    appendBounded(upper, kPsxCdOpenNameBytes, ";1");
  }

  const int32_t index = resolveName(0, upper);
  if (index == -1) {
    file->error = kPsxCdErrNoEntry;
    return -1;
  }

  file->position = 0;
  file->error = 0;
  file->size = static_cast<uint32_t>(psxCdEntrySize(index));
  // DIR-9d: the memory card writes its directory ENTRY INDEX to this same word. Two
  // devices, two meanings, one offset -- safe because only the owner reads it back.
  file->entry = psxCdEntryLba(index);
  // FILE-2a and SIO-5a established +0x04 as the unit number the filename's device prefix
  // carried. This overwrites it with the volume stamp, and read compares the two, so the
  // unit number is gone from the block afterwards.
  file->unit = static_cast<uint32_t>(g_stamp);
  return 0;
}

int32_t psxCdFsClose(PsxFileControlBlock* file) {
  // CDF-12: three instructions in the reference, and the only one with an effect is the
  // return. It stores its argument to a stack slot no one allocated -- outside any object
  // we own, so HEAP-0's undefined-behaviour half, and nothing can observe it.
  static_cast<void>(file);
  return 0;
}

int32_t psxCdFsRead(PsxFileControlBlock* file, void* dest, int32_t length) {
  // Everything is measured against 0x800 -- the length, the position and the file's own
  // size -- so a one-byte read is an error rather than a short read. The memory card
  // silently moves a whole frame for the same request (FIO-4).
  if (length % kPsxCdSectorBytes != 0) {
    file->error = kPsxCdErrInval;
    return -1;
  }
  if (file->position % kPsxCdSectorBytes != 0) {
    file->error = kPsxCdErrInval;
    return -1;
  }
  // Reading past the end is -1, not 0, so a caller looping until read returns 0 never
  // terminates. A read starting exactly at the end fails too.
  if (static_cast<uint32_t>(file->position) >= file->size) {
    file->error = kPsxCdErrInval;
    return -1;
  }

  if ((psxCdWaitDrive() & 0x10) != 0) {
    if (psxCdLoadVolume() == 0) {
      file->error = kPsxCdErrNoDisc;
      return -1;
    }
  }
  // A disc swapped between open and read is caught here, and reported as 0x10 -- the
  // same code as "the shell is open", which is the only other way to get it.
  if (static_cast<uint32_t>(g_stamp) != file->unit) {
    file->error = kPsxCdErrNoDisc;
    return -1;
  }

  // The remainder was refused above, so this division is exact.
  const int32_t sectors = length / kPsxCdSectorBytes;
  const int32_t lba = file->entry + file->position / kPsxCdSectorBytes;
  if (psxCdReadSectors(sectors, lba, dest) != sectors) {
    file->error = kPsxCdErrNoDisc;
    return -1;
  }

  // The transfer was whole sectors and the count is clamped to the file, so the device
  // writes past the end of the FILE into the caller's buffer -- which is `length` bytes
  // and so large enough -- and says it did not. Only the count is a lie.
  const int32_t left = static_cast<int32_t>(file->size) - file->position;
  const int32_t moved = length < left ? length : left;
  file->position += moved;
  return moved;
}

// -- CDF-14: firstfile and nextfile ------------------------------------------------------------

PsxDirEntry* psxCdFsNextFile(PsxFileControlBlock* file, PsxDirEntry* entry) {
  // CDF-1: stored to a frame slot and never loaded back.
  static_cast<void>(file);

  if ((psxCdWaitDrive() & 0x10) != 0) {
    const int32_t was = g_stamp;
    if (psxCdLoadVolume() == 0) {
      g_error = kPsxCdErrNoDisc;
      return nullptr;
    }
    if (was != g_stamp) {
      g_error = kPsxCdErrNoDisc;
      // The OLD stamp goes back over the freshly loaded one, so the next call reloads
      // the new disc, compares against this restored value and fails the same way.
      // Nothing in this group clears it; only open or read, which write the stamp
      // through loadVolume and leave it, can. CDF-1a's dead function is the only code
      // that would have undone it.
      g_stamp = was;
      return nullptr;
    }
  }

  // Notices that the DIRECTORY changed, not that the position did -- so CDF-8a's shared
  // cursor is invisible to it.
  if (g_listingFirst == 0 && g_dirNumber != g_listingDir) {
    return nullptr;
  }
  g_listingFirst = 0;

  const int32_t i = resolveName(g_cursor + 1, g_pattern);
  if (i == -1) {
    g_error = kPsxCdErrNoEntry;
    return nullptr;
  }
  g_cursor = i;

  entry->attribute = 0;
  entry->size = static_cast<uint32_t>(psxCdEntrySize(i));
  entry->head = static_cast<uint32_t>(psxCdEntryLba(i));
  // DAPI-5's name field is 0x14 bytes and CDF-7a bounds a cached name to fifteen
  // characters, so this cannot overrun.
  psxStrcpy(entry->name, psxCdEntryName(i));
  // +0x1C, the link the card's listing writes, is not written here.
  return entry;
}

PsxDirEntry* psxCdFsFirstFile(PsxFileControlBlock* file, const char* name,
                              PsxDirEntry* entry) {
  if (psxCdLoadVolume() == 0) {
    g_error = kPsxCdErrNoDisc;
    return nullptr;
  }

  if (name[0] == '\0') {
    // An empty name becomes twenty '?' and matches everything.
    for (int32_t i = 0; i < kPsxCdPatternBytes; ++i) {
      g_pattern[i] = '?';
    }
    g_pattern[kPsxCdPatternBytes] = '\0';
  } else {
    int32_t n = 0;
    while (name[n] != '\0' && name[n] != '*' && n < kPsxCdPatternBytes) {
      g_pattern[n] = static_cast<char>(psxToupper(name[n]));
      ++n;
    }
    // '*' is a prefix wildcard and it works by padding to twenty '?', which CDF-9's
    // "one trailing '?' matches the rest" then applies to a shorter name.
    if (name[n] == '*') {
      while (n < kPsxCdPatternBytes) {
        g_pattern[n] = '?';
        ++n;
      }
    }
    g_pattern[n] = '\0';
  }

  // The cursor starts at 0 and nextfile searches from cursor + 1, so entry 0 can never
  // be listed. In an ISO directory that is the "." record; "..", at index 1, is listed.
  g_cursor = 0;
  g_listingFirst = 1;
  PsxDirEntry* const found = psxCdFsNextFile(file, entry);
  g_listingDir = g_dirNumber;
  return found;
}

// -- CDF-15: the +0x40 entry point --------------------------------------------------------------

int32_t psxCdFsSetDir(PsxFileControlBlock* file, const char* name) {
  static_cast<void>(file);  // CDF-1: unread

  // No lookup and no existence check: what this returns is whether a DISC is readable,
  // not whether the path is. An empty name resets to the root, because the terminator is
  // written unconditionally.
  copyBounded(g_currentDir, kPsxCdPathBytes, name, 1);
  return psxCdLoadVolume();
}

// -- CDF-16: the init and the deinit --------------------------------------------------------------

void psxCdFsOpenEvents() {
  psxRomCdFsEnqueueIntr();

  static const int32_t kSpecs[kPsxCdEventCount] = {
      kPsxCdSpecComplete, kPsxCdSpecDone, kPsxCdSpecDataReady, kPsxCdSpecDataEnd,
      kPsxCdSpecError};

  for (int32_t i = 0; i < kPsxCdEventCount; ++i) {
    g_event[i] = psxRomCdFsOpenEvent(kPsxCdFsEventClass, kSpecs[i]);
  }
  // OpenEvent leaves the event disabled, which is why the second pass exists.
  for (int32_t i = 0; i < kPsxCdEventCount; ++i) {
    psxRomCdFsEnableEvent(g_event[i]);
  }

  // Exits a critical section it never entered, so it enables interrupts whatever its
  // caller wanted. psxCdFsDeinit is the mirror and enters one it never exits: only
  // deinit-then-init balances.
  psxRomExitCriticalSection();

  // The only initialisation any of CDF-2's state gets. The path table, the cache and the
  // counts are first written by loadVolume.
  g_currentDir[0] = '\0';
}

void psxCdFsInit() {
  // CDF-18c: the reference's boot reaches this twice by two routes and leaks the first
  // five event descriptors. Ours opens them once -- kernelInit does not call it.
  psxCdFsOpenEvents();

  // CDC-4c: the init reports failure once and then succeeds, which is what makes an
  // unbounded poll the right shape rather than a hang.
  while (psxRomCdInitDriver() == 0) {
  }

  // A delay with no observable purpose, reproduced because removing it changes how long
  // the drive has before loadVolume reads a sector, and nothing establishes that the
  // drive does not need it. `volatile` is what stops the compiler deleting it.
  for (volatile int32_t i = 0; i < kPsxCdInitSettle;) {
    i = i + 1;
  }

  psxCdLoadVolume();
}

// SHELL-4: ours. The handles are this file's own state and the shell waits on two of them.
int32_t psxCdFsEventHandle(int32_t which) {
  if (which < 0 || which >= kPsxCdEventCount) {
    return -1;
  }
  return g_event[which];
}

void psxCdFsDeinit() {
  psxRomEnterCriticalSection();
  for (int32_t i = 0; i < kPsxCdEventCount; ++i) {
    psxRomCdFsCloseEvent(g_event[i]);
  }
  psxRomCdFsDequeueIntr();
  // No exit. CDF-16.
}

// -- CDF-17: A0(96h) ------------------------------------------------------------------------------

void psxAddCdRomDevice() {
  PsxDevice device;
  const PsxTargetAddr stub = psxDeviceOpAddr(&unimplementedOp);

  device.name = psxDeviceTextAddr("cdrom");
  // kPsxDeviceBlock | kPsxDeviceDirect. Bit 0x04 is set by no other device analysed and
  // read by nothing; carried because FILE-3 defines it and a third party could test it.
  device.flags = 0x14;
  device.block_size = kPsxCdSectorBytes;
  device.description = psxDeviceTextAddr("CD-ROM");

  // The device's init does NOTHING -- what sets this subsystem up is psxCdFsInit, which
  // AddDevice does not reach.
  device.init = stub;
  device.open = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsOpen));
  device.transfer = stub;
  device.close = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsClose));
  device.ioctl = stub;
  device.read = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsRead));
  device.write = stub;
  device.erase = stub;
  device.undelete = stub;
  device.firstfile =
      psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsFirstFile));
  device.nextfile = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsNextFile));
  device.format = stub;
  // The only device that populates +0x40, and it is chdir (CDF-15).
  device.op40 = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsSetDir));
  device.rename = stub;
  device.deinit = psxDeviceEntryAddr(reinterpret_cast<const void*>(&psxCdFsDeinit));
  device.op4C = stub;

  psxRomAddDevice(&device);
}

}  // extern "C"
