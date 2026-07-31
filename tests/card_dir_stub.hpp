#pragma once

// A fake memory card, standing in for the transport the directory layer drives.
//
// DIR-13: everything in src/boot/card_directory.cpp is portable except the calls into
// the transport, so substituting those substitutes the whole card. The stub answers a
// request synchronously -- it copies the frame and invokes the outcome slot before
// returning -- which is what lets DIR-4c's untimed waits terminate here.

#include <stdint.h>

// A whole card: FIO-1 puts the data blocks at frames 64-1023.
inline constexpr int32_t kFakeCardFrames = 1024;
inline constexpr int32_t kFakeCardFrameBytes = 128;

// How the next request should end. kFakeCardOk copies the frame and reports Done.
enum FakeCardFault {
  kFakeCardOk = 0,
  kFakeCardRefuse,    // the request is not even accepted
  kFakeCardFail,      // accepted, then reported through A0(A8h)
  kFakeCardNewCard,   // accepted, then reported through A0(AAh)
  kFakeCardBadFrame,  // accepted, then reported through A0(AEh) -- FIO-4's trigger
};

// kFakeCardBadFrame applies to this sector only, so FIO-4's spare can still take data.
extern int32_t g_fakeCardBadSector;

extern uint8_t g_fakeCard[2][kFakeCardFrames][kFakeCardFrameBytes];
extern FakeCardFault g_fakeCardReadFault;
extern FakeCardFault g_fakeCardWriteFault;
extern int32_t g_fakeCardReads;
extern int32_t g_fakeCardWrites;
extern int32_t g_fakeCardInfos;
// The sectors the last run touched, in order, so a test can assert DIR-8a's ordering.
inline constexpr int32_t kMaxFakeCardTrace = 128;
extern int32_t g_fakeCardWriteTrace[kMaxFakeCardTrace];
extern int32_t g_fakeCardWriteTraceCount;
// DIR-4d's undeliveries and DIR-4e's deliveries, counted.
extern int32_t g_fakeCardDelivers;
extern int32_t g_fakeCardUndelivers;
extern int32_t g_fakeCardLastDeliverSpec;

void resetFakeCard();
// Writes 'M','C' into a channel's header frame and a valid checksum into every frame,
// so a load succeeds.
void formatFakeCard(int32_t chan);
// Stamps one frame's checksum after a test has edited it.
void stampFakeFrame(int32_t chan, int32_t frame);
