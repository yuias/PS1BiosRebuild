// Tests for docs/spec/39-cdrom-file-system.md.
//
// CDF-20: the drive is eleven calls (CDF-19), so a host can drive the whole file system
// against an ISO image built in memory. Everything below is a real ISO 9660 structure --
// a primary volume descriptor at LBA 0x10, a type-L path table, and directory records --
// so the format claims are checked against the format and not against our own reading of
// it. The BCD address the seek carries is decoded back to an LBA in the stub, so CDF-5a
// is exercised by every single read.

#include "cdrom_fs_stub.hpp"
#include "console_stub.hpp"
#include "device_stub.hpp"

#include <psx/file.hpp>
#include <psx/string.hpp>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

void expectEq(long actual, long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s (got %ld, want %ld)\n", static_cast<int>(what.size()),
                what.data(), actual, expected);
    ++failures;
  }
}

// -- Building an ISO image ----------------------------------------------------------------

constexpr int32_t kMainSectors = 0x20;
constexpr int32_t kWideSectors = 0x14;
constexpr int32_t kDeepSectors = 0x20;

uint8_t g_main[kMainSectors * kPsxCdSectorBytes];
uint8_t g_wide[kWideSectors * kPsxCdSectorBytes];
uint8_t g_deep[kDeepSectors * kPsxCdSectorBytes];

void putLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
  p[2] = static_cast<uint8_t>(v >> 16);
  p[3] = static_cast<uint8_t>(v >> 24);
}

// ISO stores its 32-bit fields twice, little-endian then big-endian. The file system
// reads the little-endian half of every one of them, and writing both is what proves it.
void putBoth32(uint8_t* p, uint32_t v) {
  putLe32(p, v);
  p[4] = static_cast<uint8_t>(v >> 24);
  p[5] = static_cast<uint8_t>(v >> 16);
  p[6] = static_cast<uint8_t>(v >> 8);
  p[7] = static_cast<uint8_t>(v);
}

int32_t nameLength(const char* name) {
  int32_t n = 0;
  while (name[n] != '\0') {
    ++n;
  }
  return n;
}

// A directory record: 33 fixed bytes, the name, and a pad to an even length.
int32_t emitDirRecord(uint8_t* p, uint32_t lba, uint32_t size, const char* name,
                      int32_t nameLen) {
  const int32_t len = 33 + nameLen + ((33 + nameLen) & 1);
  for (int32_t i = 0; i < len; ++i) {
    p[i] = 0;
  }
  p[0] = static_cast<uint8_t>(len);
  putBoth32(p + 2, lba);
  putBoth32(p + 10, size);
  p[32] = static_cast<uint8_t>(nameLen);
  for (int32_t i = 0; i < nameLen; ++i) {
    p[33 + i] = static_cast<uint8_t>(name[i]);
  }
  return len;
}

int32_t emitFile(uint8_t* p, uint32_t lba, uint32_t size, const char* name) {
  return emitDirRecord(p, lba, size, name, nameLength(name));
}

// A type-L path table record: 8 fixed bytes, the name, and a pad to an even length.
// `parentLow` and `parentHigh` are written separately so CDF-6c's sum can be provoked.
int32_t emitPathRecord(uint8_t* p, uint32_t lba, uint8_t parentLow, uint8_t parentHigh,
                       const char* name, int32_t nameLen) {
  const int32_t len = 8 + nameLen + (nameLen & 1);
  for (int32_t i = 0; i < len; ++i) {
    p[i] = 0;
  }
  p[0] = static_cast<uint8_t>(nameLen);
  putLe32(p + 2, lba);
  p[6] = parentLow;
  p[7] = parentHigh;
  for (int32_t i = 0; i < nameLen; ++i) {
    p[8 + i] = static_cast<uint8_t>(name[i]);
  }
  return len;
}

void emitPvd(uint8_t* image, uint32_t volumeSize, uint32_t pathTableBytes,
             uint32_t pathTableLba, uint32_t rootLba) {
  uint8_t* p = image + kPsxCdVolumeLba * kPsxCdSectorBytes;
  p[0] = 1;  // descriptor type
  p[1] = 'C';
  p[2] = 'D';
  p[3] = '0';
  p[4] = '0';
  p[5] = '1';
  p[6] = 1;  // version
  putBoth32(p + kPsxCdPvdVolumeSize, volumeSize);
  putBoth32(p + kPsxCdPvdPathTableBytes, pathTableBytes);
  putLe32(p + kPsxCdPvdPathTableLba, pathTableLba);
  // The root directory record, whose extent is at 0x9E -- unaligned, which is why the
  // file system assembles it a byte at a time.
  emitDirRecord(p + 0x9C, rootLba, kPsxCdSectorBytes, "\0", 1);
}

// The one every behavioural test uses.
//
//   \                       LBA 0x12   ".", "..", SYSTEM.CNF;1, SUB
//   \SUB                    LBA 0x13   FIRST.DAT;1, DEEP.DAT;1
//
// SUB's first record is a real file on purpose: CDF-10's "entry 0 is reported missing"
// is only observable when entry 0 is something a caller would ask for.
constexpr uint32_t kSystemCnfLba = 0x14;
constexpr uint32_t kSystemCnfSize = 0x1234;  // two sectors and a bit -- CDF-13's clamp
constexpr uint32_t kFirstDatLba = 0x17;
constexpr uint32_t kDeepDatLba = 0x18;

void buildMainImage() {
  for (uint8_t& b : g_main) {
    b = 0;
  }

  uint8_t* path = g_main + 0x11 * kPsxCdSectorBytes;
  int32_t n = 0;
  n += emitPathRecord(path + n, 0x12, 1, 0, "\0", 1);  // the root, parent 1
  emitPathRecord(path + n, 0x13, 1, 0, "SUB", 3);

  uint8_t* root = g_main + 0x12 * kPsxCdSectorBytes;
  n = 0;
  n += emitDirRecord(root + n, 0x12, kPsxCdSectorBytes, "\0", 1);    // "."
  n += emitDirRecord(root + n, 0x12, kPsxCdSectorBytes, "\1", 1);    // ".."
  n += emitFile(root + n, kSystemCnfLba, kSystemCnfSize, "SYSTEM.CNF;1");
  emitFile(root + n, 0x13, kPsxCdSectorBytes, "SUB");

  uint8_t* sub = g_main + 0x13 * kPsxCdSectorBytes;
  n = 0;
  n += emitFile(sub + n, kFirstDatLba, kPsxCdSectorBytes, "FIRST.DAT;1");
  emitFile(sub + n, kDeepDatLba, kPsxCdSectorBytes, "DEEP.DAT;1");

  emitPvd(g_main, 0x1000, 0x40, 0x11, 0x12);

  // Data sectors, each filled with its own LBA so a read can be checked byte for byte.
  for (int32_t lba = 0x14; lba < kMainSectors; ++lba) {
    uint8_t* d = g_main + lba * kPsxCdSectorBytes;
    for (int32_t i = 0; i < kPsxCdSectorBytes; ++i) {
      d[i] = static_cast<uint8_t>(lba);
    }
  }
}

// Forty-five path records and forty-five directory records, to reach both truncations.
void buildWideImage() {
  for (uint8_t& b : g_wide) {
    b = 0;
  }

  uint8_t* path = g_wide + 0x11 * kPsxCdSectorBytes;
  int32_t n = emitPathRecord(path, 0x12, 1, 0, "\0", 1);
  for (int32_t i = 1; i < 45; ++i) {
    char name[4] = {'D', static_cast<char>('A' + i / 26), static_cast<char>('A' + i % 26),
                    '\0'};
    n += emitPathRecord(path + n, 0x13, 1, 0, name, 3);
  }

  uint8_t* root = g_wide + 0x12 * kPsxCdSectorBytes;
  n = 0;
  for (int32_t i = 0; i < 45; ++i) {
    char name[6] = {'F', static_cast<char>('A' + i / 26), static_cast<char>('A' + i % 26),
                    ';', '1', '\0'};
    n += emitFile(root + n, 0x13, kPsxCdSectorBytes, name);
  }

  emitPvd(g_wide, 0x800, 0x200, 0x11, 0x12);
}

// Eight nested directories for CDF-8's depth limit, one long name for CDF-7a, and one
// path record whose parent field is 256 for CDF-6c.
void buildDeepImage() {
  for (uint8_t& b : g_deep) {
    b = 0;
  }

  uint8_t* path = g_deep + 0x11 * kPsxCdSectorBytes;
  int32_t n = emitPathRecord(path, 0x12, 1, 0, "\0", 1);
  for (int32_t i = 1; i <= 8; ++i) {
    const char name[3] = {'D', static_cast<char>('0' + i), '\0'};
    // Each is the previous one's child, so \D1\D2\...\D8 is eight components deep.
    n += emitPathRecord(path + n, 0x13 + i, static_cast<uint8_t>(i), 0, name, 2);
  }
  // CDF-6c: the field's correct little-endian value is 256; the sum of its bytes is 1.
  emitPathRecord(path + n, 0x12, 0x00, 0x01, "WRAP", 4);

  uint8_t* root = g_deep + 0x12 * kPsxCdSectorBytes;
  n = 0;
  n += emitFile(root + n, 0x13, kPsxCdSectorBytes, "D1");
  // Fifteen characters, which CDF-7a says is exactly what fits.
  n += emitFile(root + n, 0x14, kPsxCdSectorBytes, "ABCDEFGHIJKLM;1");
  // Seventeen, which the reference lets spill into the next entry and CDF-18a
  // truncates to fifteen instead.
  emitFile(root + n, 0x15, kPsxCdSectorBytes, "PQRSTUVWXYZ0123;1");

  for (int32_t i = 1; i <= 8; ++i) {
    uint8_t* d = g_deep + (0x13 + i) * kPsxCdSectorBytes;
    int32_t m = 0;
    if (i < 8) {
      const char name[3] = {'D', static_cast<char>('0' + i + 1), '\0'};
      m += emitFile(d + m, 0x13 + i + 1, kPsxCdSectorBytes, name);
    }
    emitFile(d + m, 0x1C, kPsxCdSectorBytes, "L.D;1");
  }

  emitPvd(g_deep, 0x900, 0x60, 0x11, 0x12);
}

// -- Fixtures -------------------------------------------------------------------------------

void mountMain() {
  psxTestCdReset();
  psxTestCdSetImage(g_main, kMainSectors);
  psxCdFsOpenEvents();
  expectEq(psxCdLoadVolume(), 1, "the main image mounts");
}

PsxFileControlBlock makeFile() {
  PsxFileControlBlock file{};
  return file;
}

// -- CDF-6: the volume ------------------------------------------------------------------------

void testTheVolumeDescriptorIsCheckedForCd001() {
  psxTestCdReset();
  psxTestCdSetImage(g_main, kMainSectors);
  psxCdFsOpenEvents();
  expectEq(psxCdLoadVolume(), 1, "a good descriptor loads");

  g_main[kPsxCdVolumeLba * kPsxCdSectorBytes + 3] = 'X';
  psxTestCdReset();
  psxTestCdSetImage(g_main, kMainSectors);
  expectEq(psxCdLoadVolume(), 0, "a bad identifier is refused");
  g_main[kPsxCdVolumeLba * kPsxCdSectorBytes + 3] = '0';
}

void testTheSecondReadIsThePathTableAndNotTheRoot() {
  mountMain();
  // CDF-6: the root directory is never read by loadVolume. The last sector it asked for
  // is the path table's, at 0x11.
  expectEq(psxTestCdLastLba(), 0x11, "loadVolume's second read is the path table");
  expectEq(psxTestCdReadCount(), 2, "loadVolume reads exactly two sectors");
  expectEq(psxCdPathCount(), 2, "both path records are parsed");
  expectEq(psxCdDirNumber(), 0, "no directory is cached after a volume load");
}

void testTheStampIsSeededWithTheVolumeSize() {
  mountMain();
  const int32_t first = psxCdVolumeStamp();

  // CDF-6a: the seed is the volume space size, so two discs with identical path tables
  // and different sizes are told apart.
  emitPvd(g_main, 0x1001, 0x40, 0x11, 0x12);
  psxTestCdReset();
  psxTestCdSetImage(g_main, kMainSectors);
  psxCdFsOpenEvents();
  psxCdLoadVolume();
  expect(psxCdVolumeStamp() != first, "the stamp follows the volume size");

  emitPvd(g_main, 0x1000, 0x40, 0x11, 0x12);
}

void testTheSeekAddressRoundTripsThroughBcd() {
  mountMain();
  // CDF-5a: the stub decodes the BCD triple back to an LBA, so this passing at all means
  // the pre-gap and the packing are both right.
  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "SYSTEM.CNF", 0), 0, "open finds the file");

  uint8_t buffer[kPsxCdSectorBytes];
  expectEq(psxCdFsRead(&file, buffer, kPsxCdSectorBytes),
           static_cast<long>(kPsxCdSectorBytes), "one sector reads");
  expectEq(psxTestCdLastLba(), static_cast<long>(kSystemCnfLba),
           "the read lands on the file's first sector");
  expectEq(buffer[0], static_cast<long>(kSystemCnfLba), "and carries that sector's data");
}

// -- CDF-6b, CDF-6c: the path table ------------------------------------------------------------

void testTheParentNumberIsTheSumOfItsTwoBytes() {
  psxTestCdReset();
  psxTestCdSetImage(g_deep, kDeepSectors);
  psxCdFsOpenEvents();
  expectEq(psxCdLoadVolume(), 1, "the deep image mounts");

  // CDF-6c: the record's field is 0x0100, so the correct parent is 256 and the sum of
  // the bytes is 1. Reproduced, and unreachable because the table stops at 44.
  expectEq(psxCdPathCount(), 10, "nine directories and the wrap record");
  expectEq(psxCdPathTable()[9].parent, 1, "the parent is the sum, not the join");
}

void testThePathTableStopsAtFortyFour() {
  psxTestCdReset();
  psxTestCdSetImage(g_wide, kWideSectors);
  psxCdFsOpenEvents();
  expectEq(psxCdLoadVolume(), 1, "a 45-record table still reports success");
  expectEq(psxCdPathCount(), static_cast<long>(kPsxCdPathEntries),
           "and is truncated to 44");
}

void testTheDirectoryCacheStopsAtForty() {
  psxTestCdReset();
  psxTestCdSetImage(g_wide, kWideSectors);
  psxCdFsOpenEvents();
  psxCdLoadVolume();

  PsxFileControlBlock file = makeFile();
  // The 41st file is beyond the cache, so it cannot be found; the 40th can.
  expect(psxCdFsOpen(&file, "FBN;1", 0) == 0, "the fortieth entry is cached");
  expectEq(psxCdDirCount(), static_cast<long>(kPsxCdDirEntries),
           "the cache holds exactly forty");
  expectEq(psxCdFsOpen(&file, "FBO;1", 0), -1, "the forty-first is not");
  expectEq(file.error, static_cast<long>(kPsxCdErrNoEntry), "and reports ENOENT");
}

// -- CDF-7a: the entry's name field --------------------------------------------------------------

void testFifteenCharactersFitAndSixteenDoNot() {
  psxTestCdReset();
  psxTestCdSetImage(g_deep, kDeepSectors);
  psxCdFsOpenEvents();
  psxCdLoadVolume();

  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "ABCDEFGHIJKLM;1", 0), 0,
           "fifteen characters round-trip");

  // CDF-18a: the sixteenth is dropped, so the whole name no longer matches -- where the
  // reference would have corrupted the entry after it.
  expectEq(psxCdFsOpen(&file, "PQRSTUVWXYZ0123;1", 0), -1, "seventeen is truncated");
  expect(psxStrcmp(psxCdEntryName(2), "PQRSTUVWXYZ0123") == 0,
         "and the cached name is the first fifteen");
}

// -- CDF-8: the path walk ---------------------------------------------------------------------

void testASubdirectoryIsWalkedThroughThePathTable() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "\\SUB\\DEEP.DAT;1", 0), 0, "an absolute path resolves");
  expectEq(static_cast<long>(file.entry), static_cast<long>(kDeepDatLba),
           "and lands on the right file");
  expectEq(psxCdDirNumber(), 2, "SUB is what is cached");
}

void testTheCurrentDirectoryIsJoinedToARelativeName() {
  mountMain();
  // CDF-15: no lookup and no check -- what it returns is whether a disc is readable.
  expectEq(psxCdFsSetDir(nullptr, "\\sub"), 1, "setDir succeeds");
  expect(psxStrcmp(psxCdCurrentDir(), "\\SUB") == 0, "and upper-cases the string");

  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "DEEP.DAT;1", 0), 0, "a relative name resolves under it");
  expectEq(static_cast<long>(file.entry), static_cast<long>(kDeepDatLba), "correctly");

  expectEq(psxCdFsSetDir(nullptr, "\\NOWHERE"), 1, "a path that is not there succeeds");
  expectEq(psxCdFsOpen(&file, "DEEP.DAT;1", 0), -1, "and only the later open fails");
}

void testEightComponentsAreRefused() {
  psxTestCdReset();
  psxTestCdSetImage(g_deep, kDeepSectors);
  psxCdFsOpenEvents();
  psxCdLoadVolume();

  PsxFileControlBlock file = makeFile();
  // Seven directories and a file is the deepest that resolves.
  expectEq(psxCdFsOpen(&file, "\\D1\\D2\\D3\\D4\\D5\\D6\\D7\\L.D;1", 0), 0,
           "seven components and a file resolve");
  expectEq(psxCdFsOpen(&file, "\\D1\\D2\\D3\\D4\\D5\\D6\\D7\\D8\\L.D;1", 0), -1,
           "eight components are refused");
}

// -- CDF-9: the wildcard --------------------------------------------------------------------------

void testQuestionMarksMatchAnyCharacter() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "SYSTEM.C??;1", 0), 0, "'?' matches any character");
  expectEq(psxCdFsOpen(&file, "SYSTEM.CNF;?", 0), 0, "including in the version");
  expectEq(psxCdFsOpen(&file, "?YSTEM.CNF;1", 0), 0, "and at the front");
  expectEq(psxCdFsOpen(&file, "SYSTEX.CNF;1", 0), -1, "a mismatch is still a mismatch");
}

// -- CDF-10: A0(A4h) --------------------------------------------------------------------------------

void testA0A4TestsTheLookupAgainstZeroWhereOpenTestsMinusOne() {
  mountMain();
  expectEq(psxCdFileFirstSector("SYSTEM.CNF;1"), static_cast<long>(kSystemCnfLba),
           "A0(A4h) answers a file's first sector");

  // CDF-18b: not found would index the cache at -1 in the reference. Ours refuses.
  expectEq(psxCdFileFirstSector("NOSUCH.FIL;1"), -1, "and refuses a name it cannot find");

  // CDF-10: SUB's first record is a real file, and A0(A4h) reports entry 0 missing.
  psxCdFsSetDir(nullptr, "\\SUB");
  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "FIRST.DAT;1", 0), 0, "open finds the first entry");
  expectEq(psxCdFileFirstSector("FIRST.DAT;1"), -1,
           "A0(A4h) reports the same entry missing");
  expectEq(psxCdFsError(), static_cast<long>(kPsxCdErrNoEntry), "as ENOENT");
}

void testA0A4DoesNotUpperCaseOrAppendAVersion() {
  mountMain();
  expectEq(psxCdFileFirstSector("system.cnf;1"), -1, "A0(A4h) does not upper-case");
  expectEq(psxCdFileFirstSector("SYSTEM.CNF"), -1, "and does not append \";1\"");

  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "system.cnf", 0), 0, "open does both");
}

// -- CDF-11, CDF-12, CDF-13: open, close, read --------------------------------------------------------

void testOpenWritesTheStampOverTheUnitNumber() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  file.unit = 7;
  expectEq(psxCdFsOpen(&file, "SYSTEM.CNF", 0), 0, "open succeeds");
  expectEq(static_cast<long>(file.unit), psxCdVolumeStamp(),
           "and the unit number is now the volume stamp");
  expectEq(static_cast<long>(file.size), static_cast<long>(kSystemCnfSize), "size");
  expectEq(static_cast<long>(file.entry), static_cast<long>(kSystemCnfLba),
           "first sector");
  expectEq(file.position, 0, "position");
  expectEq(file.error, 0, "errno");
}

void testASemicolonAnywhereSuppressesTheVersionSuffix() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  expectEq(psxCdFsOpen(&file, "SYSTEM.CNF;1", 0), 0, "an explicit version works");
  // "X;" has a ';' so nothing is appended, and there is no such file.
  expectEq(psxCdFsOpen(&file, "SYSTEM.CNF;", 0), -1, "a bare ';' is left alone");
}

void testCloseLooksAtNothing() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  psxCdFsOpen(&file, "SYSTEM.CNF", 0);
  const int32_t entry = file.entry;
  expectEq(psxCdFsClose(&file), 0, "close returns 0");
  expectEq(static_cast<long>(file.entry), static_cast<long>(entry),
           "and leaves the block alone");
}

void testReadMeasuresEverythingAgainstASector() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  psxCdFsOpen(&file, "SYSTEM.CNF", 0);

  uint8_t buffer[2 * kPsxCdSectorBytes];
  expectEq(psxCdFsRead(&file, buffer, 1), -1, "a one-byte read is an error");
  expectEq(file.error, static_cast<long>(kPsxCdErrInval), "EINVAL");

  file.position = 1;
  expectEq(psxCdFsRead(&file, buffer, kPsxCdSectorBytes), -1,
           "so is an unaligned position");
  file.position = 0;

  file.position = static_cast<int32_t>(kSystemCnfSize) & ~0x7FF;
  file.position += kPsxCdSectorBytes;  // past the end, and still sector-aligned
  expectEq(psxCdFsRead(&file, buffer, kPsxCdSectorBytes), -1,
           "and reading past the end is -1, not 0");
}

void testReadClampsItsCountToTheFile() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  psxCdFsOpen(&file, "SYSTEM.CNF", 0);

  uint8_t buffer[2 * kPsxCdSectorBytes];
  expectEq(psxCdFsRead(&file, buffer, 2 * kPsxCdSectorBytes),
           2 * static_cast<long>(kPsxCdSectorBytes), "two whole sectors report in full");
  expectEq(file.position, 2 * static_cast<long>(kPsxCdSectorBytes), "position follows");

  // CDF-13: the third sector is transferred whole and the count is clamped to what is
  // left of the file -- 0x1234 - 0x1000 = 0x234.
  expectEq(psxCdFsRead(&file, buffer, kPsxCdSectorBytes), 0x234,
           "the last read reports only what is left of the file");
  expectEq(buffer[kPsxCdSectorBytes - 1], static_cast<long>(kSystemCnfLba + 2),
           "though the whole sector arrived");
}

void testADiscChangeBetweenOpenAndReadIsCaught() {
  mountMain();
  PsxFileControlBlock file = makeFile();
  psxCdFsOpen(&file, "SYSTEM.CNF", 0);

  file.unit ^= 1u;
  uint8_t buffer[kPsxCdSectorBytes];
  expectEq(psxCdFsRead(&file, buffer, kPsxCdSectorBytes), -1, "a moved disc is refused");
  expectEq(file.error, static_cast<long>(kPsxCdErrNoDisc),
           "with the same code as an open shell");
}

// -- CDF-14: the listing ---------------------------------------------------------------------------

void testFirstFileNeverListsEntryZero() {
  mountMain();
  psxCdFsSetDir(nullptr, "\\SUB");

  PsxDirEntry entry{};
  PsxFileControlBlock file = makeFile();
  // SUB's entry 0 is FIRST.DAT;1 and entry 1 is DEEP.DAT;1. The cursor starts at 0 and
  // the search starts at cursor + 1, so the first is invisible to a listing.
  expect(psxCdFsFirstFile(&file, "", &entry) != nullptr, "a listing starts");
  expect(psxStrcmp(entry.name, "DEEP.DAT;1") == 0, "at the SECOND entry");
  expect(psxCdFsNextFile(&file, &entry) == nullptr, "and there is nothing after it");
}

void testAStarPadsThePatternWithQuestionMarks() {
  mountMain();
  PsxDirEntry entry{};
  PsxFileControlBlock file = makeFile();
  expect(psxCdFsFirstFile(&file, "sys*", &entry) != nullptr, "'*' matches a prefix");
  expect(psxStrcmp(entry.name, "SYSTEM.CNF;1") == 0, "and finds the file");
  expectEq(static_cast<long>(entry.head), static_cast<long>(kSystemCnfLba), "head");
  expectEq(static_cast<long>(entry.size), static_cast<long>(kSystemCnfSize), "size");
  expectEq(static_cast<long>(entry.attribute), 0, "attributes are always zero");
}

void testAnOpenBetweenTwoNextFilesMovesTheListing() {
  mountMain();
  PsxDirEntry entry{};
  PsxFileControlBlock file = makeFile();
  // The root's entries are ".", "..", SYSTEM.CNF;1 and SUB, so a listing of everything
  // starts at "..".
  expect(psxCdFsFirstFile(&file, "", &entry) != nullptr, "the listing starts");

  // CDF-8a: open writes the same cursor the listing reads.
  PsxFileControlBlock other = makeFile();
  expectEq(psxCdFsOpen(&other, "SYSTEM.CNF", 0), 0, "an open lands on entry 2");

  expect(psxCdFsNextFile(&file, &entry) != nullptr, "the listing continues");
  expect(psxStrcmp(entry.name, "SUB") == 0, "from where the OPEN left the cursor");
}

void testADiscChangeBreaksTheListingForGood() {
  mountMain();
  PsxDirEntry entry{};
  PsxFileControlBlock file = makeFile();
  expect(psxCdFsFirstFile(&file, "", &entry) != nullptr, "the listing starts");

  // A shell-open status makes nextfile reload, and the reloaded stamp differs.
  psxTestCdSetShellOpen(1);
  emitPvd(g_main, 0x2000, 0x40, 0x11, 0x12);
  expect(psxCdFsNextFile(&file, &entry) == nullptr, "a changed disc stops the listing");
  expectEq(psxCdFsError(), static_cast<long>(kPsxCdErrNoDisc), "with ENODEV");

  // CDF-14: the OLD stamp went back over the new one, so this can never recover.
  expect(psxCdFsNextFile(&file, &entry) == nullptr, "and it stays stopped");
  expect(psxCdFsNextFile(&file, &entry) == nullptr, "however many times it is asked");

  emitPvd(g_main, 0x1000, 0x40, 0x11, 0x12);
  psxTestCdSetShellOpen(0);
}

// -- CDF-4, CDF-5b: the retries -------------------------------------------------------------------

void testNineTriesToAskTheDriveForItsStatus() {
  psxTestCdReset();
  psxTestCdSetImage(g_main, kMainSectors);
  psxCdFsOpenEvents();

  psxTestCdSetStatusBusy(8);
  expect(psxCdWaitDrive() >= 0, "eight refusals still answer");
  expectEq(psxTestCdSystemErrors(), 0, "with no diagnostic");

  psxTestCdSetStatusBusy(9);
  expectEq(psxCdWaitDrive(), -1, "nine refusals give up");
  expectEq(psxTestCdLastSystemError(), 0x1F, "and report 0x1F");
}

void testARefusedSeekIsDiagnosedAndAReadErrorIsRetried() {
  mountMain();
  uint8_t buffer[kPsxCdSectorBytes];

  const int32_t seeksBefore = psxTestCdSeekCount();
  psxTestCdSetFault(kPsxTestCdReadError, 1);
  // CDF-5b: an error retries the whole command, seek included, so the second attempt
  // succeeds and the answer is still the count.
  expectEq(psxCdReadSectors(1, kSystemCnfLba, buffer), 1, "a read error is retried");
  expectEq(psxTestCdSeekCount() - seeksBefore, 2, "and the seek is re-issued with it");
  expectEq(psxTestCdLastSystemError(), 0x16, "the error is reported as 0x16");

  psxTestCdSetFault(kPsxTestCdReadDataEnd, 1);
  expectEq(psxCdReadSectors(1, kSystemCnfLba, buffer), -1, "data-end gives up at once");
  expectEq(psxTestCdLastSystemError(), 0x17, "as 0x17");

  psxTestCdSetFault(kPsxTestCdRefuseSeek, 1000000);
  expectEq(psxCdReadSectors(1, kSystemCnfLba, buffer), -1, "a seek never accepted fails");
  expectEq(psxTestCdLastSystemError(), 0x0B, "as 0x0B");
}

void testTheAnswerIsTheRequestedCountAndNotTheDrivesOwn() {
  mountMain();
  uint8_t buffer[2 * kPsxCdSectorBytes];
  // CDF-5c: A0(7Eh)'s result is used only as "was the command accepted", so what comes
  // back is always the argument.
  expectEq(psxCdReadSectors(2, kSystemCnfLba, buffer), 2, "two sectors report two");
  expectEq(psxTestCdLastCount(), 2, "and two were asked for");
}

// -- CDF-16, CDF-17: the init and the device --------------------------------------------------------

void testTheEventsAreOpenedOnce() {
  psxTestCdReset();
  psxCdFsOpenEvents();
  expectEq(psxTestCdOpenEvents(), static_cast<long>(kPsxCdEventCount),
           "five events, not ten");
  psxCdFsDeinit();
  expectEq(psxTestCdOpenEvents(), 0, "and the deinit closes all five");
}

void testTheDeviceRecordIsABlockDeviceThatPopulatesOp40() {
  psxTestCdReset();
  resetTestDevices();
  psxAddCdRomDevice();

  const PsxDevice* found = nullptr;
  for (uint32_t i = 0; i < kPsxDeviceCount; ++i) {
    const PsxDevice* d = &psxDeviceTable()[i];
    const char* name = testDeviceText(d->name);
    if (name != nullptr && psxStrcmp(name, "cdrom") == 0) {
      found = d;
    }
  }
  expect(found != nullptr, "the cdrom device registers");
  if (found == nullptr) {
    return;
  }
  expectEq(static_cast<long>(found->flags), 0x14, "block and direct, and not tty");
  expectEq(found->block_size, static_cast<long>(kPsxCdSectorBytes), "0x800 blocks");
  expect(found->op40 != found->init, "+0x40 is populated, unlike every other device");
  expect(found->write == found->init, "write is the shared stub");
}

}  // namespace

int main() {
  buildMainImage();
  buildWideImage();
  buildDeepImage();

  testTheVolumeDescriptorIsCheckedForCd001();
  testTheSecondReadIsThePathTableAndNotTheRoot();
  testTheStampIsSeededWithTheVolumeSize();
  testTheSeekAddressRoundTripsThroughBcd();
  testTheParentNumberIsTheSumOfItsTwoBytes();
  testThePathTableStopsAtFortyFour();
  testTheDirectoryCacheStopsAtForty();
  testFifteenCharactersFitAndSixteenDoNot();
  testASubdirectoryIsWalkedThroughThePathTable();
  testTheCurrentDirectoryIsJoinedToARelativeName();
  testEightComponentsAreRefused();
  testQuestionMarksMatchAnyCharacter();
  testA0A4TestsTheLookupAgainstZeroWhereOpenTestsMinusOne();
  testA0A4DoesNotUpperCaseOrAppendAVersion();
  testOpenWritesTheStampOverTheUnitNumber();
  testASemicolonAnywhereSuppressesTheVersionSuffix();
  testCloseLooksAtNothing();
  testReadMeasuresEverythingAgainstASector();
  testReadClampsItsCountToTheFile();
  testADiscChangeBetweenOpenAndReadIsCaught();
  testFirstFileNeverListsEntryZero();
  testAStarPadsThePatternWithQuestionMarks();
  testAnOpenBetweenTwoNextFilesMovesTheListing();
  testADiscChangeBreaksTheListingForGood();
  testNineTriesToAskTheDriveForItsStatus();
  testARefusedSeekIsDiagnosedAndAReadErrorIsRetried();
  testTheAnswerIsTheRequestedCountAndNotTheDrivesOwn();
  testTheEventsAreOpenedOnce();
  testTheDeviceRecordIsABlockDeviceThatPopulatesOp40();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all CD-ROM file system tests passed\n");
  return 0;
}
