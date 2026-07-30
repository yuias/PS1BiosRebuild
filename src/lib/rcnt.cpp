// The root counter API's decision logic, and the per-source clear flags.
//
// Implements docs/spec/16-root-counters.md, RCNT-3, RCNT-4a, RCNT-8, RCNT-9 and RCNT-10.
//
// Portable and host-tested; the counter and I_MASK accesses live in
// src/kernel/rcnt_shim.cpp. The mode-word mapping in particular is worth testing away
// from hardware -- one of its three input bits acts when clear.

#include <psx/rcnt.hpp>

namespace {

// RCNT-9: the IRQ-6c flags. They live here rather than in the interrupt shim because
// this group owns their public setter, and because plain memory needs no hardware.
//
// C0(00h) initialises them through psxChangeClearRCnt, so 1 is not assumed here.
int32_t g_clearFlags[kPsxIrqSourceCount];

}  // namespace

extern "C" {

uint32_t psxRcntIndex(int32_t spec) {
  // RCNT-3. The reference also compares the masked value against 0xF2000000, which can
  // never match; the mask alone already gives the event class the same meaning as a bare
  // counter number, so only the mask is reproduced.
  return static_cast<uint32_t>(spec) & 0xFFFF;
}

bool psxRcntSpecValid(int32_t spec) { return psxRcntIndex(spec) < kPsxRcntCount; }

uint32_t psxRcntMaskBit(int32_t spec) {
  const uint32_t index = psxRcntIndex(spec);
  if (index >= kPsxIrqSourceCount) {
    // RCNT-8: the reference reads past its four-entry table here. HEAP-0 -- an
    // out-of-bounds read is undefined behaviour, so it is bounded rather than copied.
    return 0;
  }
  // The same four bits IRQ-3 lists, which is what the reference's table holds: index 3 is
  // VBLANK, so StartRCnt(3) unmasks it even though there is no third counter.
  return psxIrqBit(static_cast<PsxIrqSource>(index));
}

uint16_t psxRcntModeWord(int32_t mode) {
  // RCNT-4a: three input bits, each contributing a different output bit, over a base that
  // is always present. What the resulting hardware bits mean is not established, so the
  // mapping is reproduced without naming them.
  uint32_t word = (mode & 0x0010) != 0 ? 0x49u : 0x48u;
  // The only bit that acts when CLEAR, so passing 0 is not "no options".
  if ((mode & 0x0001) == 0) {
    word |= 0x100u;
  }
  if ((mode & 0x1000) != 0) {
    word |= 0x010u;
  }
  return static_cast<uint16_t>(word);
}

int32_t psxChangeClearRCnt(int32_t spec, int32_t flag) {
  // RCNT-3: no 0xFFFF mask here, unlike the five B0 functions -- so this one does not
  // accept an event class as a spec.
  if (spec < 0 || static_cast<uint32_t>(spec) >= kPsxIrqSourceCount) {
    // RCNT-8: the reference indexes its table raw. Bounded, per HEAP-0.
    return 0;
  }
  const int32_t previous = g_clearFlags[spec];
  g_clearFlags[spec] = flag;
  return previous;
}

bool psxRcntClearEnabled(PsxIrqSource source) { return g_clearFlags[source] != 0; }

}  // extern "C"
