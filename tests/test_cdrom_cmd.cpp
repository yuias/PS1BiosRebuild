// Tests for docs/spec/38-cdrom-commands.md.
//
// CDC-15: eighteen token values are written by nothing in the reference's image, so every
// arm below that names one is reached the way a caller outside the image would -- by
// writing the token and the destination. That is what psxSetCdToken is for.

#include "cdrom_stub.hpp"

#include <psx/hardware.inc>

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

// The state a driver has after a successful init: idle, and the parameter FIFO writable.
void readyDriver() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenIdle);
  psxSetCdSavedToken(kPsxCdTokenIdle);
  g_fakeCdIndexStatus = kPsxCdParamReady;
}

bool deliveredSpec(int32_t spec) {
  for (int32_t i = 0; i < g_fakeCdDelivers && i < kMaxFakeCdDelivers; ++i) {
    if (g_fakeCdDeliverSpecs[i] == spec) {
      return true;
    }
  }
  return false;
}

bool undeliveredSpec(int32_t spec) {
  for (int32_t i = 0; i < g_fakeCdUndelivers && i < kMaxFakeCdUndelivers; ++i) {
    if (g_fakeCdUndeliverSpecs[i] == spec) {
      return true;
    }
  }
  return false;
}

// The last value written to a register, at whatever index the driver had selected.
uint8_t lastWriteTo(int32_t reg) {
  for (int32_t i = g_fakeCdWriteCount - 1; i >= 0; --i) {
    if (g_fakeCdWrites[i].reg == reg) {
      return g_fakeCdWrites[i].value;
    }
  }
  return 0xFF;
}

// -- CDC-2a: the two guards ---------------------------------------------------------------

void testEverythingRefusesUntilTheInitHasRun() {
  resetFakeCd();
  g_fakeCdIndexStatus = kPsxCdParamReady;
  uint8_t status = 0;
  uint8_t loc[3] = {0, 2, 0};
  char buffer[8];

  // A fresh image has 0 in the token word, not the idle value.
  expectEq(psxCdToken(), 0, "CDC-2a: a fresh driver's token is not idle");
  expectEq(psxCdAsyncGetStatus(&status), 0, "CDC-2a: GetStat refuses");
  expectEq(psxCdAsyncSetMode(0), 0, "CDC-2a: SetMode refuses");
  expectEq(psxCdAsyncRead(1, buffer, 0), 0, "CDC-2a: the read refuses");
  expectEq(psxCdAsyncSeek(loc), 0, "CDC-2a: the seek refuses");
  expectEq(g_fakeCdWriteCount, 0, "CDC-2a: and none of them recorded anything");
}

void testAParameterRefusalStillRecordsTheMode() {
  readyDriver();
  g_fakeCdIndexStatus = 0;  // PRMWRDY clear

  expectEq(psxCdAsyncSetMode(0x30), 0, "CDC-6: refused");
  expectEq(psxCdMode(), 0x30, "CDC-6: and the mode is recorded anyway");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-6: but no command was issued");
}

void testGetStatMakesNoParameterCheck() {
  readyDriver();
  g_fakeCdIndexStatus = 0;  // PRMWRDY clear, which stops every other command
  uint8_t status = 0;

  expectEq(psxCdAsyncGetStatus(&status), 1, "CDC-5: GetStat needs no writable FIFO");
  expectEq(psxCdToken(), kPsxCdCmdGetStat, "CDC-5: the token is the command byte");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdGetStat, "CDC-5: and it was issued");
}

// -- CDC-4, CDC-4a: the init ---------------------------------------------------------------

void testTheInitTurnsBothAutoAcknowledgesOn() {
  resetFakeCd();
  // Nothing completes it, so it times out -- which is the point: everything below happened
  // before the poll.
  expectEq(psxCdInitDriver(), 0, "CDC-4: no interrupt, so it times out");

  expectEq(psxSetCdIrqAutoAck(0, 0), 1, "CDC-4: the drive's flag was turned on");
  expectEq(psxSetCdIrqAutoAck(1, 0), 1, "CDC-4: and the DMA's");
  expectEq(static_cast<long>(g_fakeDpcr), PSX_DPCR_INIT_VALUE,
           "CDC-4: DPCR is written whole");
  expectEq(g_fakeCdCriticalExits, 1, "CDC-4: it starts by leaving the critical section");
  expectEq(g_fakeCdCriticalEnters, 1, "CDC-4: and polls inside one");
  expectEq(psxCdToken(), kPsxCdTokenInit, "CDC-4: the token names the init");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdInit, "CDC-4: Init was issued");
  expect((g_fakeIMask & PSX_IRQ_CD) != 0, "CDC-4: both sources end unmasked");
  expect((g_fakeIMask & PSX_IRQ_CD_DMA) != 0, "CDC-4: both of them");
}

void testTheInitClearsEveryCauseThenEnablesEveryCause() {
  resetFakeCd();
  (void)psxCdInitDriver();

  // The same 0x1F into two registers one byte apart, with opposite meanings.
  bool sawFlagClear = false;
  bool sawEnable = false;
  for (int32_t i = 0; i < g_fakeCdWriteCount && i < kMaxFakeCdWrites; ++i) {
    if (g_fakeCdWrites[i].index == 1 && g_fakeCdWrites[i].reg == PSX_CD_REG3_OFF &&
        g_fakeCdWrites[i].value == 0x1F) {
      sawFlagClear = true;
      expect(!sawEnable, "CDC-4: the clear comes before the enable");
    }
    if (g_fakeCdWrites[i].index == 1 && g_fakeCdWrites[i].reg == PSX_CD_REG2_OFF &&
        g_fakeCdWrites[i].value == 0x1F) {
      sawEnable = true;
    }
  }
  expect(sawFlagClear, "CDC-4: every pending cause is cleared");
  expect(sawEnable, "CDC-4: and every cause enabled");
  expectEq(g_fakeCdSettles, 1, "CDC-4: with CDI-4a's delay between them");
}

void testTheInitCompletesOnInt2AndReportsNoEvent() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenInit);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);

  psxCdOnComplete();

  expectEq(psxCdInitState(), kPsxCdInitDone, "CDC-4a: INT2 writes the success state");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-4a: and the driver goes idle");
  expectEq(g_fakeCdDelivers, 0, "CDC-4a: the init reports by variable, not by event");
}

void testAFailedInitWedgesTheDriver() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenInit);
  const uint8_t response[] = {0x10, 0x80};
  armFakeCdResponse(response, 2);

  psxCdOnError();

  expectEq(psxCdInitState(), kPsxCdInitFailed, "CDC-4a: INT5 writes the failure state");
  expectEq(psxCdToken(), kPsxCdTokenInit,
           "CDC-4a: and leaves the token set, which refuses everything afterwards");
  expectEq(g_fakeCdDelivers, 0, "CDC-4a: silently");

  uint8_t status = 0;
  expectEq(psxCdAsyncGetStatus(&status), 0, "CDC-4a: including a second command");
}

// -- CDC-7, CDC-12a: the read ---------------------------------------------------------------

void testTheReadStartsAsASetMode() {
  readyDriver();
  char buffer[16];

  expectEq(psxCdAsyncRead(4, buffer, 0), 1, "CDC-7: accepted");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdSetMode,
           "CDC-7: the command byte is a SetMode");
  expectEq(psxCdToken(), kPsxCdTokenRead, "CDC-7: and only the token says it is a read");
  expectEq(psxCdSectorsToStart(), 4, "CDC-7: the issue count");
  expectEq(psxCdSectorCount(), 4, "CDC-7: and CDI-5's completion count");
  expectEq(psxCdPreemptible(), 0, "CDC-7: a fresh read may not be preempted");
}

void testTheThreeSectorSizes() {
  char buffer[16];
  readyDriver();
  (void)psxCdAsyncRead(1, buffer, kPsxCdModeSectorFull);
  expectEq(psxCdWordsPerSector(), 0x246, "CDC-7: mode 0x10 is 2328 bytes");

  readyDriver();
  (void)psxCdAsyncRead(1, buffer, kPsxCdModeSectorRaw);
  expectEq(psxCdWordsPerSector(), 0x249, "CDC-7: mode 0x20 is 2340 bytes");

  readyDriver();
  (void)psxCdAsyncRead(1, buffer, 0);
  expectEq(psxCdWordsPerSector(), 0x200, "CDC-7: and the default is one 0x800 sector");

  readyDriver();
  (void)psxCdAsyncRead(1, buffer, kPsxCdModeSectorFull | kPsxCdModeSectorRaw);
  expectEq(psxCdWordsPerSector(), 0x246, "CDC-7: 0x10 wins over 0x20");
}

void testModeBit100PicksTheReadCommandAndNeverReachesTheDrive() {
  readyDriver();
  char buffer[16];
  (void)psxCdAsyncRead(1, buffer, kPsxCdModeReadS | 0x0E);
  expectEq(lastWriteTo(PSX_CD_REG2_OFF), 0x0E,
           "CDC-12a: only the mode's low byte reaches the drive");

  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdReadS, "CDC-12a: so bit 0x100 picks 1Bh");
  expectEq(psxCdToken(), kPsxCdTokenReadSDrv, "CDC-12a: under the driver-read token");

  readyDriver();
  (void)psxCdAsyncRead(1, buffer, 0);
  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdReadN, "CDC-12a: and without it, 06h");
  expectEq(psxCdToken(), kPsxCdTokenReadNDrv, "CDC-12a: still the driver's");

  // 0xEE is written by nothing in the image; the low digit still picks the command.
  readyDriver();
  psxSetCdToken(kPsxCdTokenReadAlt);
  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();
  expectEq(psxCdToken(), kPsxCdTokenReadNCli,
           "CDC-12a: the high digit is which entry token started it");
}

// -- CDC-12b: the DMA sector path ------------------------------------------------------------

void testEachSectorStartsADmaAndAdvancesTheDestination() {
  readyDriver();
  char buffer[0x2000];
  (void)psxCdAsyncRead(2, buffer, 0);
  psxSetCdToken(kPsxCdTokenReadNDrv);

  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);
  psxCdOnDataReady();

  expectEq(g_fakeDma3Starts, 1, "CDC-12b: one DMA per sector");
  expect(g_fakeDma3Madr == static_cast<void*>(buffer), "CDC-12b: to the caller's buffer");
  expectEq(static_cast<long>(g_fakeDma3Bcr), 0x200 | PSX_DMA3_BCR_ONE_BLOCK,
           "CDC-12b: one block of the sector's words");
  expectEq(static_cast<long>(g_fakeDma3Chcr), PSX_DMA3_CHCR_READ, "CDC-12b: started");
  expect(psxCdReadDest() == static_cast<void*>(buffer + 0x800),
         "CDC-12b: the destination advances by words * 4");
  expectEq(psxCdSectorsToStart(), 1, "CDC-12b: and the issue count comes down");
  expectEq(static_cast<long>(g_fakeCdDelays[0]), PSX_MEMCTL_CDROM_DELAY_READ_VALUE,
           "CDC-12b: the CD's delay register is rewritten per sector");
  expectEq(static_cast<long>(g_fakeCdDelays[1]), PSX_MEMCTL_COM_DELAY_READ_VALUE,
           "CDC-12b: and COM_DELAY with it");
  expectEq(lastWriteTo(PSX_CD_REG3_OFF), 0x80, "CDC-12b: the sector was requested");
}

void testTheLastSectorIssuesAPause() {
  readyDriver();
  char buffer[0x1000];
  (void)psxCdAsyncRead(1, buffer, 0);
  psxSetCdToken(kPsxCdTokenReadNDrv);

  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);
  psxCdOnDataReady();

  expectEq(psxCdSectorsToStart(), 0, "CDC-12b: the count is exhausted");
  expectEq(psxCdToken(), kPsxCdTokenPause, "CDC-12b: so the read ends with a Pause");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdPause, "CDC-12b: issued");
}

void testASectorPastTheCountIsDroppedSilently() {
  readyDriver();
  char buffer[0x1000];
  (void)psxCdAsyncRead(1, buffer, 0);
  psxSetCdToken(kPsxCdTokenReadNDrv);
  const uint8_t response[] = {0x02, 0x02, 0x02};
  armFakeCdResponse(response, 3);
  psxCdOnDataReady();  // the only sector
  const int32_t startsAfterTheRead = g_fakeDma3Starts;

  // The Pause the last sector issued has renamed the token, so put the read back: this arm
  // is reached when a sector arrives after the count is spent (CDC-15's shape).
  psxSetCdToken(kPsxCdTokenReadNDrv);
  psxCdOnDataReady();  // one too many
  expectEq(psxCdSectorsToStart(), -1, "CDC-12b: the count goes to -1");
  expectEq(g_fakeDma3Starts, startsAfterTheRead, "CDC-12b: with no DMA");

  psxSetCdToken(kPsxCdTokenReadNDrv);
  psxCdOnDataReady();  // and another
  expectEq(psxCdSectorsToStart(), -1, "CDC-12b: and stays there");
  expectEq(g_fakeDma3Starts, startsAfterTheRead, "CDC-12b: still nothing, and no report");
}

void testAClientReadOnlyReportsTheSector() {
  readyDriver();
  psxSetCdToken(kPsxCdTokenReadNCli);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);

  psxCdOnDataReady();

  expectEq(g_fakeDma3Starts, 0, "CDC-12b: the driver moves nothing");
  expectEq(g_fakeCdDelivers, 1, "CDC-12b: it says so instead");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecDataReady,
           "CDC-14: which is what spec 0x40 means");
}

// -- CDC-8, CDC-2c: the seek --------------------------------------------------------------

void testOnlyAnAcknowledgedClientReadMayBePreempted() {
  uint8_t loc[3] = {0x01, 0x02, 0x03};

  readyDriver();
  psxSetCdToken(kPsxCdTokenReadNDrv);
  expectEq(psxCdAsyncSeek(loc), 0, "CDC-8: a driver-transferred read may not be preempted");

  readyDriver();
  psxSetCdToken(kPsxCdTokenReadNCli);
  expectEq(psxCdAsyncSeek(loc), 0, "CDC-8: nor an unacknowledged one");

  readyDriver();
  psxSetCdToken(kPsxCdTokenReadNCli);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();
  expectEq(psxCdPreemptible(), 1, "CDC-11a: INT3 is what opens the window");
  expectEq(psxCdAsyncSeek(loc), 1, "CDC-8: and then the seek is allowed");
  expectEq(psxCdSavedToken(), kPsxCdTokenReadNCli, "CDC-2c: the read is remembered");
  expectEq(psxCdToken(), kPsxCdTokenSeek, "CDC-8: and the seek is running");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdSetLoc, "CDC-8: SetLoc went out");
}

void testTheSeekKeepsTwoSpecsPending() {
  readyDriver();
  uint8_t loc[3] = {0, 2, 0};
  (void)psxCdAsyncSeek(loc);

  expectEq(g_fakeCdUndelivers, 5, "CDC-9: the seek undelivers five, not seven");
  expect(!undeliveredSpec(kPsxCdSpecComplete), "CDC-9: 0x10 stays pending");
  expect(!undeliveredSpec(kPsxCdSpecDataReady), "CDC-9: and 0x40 with it");

  readyDriver();
  uint8_t status = 0;
  (void)psxCdAsyncGetStatus(&status);
  expectEq(g_fakeCdUndelivers, 7, "CDC-9: every other command undelivers all seven");
  expect(undeliveredSpec(kPsxCdSpecComplete), "CDC-9: including 0x10");
  expect(undeliveredSpec(kPsxCdSpecDataReady), "CDC-9: and 0x40");
}

void testTheSeekBecomesASeekL() {
  readyDriver();
  psxSetCdToken(kPsxCdTokenSeek);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);

  psxCdOnAcknowledge();

  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdSeekL,
           "CDC-11a: 0xF2 issues SeekL -- the only seek this image can perform");
  expectEq(psxCdToken(), kPsxCdCmdSeekL, "CDC-11a: and the token becomes the command byte");

  // 0xE2 is written by nothing in the image, and is the SeekP half (CDC-15).
  readyDriver();
  psxSetCdToken(0xE2);
  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdSeekP, "CDC-15: 0xE2 would issue SeekP");
}

void testACompletingSeekDiscardsTheReadItInterrupted() {
  resetFakeCd();
  psxSetCdToken(kPsxCdCmdSeekL);
  psxSetCdSavedToken(kPsxCdTokenReadNCli);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);

  psxCdOnComplete();

  expectEq(psxCdSavedToken(), kPsxCdTokenIdle,
           "CDC-11b: the remembered read is thrown away, not popped");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-11b: and the driver goes idle");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecDone, "CDC-11b: reported as a completion");
}

void testAMuteCompletionPopsTheReadInstead() {
  resetFakeCd();
  psxSetCdToken(0x0B);
  psxSetCdSavedToken(kPsxCdTokenReadNCli);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);

  psxCdOnAcknowledge();

  expectEq(psxCdToken(), kPsxCdTokenReadNCli, "CDC-12c: the interrupted token comes back");
  expectEq(psxCdSavedToken(), kPsxCdTokenIdle, "CDC-12c: and the stack is empty again");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecDone, "CDC-12c: with a completion");
}

// -- CDC-11c: the error path ----------------------------------------------------------------

void testTheFirstErrorReinitsSilentlyAndTheSecondGivesUp() {
  readyDriver();
  psxSetCdToken(kPsxCdCmdGetStat);
  const uint8_t response[] = {0x11, 0x80, 0x22, 0x40};
  armFakeCdResponse(response, 4);

  psxCdOnError();

  uint8_t first = 0;
  uint8_t second = 0;
  psxCdGetLastError(&first, &second);
  expectEq(first, 0x11, "CDC-10: INT5 records the error pair");
  expectEq(second, 0x80, "CDC-10: both bytes");
  expectEq(psxCdReinitTried(), 1, "CDC-11c: the one-shot flag is taken");
  expectEq(psxCdToken(), kPsxCdTokenReinit, "CDC-11c: and a re-init is running");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdInit, "CDC-11c: Init was issued");
  expectEq(g_fakeCdDelivers, 0, "CDC-11c: the client is told nothing at all");

  psxCdOnError();
  expectEq(psxCdReinitTried(), 0, "CDC-11c: a second error gives up");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-11c: and goes idle");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecError, "CDC-11c: reporting an error");
}

void testARecoveredErrorIsReportedAsAnError() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenReinit);
  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);

  psxCdOnComplete();

  expectEq(psxCdReinitTried(), 0, "CDC-11b: the flag is released");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-11b: the driver is idle");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecError,
           "CDC-11b: and a recovery reports the same spec a failure does");
}

// -- CDC-11e: INT4 --------------------------------------------------------------------------

void testADriverReadEndingReportsItselfTwice() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenReadNDrv);
  psxSetCdSectorCount(2);

  psxCdOnDataEnd();

  expectEq(g_fakeCdDelivers, 2, "CDC-11e: two deliveries for one end of data");
  expect(deliveredSpec(kPsxCdSpecDataEnd), "CDC-11e: the end itself");
  expect(deliveredSpec(kPsxCdSpecSpurious),
         "CDC-11e: and 'nothing was running', because the handler cleared its own copy");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-11e: and the driver ends idle");
}

void testAFinishedDriverReadSaysNothingOnDataEnd() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenReadNDrv);
  psxSetCdSectorCount(0);

  psxCdOnDataEnd();

  expect(!deliveredSpec(kPsxCdSpecDataEnd),
         "CDC-11e: the 0x80 arm is gated on the completed count");
  expectEq(g_fakeCdDelivers, 1, "CDC-11e: only the spurious one is left");
}

void testDataEndDuringSomethingElseLeavesItRunning() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenSeek);

  psxCdOnDataEnd();

  expectEq(psxCdToken(), kPsxCdTokenSeek, "CDC-11e: the seek is still running");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecSpurious, "CDC-11e: and 0x200 is reported");
}

// -- CDC-11d: INT1's routing ------------------------------------------------------------------

void testDataForAPreemptedReadStillReachesIt() {
  readyDriver();
  char buffer[0x1000];
  (void)psxCdAsyncRead(1, buffer, 0);
  psxSetCdToken(kPsxCdTokenSeek);           // a seek took the drive
  psxSetCdSavedToken(kPsxCdTokenReadNDrv);  // over this read

  const uint8_t response[] = {0x02};
  armFakeCdResponse(response, 1);
  psxCdOnDataReady();

  expectEq(g_fakeDma3Starts, 1,
           "CDC-11d: routed on the interrupted token, so the sector is still moved");
}

void testAnInterruptWithNothingRunningIsReportedOnSpec200() {
  resetFakeCd();
  psxSetCdToken(kPsxCdTokenIdle);
  const uint8_t response[] = {0x02};

  armFakeCdResponse(response, 1);
  psxCdOnDataReady();
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecSpurious, "CDC-14: INT1 says 0x200");

  armFakeCdResponse(response, 1);
  psxCdOnComplete();
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecSpurious, "CDC-14: INT2 too");

  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecSpurious, "CDC-14: and INT3");
}

// -- CDC-11a: the response FIFO ---------------------------------------------------------------

void testGetStatStoresItsOneByte() {
  readyDriver();
  uint8_t status = 0;
  (void)psxCdAsyncGetStatus(&status);

  const uint8_t response[] = {0x5A};
  armFakeCdResponse(response, 1);
  psxCdOnAcknowledge();

  expectEq(status, 0x5A, "CDC-11a: the status byte reaches the caller's destination");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-11a: and the command is over");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecDone, "CDC-11a: reported on 0x20");
}

void testTheTwoLocationArmsKeepOppositeEndsOfOneResponse() {
  const uint8_t response[] = {1, 2, 3, 4, 5, 6, 7, 8};
  uint8_t dest[3] = {0, 0, 0};

  resetFakeCd();
  psxSetCdToken(0x10);
  psxSetCdSavedToken(kPsxCdTokenIdle);
  psxSetCdLocDest(dest);
  armFakeCdResponse(response, 8);
  psxCdOnAcknowledge();
  expectEq(dest[0], 1, "CDC-11a: token 0x10 keeps the first three of eight");
  expectEq(dest[2], 3, "CDC-11a: three of them");
  expectEq(g_fakeCdResponseRead, 8, "CDC-11a: and consumes all eight");

  resetFakeCd();
  psxSetCdToken(0x11);
  psxSetCdSavedToken(kPsxCdTokenIdle);
  psxSetCdLocDest(dest);
  armFakeCdResponse(response, 8);
  psxCdOnAcknowledge();
  expectEq(dest[0], 6, "CDC-11a: token 0x11 keeps the last three");
  expectEq(dest[2], 8, "CDC-11a: three of them");
  expectEq(g_fakeCdResponseRead, 8, "CDC-11a: and consumes all eight too");
}

void testTestResponseTakesItsLengthFromTheCallersBuffer() {
  resetFakeCd();
  uint8_t dest[8] = {0, 4, 0, 0, 0, 0, 0, 0};
  psxSetCdToken(0x19);
  psxSetCdTestDest(dest);
  const uint8_t response[] = {0x99, 0xAA, 0xBB, 0xCC, 0xDD};
  armFakeCdResponse(response, 5);

  psxCdOnAcknowledge();

  expectEq(dest[0], 0x99, "CDC-12e: the status byte");
  expectEq(dest[2], 0xAA, "CDC-12e: then the response");
  expectEq(dest[4], 0xCC, "CDC-12e: a buffer that says 4 gets three bytes at offset 2");
  expectEq(dest[5], 0x00, "CDC-12e: and no more");
}

void testTheCdDaReportFillsEightBytes() {
  resetFakeCd();
  psxSetCdToken(0x03);
  const uint8_t response[] = {0x02, 1, 2, 3, 4, 5, 6, 7};
  armFakeCdResponse(response, 8);

  psxCdOnDataReady();

  expectEq(psxCdReport()[0], 0x02, "CDC-11d: the byte INT1 had already read");
  expectEq(psxCdReport()[7], 7, "CDC-11d: and seven more");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecDataReady, "CDC-11d: reported on 0x40");
}

// -- CDC-12d: the TOC walk --------------------------------------------------------------------

void testTheTocWalkRunsToTheLastTrack() {
  resetFakeCd();
  uint8_t toc[16] = {};
  psxSetCdTocBuffer(toc);
  g_fakeCdIndexStatus = kPsxCdParamReady;

  // A SetSession completing is what starts it.
  psxSetCdToken(0x12);
  const uint8_t complete[] = {0x02};
  armFakeCdResponse(complete, 1);
  psxCdOnComplete();
  expectEq(psxCdToken(), kPsxCdTokenGetTd0, "CDC-12d: GetTD(0) goes out first");
  expectEq(lastWriteTo(PSX_CD_REG2_OFF), 0, "CDC-12d: with a parameter of 0");

  const uint8_t leadOut[] = {0x02, 0x70, 0x71};
  armFakeCdResponse(leadOut, 3);
  psxCdOnAcknowledge();
  expectEq(toc[0], 0x70, "CDC-12d: whose two bytes land at offset 0");
  expectEq(psxCdToken(), kPsxCdCmdGetTn, "CDC-12d: then GetTN");

  const uint8_t range[] = {0x02, 0x01, 0x02};  // tracks 1 to 2, in BCD
  armFakeCdResponse(range, 3);
  psxCdOnAcknowledge();
  expectEq(psxCdFirstTrack(), 1, "CDC-12d: the range comes out of BCD");
  expectEq(psxCdLastTrack(), 2, "CDC-12d: both ends");
  expectEq(psxCdTrackCursor(), 2, "CDC-12d: and the cursor is already past the first");
  expectEq(lastWriteTo(PSX_CD_REG2_OFF), 0x01, "CDC-12d: GetTD(1) went out in BCD");

  const uint8_t track1[] = {0x02, 0x11, 0x12};
  armFakeCdResponse(track1, 3);
  psxCdOnAcknowledge();
  expectEq(toc[0], 0x70, "CDC-12d: the lead-out's entry survives");
  expectEq(toc[3], 0x11, "CDC-12d: track 1 lands at 3 * 1, not on top of it");
  expectEq(toc[5], 0x00, "CDC-12d: the stride is three bytes and two are written");
  expectEq(psxCdTrackCursor(), 3, "CDC-12d: the cursor advances");

  const uint8_t track2[] = {0x02, 0x21, 0x22};
  armFakeCdResponse(track2, 3);
  psxCdOnAcknowledge();
  expectEq(toc[6], 0x21, "CDC-12d: and track 2 three bytes further on");
  expectEq(psxCdToken(), kPsxCdTokenIdle, "CDC-12d: past the last track, the walk ends");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecDone, "CDC-12d: reported once, at the end");
}

void testABusyParameterFifoMidWalkReinitsTheDrive() {
  resetFakeCd();
  uint8_t toc[16] = {};
  psxSetCdTocBuffer(toc);
  g_fakeCdIndexStatus = 0;  // PRMWRDY clear

  psxSetCdToken(0x12);
  const uint8_t complete[] = {0x02};
  armFakeCdResponse(complete, 1);
  psxCdOnComplete();

  expectEq(psxCdToken(), kPsxCdTokenReinit,
           "CDC-12d: a busy FIFO restarts the drive rather than reporting");
  expectEq(psxCdReinitTried(), 1, "CDC-4b: and spends the one-shot flag");
  uint8_t first = 0;
  uint8_t second = 0;
  psxCdGetLastError(&first, &second);
  expectEq(first, 1, "CDC-4b: seeding the error pair on the way");
  expectEq(second, 0x80, "CDC-4b: both bytes");
  expectEq(g_fakeCdDelivers, 0, "CDC-12d: the walk is abandoned with no report at all");
}

// -- CDC-15 -----------------------------------------------------------------------------------

void testTheIdArmsStoreThroughTheirOwnDestinations() {
  uint8_t dest[4] = {};

  resetFakeCd();
  psxSetCdToken(0x1A);
  psxSetCdIdDest(dest);
  const uint8_t complete[] = {0x02, 1, 2, 3, 4};
  armFakeCdResponse(complete, 5);
  psxCdOnComplete();
  expectEq(dest[0], 1, "CDC-15: INT2's 0x1A keeps four bytes after the discarded one");
  expectEq(dest[3], 4, "CDC-15: four of them");

  resetFakeCd();
  psxSetCdToken(0x1A);
  psxSetCdIdErrDest(dest);
  const uint8_t failed[] = {0x33, 0x44, 0x55, 0x66};
  armFakeCdResponse(failed, 4);
  psxCdOnError();
  expectEq(dest[0], 0x33, "CDC-15: INT5's 0x1A leads with the error pair");
  expectEq(dest[1], 0x44, "CDC-15: both of it");
  expectEq(dest[3], 0x66, "CDC-15: then two more from the FIFO");
  expectEq(g_fakeCdLastDeliverSpec, kPsxCdSpecError, "CDC-15: and reports an error");
}

// -- SHELL-5: the issuer that is ours ------------------------------------------------------

void testGetIdRefusesUntilTheDriverIsIdle() {
  resetFakeCd();
  uint8_t id[4] = {};
  uint8_t err[4] = {};

  // The same gate every other command sits behind (CDC-2a): a fresh image has 0 in the
  // token, which is not the idle value.
  expectEq(psxCdAsyncGetId(id, err), 0, "SHELL-5: GetID refuses on a busy driver");
  expectEq(g_fakeCdWriteCount, 0, "SHELL-5: and writes nothing while refusing");
}

void testGetIdIssuesLikeGetStat() {
  readyDriver();
  g_fakeCdIndexStatus = 0;  // PRMWRDY clear, which stops every command that takes one
  uint8_t id[4] = {};
  uint8_t err[4] = {};

  expectEq(psxCdAsyncGetId(id, err), 1, "SHELL-5: GetID needs no writable FIFO either");
  expectEq(psxCdToken(), kPsxCdCmdGetId, "SHELL-5: the token is the command byte");
  expectEq(lastWriteTo(PSX_CD_REG1_OFF), kPsxCdCmdGetId, "SHELL-5: and it was issued");
  expect(g_fakeCdUndelivers > 0, "SHELL-5: CDC-9: it undelivers first");

  // CDC-2b's order is what "destinations before the command byte" is for: the arms store
  // through them from an interrupt that can arrive the instant the byte lands. So the
  // error arm is driven here WITHOUT resetting anything -- the state under test is the
  // one the issuer just left.
  const uint8_t failed[] = {0x08, 0x40, 0, 0};
  armFakeCdResponse(failed, 4);
  psxCdOnError();
  expectEq(err[0], 0x08, "SHELL-5: the error destination the issuer recorded is live");
  expectEq(err[1], 0x40, "SHELL-5: both bytes of it");
}

void testTheAcknowledgeArmsThatReportNothing() {
  const uint8_t response[] = {0x02};
  const int32_t silent[] = {0x07, 0x08, 0x09, 0x12, 0x15, 0x16, 0x1A, 0xCCC, 0xDDD, 0xFFF};

  for (int32_t i = 0; i < 10; ++i) {
    resetFakeCd();
    psxSetCdToken(silent[i]);
    armFakeCdResponse(response, 1);
    psxCdOnAcknowledge();
    expectEq(g_fakeCdDelivers, 0, "CDC-11a: these acknowledge and are never reported");
    expectEq(psxCdToken(), silent[i], "CDC-11a: leaving the command running");
  }
}

}  // namespace

int main() {
  testEverythingRefusesUntilTheInitHasRun();
  testAParameterRefusalStillRecordsTheMode();
  testGetStatMakesNoParameterCheck();
  testTheInitTurnsBothAutoAcknowledgesOn();
  testTheInitClearsEveryCauseThenEnablesEveryCause();
  testTheInitCompletesOnInt2AndReportsNoEvent();
  testAFailedInitWedgesTheDriver();
  testTheReadStartsAsASetMode();
  testTheThreeSectorSizes();
  testModeBit100PicksTheReadCommandAndNeverReachesTheDrive();
  testEachSectorStartsADmaAndAdvancesTheDestination();
  testTheLastSectorIssuesAPause();
  testASectorPastTheCountIsDroppedSilently();
  testAClientReadOnlyReportsTheSector();
  testOnlyAnAcknowledgedClientReadMayBePreempted();
  testTheSeekKeepsTwoSpecsPending();
  testTheSeekBecomesASeekL();
  testACompletingSeekDiscardsTheReadItInterrupted();
  testAMuteCompletionPopsTheReadInstead();
  testTheFirstErrorReinitsSilentlyAndTheSecondGivesUp();
  testARecoveredErrorIsReportedAsAnError();
  testADriverReadEndingReportsItselfTwice();
  testAFinishedDriverReadSaysNothingOnDataEnd();
  testDataEndDuringSomethingElseLeavesItRunning();
  testDataForAPreemptedReadStillReachesIt();
  testAnInterruptWithNothingRunningIsReportedOnSpec200();
  testGetStatStoresItsOneByte();
  testTheTwoLocationArmsKeepOppositeEndsOfOneResponse();
  testTestResponseTakesItsLengthFromTheCallersBuffer();
  testTheCdDaReportFillsEightBytes();
  testTheTocWalkRunsToTheLastTrack();
  testABusyParameterFifoMidWalkReinitsTheDrive();
  testTheIdArmsStoreThroughTheirOwnDestinations();
  testGetIdRefusesUntilTheDriverIsIdle();
  testGetIdIssuesLikeGetStat();
  testTheAcknowledgeArmsThatReportNothing();

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all CD-ROM command tests passed\n");
  return 0;
}
