// Tests for docs/spec/51-system-info.md.

#include "system_info_stub.hpp"

#include <psx/system_info.hpp>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {

int failures = 0;

void expectEq(unsigned long actual, unsigned long expected, std::string_view what) {
  if (actual != expected) {
    std::printf("FAIL: %.*s: got %lu (%#lx), expected %lu (%#lx)\n",
                static_cast<int>(what.size()), what.data(), actual, actual, expected,
                expected);
    ++failures;
  }
}

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::printf("FAIL: %.*s\n", static_cast<int>(what.size()), what.data());
    ++failures;
  }
}

// SINF-1: fifteen indices, and the bound is unsigned.
void testTheBoundRefusesEverythingPastFourteen() {
  expectEq(psxGetSystemInfo(0x0F), 0, "SINF-1: fifteen is out of range");
  expectEq(psxGetSystemInfo(0x100), 0, "SINF-1: and so is anything larger");
  // A negative index arrives as a very large unsigned one, which is the reference's
  // `sltiu` and the reason there is no separate check for it.
  expectEq(psxGetSystemInfo(static_cast<uint32_t>(-1)), 0, "SINF-1: -1 is out of range");
  expectEq(psxGetSystemInfo(static_cast<uint32_t>(-5)), 0, "SINF-1: and so is -5");
}

// SINF-3: indices 0 and 1 are the block's two words, read by indexing it.
void testTheFirstTwoIndicesAreTheBlocksWords() {
  expectEq(psxGetSystemInfo(0), kPsxRomId.date, "SINF-3: index 0 is the date");
  expectEq(psxGetSystemInfo(1), kPsxRomId.kind, "SINF-3: index 1 is the kind word");
  expectEq(kPsxRomId.kind, 3, "SINF-2c: which is 3");
}

// SINF-3: index 2 names the board string and not the project one.
void testIndexTwoIsTheBoardString() {
  expectEq(psxGetSystemInfo(2), testRomIdAddr(kPsxRomId.board),
           "SINF-3: index 2 is the board string");
  expect(psxGetSystemInfo(2) != testRomIdAddr(kPsxRomId.project),
         "SINF-3: and not the project string");
  expect(std::strlen(kPsxRomId.board) > 0, "SINF-2a: which is not empty");
}

// SINF-3: index 5 is [0x60] shifted, so it tracks SetMem rather than being a constant.
void testIndexFiveIsTheRamSizeInKilobytes() {
  setTestRamMegabytes(2);
  expectEq(psxGetSystemInfo(5), 2048, "SINF-3: 2 MB is 2048 KB");
  setTestRamMegabytes(8);
  expectEq(psxGetSystemInfo(5), 8192, "SINF-3: and TAIL-14's 8 MB is 8192");
  setTestRamMegabytes(2);
}

// SINF-3a: the eleven that answer from the table, with the reference's values.
void testTheElevenConstants() {
  const uint32_t expected[] = {0, 0, 0, 0x400, 0, 0x200, 0, 0, 1, 1, 1};
  const uint32_t indices[] = {3, 4, 6, 7, 8, 9, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E};
  for (unsigned i = 0; i < sizeof(indices) / sizeof(indices[0]); ++i) {
    expectEq(psxGetSystemInfo(indices[i]), expected[i], "SINF-3a: the constant table");
  }
}

// SINF-2: the layout is an interface, so the offsets are part of the contract.
void testTheBlocksOffsetsAreTheReferences() {
  expectEq(offsetof(PsxRomId, date), 0x00, "SINF-2: date at +0x00");
  expectEq(offsetof(PsxRomId, kind), 0x04, "SINF-2: kind at +0x04");
  expectEq(offsetof(PsxRomId, project), 0x08, "SINF-2: project at +0x08");
  expectEq(offsetof(PsxRomId, board), 0x2C, "SINF-2: board at +0x2C");
}

// SINF-2b: a build clock would make two builds of one commit differ, so it is a constant
// -- and a constant that is not packed decimal would read as a date and not be one.
void testTheDateIsPackedDecimal() {
  char digits[9];
  std::snprintf(digits, sizeof(digits), "%08x", kPsxRomId.date);
  for (int i = 0; i < 8; ++i) {
    expect(digits[i] >= '0' && digits[i] <= '9', "SINF-2b: every nibble is a digit");
  }
  const int month = (digits[4] - '0') * 10 + (digits[5] - '0');
  const int day = (digits[6] - '0') * 10 + (digits[7] - '0');
  expect(month >= 1 && month <= 12, "SINF-2b: the month is a month");
  expect(day >= 1 && day <= 31, "SINF-2b: the day is a day");
}

}  // namespace

int main() {
  testTheBoundRefusesEverythingPastFourteen();
  testTheFirstTwoIndicesAreTheBlocksWords();
  testIndexTwoIsTheBoardString();
  testIndexFiveIsTheRamSizeInKilobytes();
  testTheElevenConstants();
  testTheBlocksOffsetsAreTheReferences();
  testTheDateIsPackedDecimal();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all system info tests passed\n");
  return 0;
}
