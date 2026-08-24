// The CD-ROM's command interface: the six published slots and the five interrupt causes.
//
// Implements docs/spec/38-cdrom-commands.md.
//
// SYS-11a: ROM-resident, and it has to be. Every published entry point here is an
// A-function, and the five causes are reached from src/boot/cdrom_irq.cpp, which is in the
// same region -- a `jal` cannot cross out of it.
//
// The register accesses, the delay and DMA registers and the four vector crossings are in
// src/boot/cdrom_rom_shim.cpp (CDC-16); everything in this file is portable.

#include <psx/cdrom_cmd.hpp>

#include <psx/cdrom.hpp>
#include <psx/hardware.inc>
#include <psx/rom_section.hpp>

PSX_ROM_UNIT

namespace {

// CDC-3. Zero-initialised, which is a fresh image: the token is 0 and not idle, so every
// entry point refuses until psxCdInitDriver has run.
int32_t g_token;
int32_t g_savedToken;
int32_t g_preemptible;

uint8_t* g_statusDest;
int32_t g_sectorsToStart;
uint8_t* g_readDest;
uint8_t* g_readDestInFlight;  // CDC-3: written here, read by nothing, in both drivers
int32_t g_mode;
int32_t g_wordsPerSector;

uint8_t g_error[2];
int32_t g_reinitTried;
int32_t g_initState;
int32_t g_initSpare;  // CDC-3: zeroed by the init and touched by nothing else

// CDC-15: the six the image never writes.
uint8_t* g_paramDest;
uint8_t* g_locDest;
uint8_t* g_tocBuf;
uint8_t* g_testDest;
uint8_t* g_idDest;
uint8_t* g_idErrDest;

int32_t g_firstTrack;
int32_t g_lastTrack;
int32_t g_trackCursor;

uint8_t g_report[8];

uint8_t response() { return psxCdRegRead(PSX_CD_REG1_OFF); }

void discard(int32_t count) {
  for (int32_t i = 0; i < count; ++i) {
    (void)psxCdRegRead(PSX_CD_REG1_OFF);
  }
}

void deliver(int32_t spec) { psxRomDeliverEvent(kPsxCdEventClass, spec); }

void command(uint8_t byte) {
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG1_OFF, byte);
}

// CDC-2a. The same byte that selects the bank carries PRMWRDY.
bool paramFifoReady() {
  return (psxCdRegRead(PSX_CD_INDEX_OFF) & kPsxCdParamReady) == kPsxCdParamReady;
}

// CDC-9. Seven specs, in the reference's order.
void undeliverAll() {
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecDataReady);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecComplete);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecDone);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecDataEnd);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecError);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecUnused);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecSpurious);
}

// CDC-9: five, not seven. The seek leaves 0x10 and 0x40 pending because both are
// transfers already in flight.
void undeliverFive() {
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecDone);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecDataEnd);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecError);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecUnused);
  psxRomUnDeliverEvent(kPsxCdEventClass, kPsxCdSpecSpurious);
}

bool isDriverRead(int32_t token) {
  return token == kPsxCdTokenReadNDrv || token == kPsxCdTokenReadSDrv;
}

bool isClientRead(int32_t token) {
  return token == kPsxCdTokenReadNCli || token == kPsxCdTokenReadSCli;
}

// CDC-12c: five helpers end by restoring what a seek interrupted rather than going idle.
// Nothing re-issues the read's command, so what comes back is the belief and not the read.
void popSavedToken() {
  g_token = g_savedToken;
  g_savedToken = kPsxCdTokenIdle;
  deliver(kPsxCdSpecDone);
}

void goIdle() { g_token = kPsxCdTokenIdle; }

// CDC-4b.
void sendReinit() {
  g_reinitTried = 1;
  // So that "the parameter FIFO was not writable" has an error code of its own.
  g_error[0] = 1;
  g_error[1] = 0x80;
  g_savedToken = kPsxCdTokenIdle;
  g_token = kPsxCdTokenReinit;
  command(kPsxCdCmdInit);
}

uint8_t bcdToDec(uint8_t value) {
  return static_cast<uint8_t>((value >> 4) * 10 + (value & 0x0F));
}

// The reference adds rather than or-s, and stores a byte, so a value of 100 or more wraps
// instead of overflowing into a second digit. Reproduced: nothing bounds the input.
uint8_t decToBcd(int32_t value) {
  const uint32_t v = static_cast<uint32_t>(value);
  return static_cast<uint8_t>(((v / 10) << 4) + (v % 10));
}

// -- CDC-12: the sequences -----------------------------------------------------------------

// CDC-12a. Both digits of the new token mean something: the low one is the command byte
// and the high one is which entry token started the sequence.
void issueRead() {
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  const bool fromEntry = g_token == kPsxCdTokenRead;
  if ((g_mode & kPsxCdModeReadS) != 0) {
    g_token = fromEntry ? kPsxCdTokenReadSDrv : kPsxCdTokenReadSCli;
    psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdReadS);
  } else {
    g_token = fromEntry ? kPsxCdTokenReadNDrv : kPsxCdTokenReadNCli;
    psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdReadN);
  }
}

// CDC-2b: one of the two places the command byte goes out before the token names it.
void issueSeek(int32_t useSeekP) {
  const uint8_t byte = useSeekP != 0 ? kPsxCdCmdSeekP : kPsxCdCmdSeekL;
  command(byte);
  g_token = byte;
}

// CDC-12b: the driver moves the sector itself.
void dmaSector() {
  if (g_sectorsToStart <= 0) {
    // A sector past the count goes to -1 and is dropped; every later one returns here.
    if (g_sectorsToStart == 0) {
      g_sectorsToStart -= 1;
    }
    return;
  }

  g_readDestInFlight = g_readDest;

  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  (void)psxCdRegRead(PSX_CD_INDEX_OFF);
  psxCdRegWrite(PSX_CD_REG3_OFF, 0);
  (void)psxCdRegRead(PSX_CD_REG3_OFF);
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG3_OFF, 0x80);

  // Per sector, not once at init, and neither value is the one the boot path installed.
  psxCdDelayWrite(0, PSX_MEMCTL_CDROM_DELAY_READ_VALUE);
  psxCdDelayWrite(1, PSX_MEMCTL_COM_DELAY_READ_VALUE);

  g_sectorsToStart -= 1;
  psxCdStartDma(g_readDest, g_wordsPerSector);
  g_readDest += g_wordsPerSector * 4;

  if (g_sectorsToStart == 0) {
    g_token = kPsxCdTokenPause;
    command(kPsxCdCmdPause);
  }
}

// CDC-12b's other half: the caller moves it, so all the driver does is say so.
void reportSectorReady() { deliver(kPsxCdSpecDataReady); }

// The CD-DA report, eight bytes into a fixed buffer.
void storeReport(uint8_t first) {
  g_report[0] = first;
  for (int32_t i = 1; i < 8; ++i) {
    g_report[i] = response();
  }
  deliver(kPsxCdSpecDataReady);
}

// CDC-12e: the length comes out of the caller's own buffer, and is one less than it says.
void storeTestResponse(uint8_t first) {
  g_testDest[0] = first;
  uint8_t remaining = static_cast<uint8_t>(g_testDest[1] - 1);
  int32_t index = 0;
  while (remaining != 0) {
    g_testDest[2 + index] = response();
    remaining = static_cast<uint8_t>(remaining - 1);
    ++index;
  }
  goIdle();
  deliver(kPsxCdSpecDone);
}

// CDC-11a: eight response bytes, of which one arm keeps the first three and the other the
// last three. Dispatched before INT3 reads its own byte, which is why all eight are here.
void storeLocFirst() {
  g_locDest[0] = response();
  g_locDest[1] = response();
  g_locDest[2] = response();
  discard(5);
  if (g_savedToken != kPsxCdTokenIdle) {
    popSavedToken();
    return;
  }
  goIdle();
  deliver(kPsxCdSpecDone);
}

void storeLocLast() {
  discard(5);
  g_locDest[0] = response();
  g_locDest[1] = response();
  g_locDest[2] = response();
  if (g_savedToken != kPsxCdTokenIdle) {
    popSavedToken();
    return;
  }
  goIdle();
  deliver(kPsxCdSpecDone);
}

// -- CDC-12d: the TOC walk -----------------------------------------------------------------

void startTocWalk() {
  if (!paramFifoReady()) {
    sendReinit();
    return;
  }
  g_token = kPsxCdTokenGetTd0;
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG2_OFF, 0);
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdGetTd);
}

void tocGotLeadOut() {
  g_tocBuf[0] = response();
  g_tocBuf[1] = response();
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  g_token = kPsxCdCmdGetTn;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdGetTn);
}

void tocGotTrackRange() {
  g_firstTrack = bcdToDec(response());
  g_lastTrack = bcdToDec(response());
  if (!paramFifoReady()) {
    g_trackCursor = g_firstTrack;
    sendReinit();
    return;
  }
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG2_OFF, decToBcd(g_firstTrack));
  g_token = kPsxCdCmdGetTd;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdGetTd);
  g_trackCursor = (g_firstTrack + 1) & 0xFF;
}

void tocGotTrackEntry() {
  // Three bytes per entry, two written. The cursor already names the *next* track, so
  // `3 * cursor - 3` puts track T at 3 * T and leaves entry 0 to tocGotLeadOut (CDC-12d).
  uint8_t* entry = g_tocBuf + 3 * g_trackCursor;
  entry[-3] = response();
  entry[-2] = response();

  if (static_cast<uint32_t>(g_lastTrack) < static_cast<uint32_t>(g_trackCursor)) {
    goIdle();
    deliver(kPsxCdSpecDone);
    return;
  }
  if (!paramFifoReady()) {
    // Note the cursor is not advanced here, where tocGotTrackRange's failure path sets it.
    sendReinit();
    return;
  }
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG2_OFF, decToBcd(g_trackCursor));
  g_token = kPsxCdCmdGetTd;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdGetTd);
  g_trackCursor = (g_trackCursor + 1) & 0xFF;
}

}  // namespace

extern "C" {

// CDC-13. Note the DICR write clears the flag byte on the way past, which is a second
// acknowledge path for the bits CDI-5 acknowledges.
void psxCdStartDma(void* dest, int32_t words) {
  psxDicrWrite((psxDicrRead() & 0x00FFFFFFu) | PSX_DICR_ENABLE_CD);
  psxDpcrWrite(psxDpcrRead() | PSX_DPCR_CD_ENABLE);
  psxDma3Write(dest, static_cast<uint32_t>(words) | PSX_DMA3_BCR_ONE_BLOCK,
               PSX_DMA3_CHCR_READ);
}

void psxInitCdCmdState() {
  g_token = 0;
  g_savedToken = 0;
  g_preemptible = 0;
  g_statusDest = nullptr;
  g_sectorsToStart = 0;
  g_readDest = nullptr;
  g_readDestInFlight = nullptr;
  g_mode = 0;
  g_wordsPerSector = 0;
  g_error[0] = 0;
  g_error[1] = 0;
  g_reinitTried = 0;
  g_initState = 0;
  g_initSpare = 0;
  g_paramDest = nullptr;
  g_locDest = nullptr;
  g_tocBuf = nullptr;
  g_testDest = nullptr;
  g_idDest = nullptr;
  g_idErrDest = nullptr;
  g_firstTrack = 0;
  g_lastTrack = 0;
  g_trackCursor = 0;
  for (int32_t i = 0; i < 8; ++i) {
    g_report[i] = 0;
  }
}

// -- CDC-4: the init -----------------------------------------------------------------------

int32_t psxCdInitDriver() {
  g_initState = kPsxCdInitPending;
  g_reinitTried = 0;
  g_initSpare = 0;

  // CDC-4: the setup runs with interrupts OFF and the poll below with them ON. The other
  // way round -- which is what 45 §3 recorded -- the drive's INT2 could never be taken and
  // the init could never complete.
  psxRomEnterCriticalSection();

  psxCdIrqMaskWrite(psxCdIrqMask() & ~static_cast<uint32_t>(PSX_IRQ_CD));
  psxCdIrqMaskWrite(psxCdIrqMask() & ~static_cast<uint32_t>(PSX_IRQ_CD_DMA));
  psxCdIrqAck(PSX_IRQ_CD);
  psxCdIrqAck(PSX_IRQ_CD_DMA);

  // CDI-6's switch, both halves, before any interrupt can arrive. Nothing else in the
  // image turns them on.
  (void)psxSetCdIrqAutoAck(1, 1);
  (void)psxSetCdIrqAutoAck(0, 1);

  // Written whole rather than or-ed, so it disables every channel it does not name.
  psxDpcrWrite(PSX_DPCR_INIT_VALUE);
  psxDicrWrite((psxDicrRead() & 0x00FFFFFFu) | PSX_DICR_ACK_CD);

  g_savedToken = kPsxCdTokenIdle;
  g_token = kPsxCdTokenInit;
  psxSetCdDmaBusy(0);
  g_preemptible = 0;

  // Clear every pending cause, then enable every cause: the same 0x1F into two registers
  // one byte apart with opposite meanings.
  psxCdRegWrite(PSX_CD_INDEX_OFF, 1);
  psxCdRegWrite(PSX_CD_REG3_OFF, 0x1F);
  psxCdSettle();
  psxCdEnableIrqs();

  psxCdIrqAck(PSX_IRQ_CD);
  psxCdIrqMaskWrite(psxCdIrqMask() | static_cast<uint32_t>(PSX_IRQ_CD));
  psxCdIrqMaskWrite(psxCdIrqMask() | static_cast<uint32_t>(PSX_IRQ_CD_DMA));

  psxRomExitCriticalSection();
  command(kPsxCdCmdInit);

  for (int32_t n = kPsxCdInitPollLimit;; --n) {
    if (g_initState == kPsxCdInitDone) {
      return 1;
    }
    // CDC-4: the timeout is tested between the two states, so a failure on the last
    // iteration is reported as a timeout. Both answer 0.
    if (n == 0) {
      return 0;
    }
    if (g_initState == kPsxCdInitFailed) {
      return 0;
    }
  }
}

// -- CDC-5, CDC-6, CDC-7, CDC-8: the four asynchronous commands ---------------------------

int32_t psxCdAsyncGetStatus(uint8_t* dest) {
  if (g_token != kPsxCdTokenIdle) {
    return 0;
  }
  undeliverAll();
  g_statusDest = dest;
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  // CDC-2b: destination, then token, then command.
  g_token = kPsxCdCmdGetStat;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdGetStat);
  // No parameter check: GetStat writes nothing to the FIFO to need one.
  return 1;
}

// SHELL-5: ours, and the only command issuer in this file that is not one of CDC-1's six
// slots. The shell needs a disc-presence test and GetID is the reference's own (63 §3);
// the reference's driver answers it (the 0x1A arms, CDC-11) but never asks it, because
// its shell is a separate program. This is psxCdAsyncGetStatus with two destinations.
int32_t psxCdAsyncGetId(uint8_t* dest, uint8_t* err_dest) {
  if (g_token != kPsxCdTokenIdle) {
    return 0;
  }
  undeliverAll();
  g_idDest = dest;
  g_idErrDest = err_dest;
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  // CDC-2b: destinations, then token, then command.
  g_token = kPsxCdCmdGetId;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdGetId);
  // No parameter check: GetID writes nothing to the FIFO to need one, as GetStat does not.
  return 1;
}

int32_t psxCdAsyncSetMode(int32_t mode) {
  if (g_token != kPsxCdTokenIdle) {
    return 0;
  }
  undeliverAll();
  // CDC-6: recorded before the check that can refuse the command, so a refusal leaves the
  // driver believing the drive is in a mode it never reached.
  g_mode = mode;
  if (!paramFifoReady()) {
    return 0;
  }
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG2_OFF, static_cast<uint8_t>(mode & 0xFF));
  g_token = kPsxCdCmdSetMode;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdSetMode);
  return 1;
}

int32_t psxCdAsyncRead(int32_t count, void* dest, int32_t mode) {
  if (g_token != kPsxCdTokenIdle) {
    return 0;
  }
  if (count <= 0) {
    return 0;
  }
  undeliverAll();

  // CDC-7: two counts of the same thing, decremented by different interrupts.
  psxSetCdSectorCount(count);
  g_sectorsToStart = count;
  g_readDest = static_cast<uint8_t*>(dest);
  g_mode = mode;
  // The window a seek may not preempt: command issued, drive not yet acknowledged.
  g_preemptible = 0;

  if ((mode & kPsxCdModeSectorFull) != 0) {
    g_wordsPerSector = 0x246;
  } else if ((mode & kPsxCdModeSectorRaw) != 0) {
    g_wordsPerSector = 0x249;
  } else {
    g_wordsPerSector = 0x200;
  }

  if (!paramFifoReady()) {
    return 0;
  }
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG2_OFF, static_cast<uint8_t>(mode & 0xFF));
  // The command byte is a SetMode; the token is what makes this a read.
  g_token = kPsxCdTokenRead;
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdSetMode);
  return 1;
}

int32_t psxCdAsyncSeek(const uint8_t* loc) {
  if (isClientRead(g_token)) {
    // CDC-8: a read is preemptible only once INT3 has acknowledged its command.
    if (g_preemptible == 0) {
      return 0;
    }
  } else if (g_token != kPsxCdTokenIdle) {
    return 0;
  }
  if (!paramFifoReady()) {
    return 0;
  }
  undeliverFive();
  if (isClientRead(g_token)) {
    g_savedToken = g_token;
  }
  psxCdRegWrite(PSX_CD_INDEX_OFF, 0);
  psxCdRegWrite(PSX_CD_REG2_OFF, loc[0]);
  psxCdRegWrite(PSX_CD_REG2_OFF, loc[1]);
  psxCdRegWrite(PSX_CD_REG2_OFF, loc[2]);
  psxCdRegWrite(PSX_CD_REG1_OFF, kPsxCdCmdSetLoc);
  g_token = kPsxCdTokenSeek;
  return 1;
}

void psxCdGetLastError(uint8_t* first, uint8_t* second) {
  *first = g_error[0];
  *second = g_error[1];
}

// -- CDC-11: the five causes ---------------------------------------------------------------

void psxCdOnAcknowledge() {
  // CDC-11a: these two are dispatched before any byte is read, which is what leaves all
  // eight of the response in the FIFO for them.
  if (g_token == 0x10) {
    storeLocFirst();
    return;
  }
  if (g_token == 0x11) {
    storeLocLast();
    return;
  }

  const uint8_t first = response();
  switch (g_token) {
    case kPsxCdCmdGetStat:
      *g_statusDest = first;
      goIdle();
      deliver(kPsxCdSpecDone);
      return;

    case 0x03:
    case 0x04:
    case 0x05:
      g_preemptible = 1;
      deliver(kPsxCdSpecDone);
      return;

    case 0x0B:
    case 0x0C:
    case 0x50:
      popSavedToken();
      return;

    case kPsxCdCmdSetMode:
    case 0x17:
      goIdle();
      deliver(kPsxCdSpecDone);
      return;

    case 0x0F:
      *g_paramDest = response();
      discard(3);
      goIdle();
      deliver(kPsxCdSpecDone);
      return;

    case 0x19:
      storeTestResponse(first);
      return;

    case kPsxCdCmdGetTn:
      tocGotTrackRange();
      return;

    case kPsxCdCmdGetTd:
      tocGotTrackEntry();
      return;

    case kPsxCdTokenGetTd0:
      tocGotLeadOut();
      return;

    case 0xE2:
      issueSeek(1);
      return;

    case kPsxCdTokenSeek:
      issueSeek(0);
      return;

    case kPsxCdTokenReadNDrv:
    case kPsxCdTokenReadSDrv:
    case kPsxCdTokenReadNCli:
    case kPsxCdTokenReadSCli:
      // CDC-11a: "the drive has answered, so the parameter FIFO is free" -- which is the
      // whole of what makes a read preemptible.
      g_preemptible = 1;
      return;

    case kPsxCdTokenRead:
    case kPsxCdTokenReadAlt:
      issueRead();
      return;

    case kPsxCdTokenIdle:
      deliver(kPsxCdSpecSpurious);
      return;

    default:
      // 0x07, 0x08, 0x09, 0x12, 0x15, 0x16, 0x1A, 0xCCC, 0xDDD and 0xFFF acknowledge and
      // are never reported. That is a caller's problem and not the driver's.
      return;
  }
}

void psxCdOnComplete() {
  // Read and discarded before anything is decided.
  (void)response();

  if (g_token == 0x12) {
    startTocWalk();
    return;
  }

  switch (g_token) {
    case 0x08:
    case 0x09:
    case kPsxCdCmdSeekL:
    case kPsxCdCmdSeekP:
      // The only arm that touches the stack, and it clears rather than pops: a Stop, Pause
      // or seek completing over a remembered read throws the read away.
      if (isClientRead(g_savedToken) || g_savedToken == 3 || g_savedToken == 4 ||
          g_savedToken == 5) {
        g_savedToken = kPsxCdTokenIdle;
      }
      goIdle();
      deliver(kPsxCdSpecDone);
      return;

    case 0x1A:
      for (int32_t i = 0; i < 4; ++i) {
        g_idDest[i] = response();
      }
      goIdle();
      deliver(kPsxCdSpecDone);
      return;

    case kPsxCdTokenInit:
      // CDC-4a: the init's only success path, and the only completion that reports by
      // variable rather than by event.
      g_initState = kPsxCdInitDone;
      goIdle();
      return;

    case kPsxCdTokenReinit:
      g_reinitTried = 0;
      goIdle();
      // A recovered error and a failed one are the same spec.
      deliver(kPsxCdSpecError);
      return;

    case kPsxCdTokenPause:
      goIdle();
      deliver(kPsxCdSpecDone);
      return;

    case kPsxCdTokenIdle:
      deliver(kPsxCdSpecSpurious);
      return;

    default:
      goIdle();
      deliver(kPsxCdSpecDone);
      return;
  }
}

void psxCdOnError() {
  // CDC-10: written on every error, before the dispatch, whatever was running.
  g_error[0] = response();
  g_error[1] = response();

  if (g_token == 0x1A) {
    g_idErrDest[0] = g_error[0];
    g_idErrDest[1] = g_error[1];
    for (int32_t i = 2; i < 4; ++i) {
      g_idErrDest[i] = response();
    }
    g_savedToken = kPsxCdTokenIdle;
    goIdle();
    deliver(kPsxCdSpecError);
    return;
  }

  if (g_token == kPsxCdTokenInit) {
    // CDC-4a: the token is left at 0xCCC, so every entry point refuses forever.
    g_initState = kPsxCdInitFailed;
    return;
  }

  if (g_reinitTried != 0) {
    g_reinitTried = 0;
    g_savedToken = kPsxCdTokenIdle;
    goIdle();
    deliver(kPsxCdSpecError);
    return;
  }

  // CDC-11c: one silent re-init per episode. Unlike CDC-4b this sets the token after the
  // command; the two re-init paths do not agree with each other.
  g_reinitTried = 1;
  g_savedToken = kPsxCdTokenIdle;
  command(kPsxCdCmdInit);
  g_token = kPsxCdTokenReinit;
}

void psxCdOnDataReady() {
  // Read first and unconditionally, so a data-ready interrupt always costs one byte of the
  // response FIFO whatever state the driver is in.
  const uint8_t first = response();

  // CDC-11d: routed on the interrupted token as well as the current one, so data for a
  // read a seek has preempted still reaches the read's own handler.
  if (isDriverRead(g_token) || isDriverRead(g_savedToken)) {
    dmaSector();
    return;
  }
  if (isClientRead(g_token) || isClientRead(g_savedToken)) {
    reportSectorReady();
    return;
  }
  if (g_token == 3 || g_token == 4 || g_token == 5) {
    storeReport(first);
    return;
  }
  // The reference tests `token == 0xFFFF` here and both sides of the test deliver 0x200.
  deliver(kPsxCdSpecSpurious);
}

void psxCdOnDataEnd() {
  // Reads no response byte at all. `token` is the handler's own copy, and clearing it is
  // what makes the last arm below fire a second time (CDC-11e).
  int32_t token = g_token;

  if (isDriverRead(token) || isDriverRead(g_savedToken)) {
    // Gated on the completed count, so a read whose DMAs have all landed says nothing.
    if (psxCdSectorCount() > 0) {
      deliver(kPsxCdSpecDataEnd);
    }
    if (isDriverRead(token)) {
      token = kPsxCdTokenIdle;
    } else {
      g_savedToken = kPsxCdTokenIdle;
    }
  }

  if (isClientRead(token) || isClientRead(g_savedToken)) {
    g_token = token;
    deliver(kPsxCdSpecDataEnd);
    if (isClientRead(token)) {
      token = kPsxCdTokenIdle;
    } else {
      g_savedToken = kPsxCdTokenIdle;
    }
  }

  if (token == 3 || token == 4 || token == 5) {
    g_token = token;
    deliver(kPsxCdSpecDataEnd);
    goIdle();
    return;
  }

  g_token = token;
  // CDC-11e: a read that ends here has just been reported on 0x80 and is reported again
  // here, because the token this arm reads is the copy the cascade above cleared.
  deliver(kPsxCdSpecSpurious);
}

// -- Ours ----------------------------------------------------------------------------------

int32_t psxCdToken() { return g_token; }

void psxSetCdToken(int32_t token) { g_token = token; }

int32_t psxCdSavedToken() { return g_savedToken; }

void psxSetCdSavedToken(int32_t token) { g_savedToken = token; }

int32_t psxCdPreemptible() { return g_preemptible; }

int32_t psxCdInitState() { return g_initState; }

int32_t psxCdReinitTried() { return g_reinitTried; }

int32_t psxCdMode() { return g_mode; }

int32_t psxCdWordsPerSector() { return g_wordsPerSector; }

int32_t psxCdSectorsToStart() { return g_sectorsToStart; }

void* psxCdReadDest() { return g_readDest; }

void psxSetCdParamDest(uint8_t* dest) { g_paramDest = dest; }

void psxSetCdLocDest(uint8_t* dest) { g_locDest = dest; }

void psxSetCdTocBuffer(uint8_t* dest) { g_tocBuf = dest; }

void psxSetCdTestDest(uint8_t* dest) { g_testDest = dest; }

void psxSetCdIdDest(uint8_t* dest) { g_idDest = dest; }

void psxSetCdIdErrDest(uint8_t* dest) { g_idErrDest = dest; }

int32_t psxCdFirstTrack() { return g_firstTrack; }

int32_t psxCdLastTrack() { return g_lastTrack; }

int32_t psxCdTrackCursor() { return g_trackCursor; }

const uint8_t* psxCdReport() { return g_report; }

}  // extern "C"
