// The root counter entry points and their register access.
//
// Implements docs/spec/16-root-counters.md, RCNT-1, RCNT-2, RCNT-4 through RCNT-7.
//
// Separated from the decision logic in src/lib/rcnt.cpp because these touch the counter
// registers and I_MASK, which tests/ cannot reach (RCNT-10). These are B-functions, so
// they belong in the relocated kernel -- no PSX_ROM_TEXT.

#include <psx/rcnt.hpp>

#include <psx/hardware.inc>

static_assert(kPsxRcntCount == PSX_RCNT_COUNT,
              "kPsxRcntCount must match PSX_RCNT_COUNT");

namespace {

// RCNT-2: counts, modes and targets are sixteen-bit accesses.
volatile uint16_t* counterField(uint32_t index, uint32_t offset) {
  return reinterpret_cast<volatile uint16_t*>(
      PSX_RCNT_BASE + index * PSX_RCNT_STRIDE + offset);
}

volatile uint32_t& irqMask() {
  return *reinterpret_cast<volatile uint32_t*>(PSX_IRQ_BASE + PSX_IRQ_MASK_OFF);
}

}  // namespace

extern "C" {

int32_t psxSetRCnt(int32_t spec, int32_t target, int32_t mode) {
  if (!psxRcntSpecValid(spec)) {
    return 0;
  }
  const uint32_t index = psxRcntIndex(spec);
  // RCNT-4: all three writes are required and the order is fixed. Writing mode 0 first is
  // how the counter is stopped before its target changes.
  *counterField(index, PSX_RCNT_MODE_OFF) = 0;
  *counterField(index, PSX_RCNT_TARGET_OFF) = static_cast<uint16_t>(target);
  *counterField(index, PSX_RCNT_MODE_OFF) = psxRcntModeWord(mode);
  return 1;
}

int32_t psxGetRCnt(int32_t spec) {
  if (!psxRcntSpecValid(spec)) {
    // Indistinguishable from a counter that really reads zero, as in the reference.
    return 0;
  }
  // RCNT-5: 16-bit and zero-extended, so never negative.
  return *counterField(psxRcntIndex(spec), PSX_RCNT_COUNT_OFF);
}

int32_t psxStartRCnt(int32_t spec) {
  // RCNT-6: unconditional, and deliberately a separate statement from the result below.
  // The reference puts this store in the range check's branch delay slot, so it happens
  // whatever spec is -- StartRCnt(3) unmasks VBLANK and then reports failure.
  irqMask() |= psxRcntMaskBit(spec);
  return psxRcntSpecValid(spec) ? 1 : 0;
}

int32_t psxStopRCnt(int32_t spec) {
  irqMask() &= ~psxRcntMaskBit(spec);
  // RCNT-7: no range check and always 1, so this is not StartRCnt's mirror -- for spec 3
  // it masks VBLANK off and reports success where StartRCnt(3) reports failure.
  return 1;
}

int32_t psxResetRCnt(int32_t spec) {
  if (!psxRcntSpecValid(spec)) {
    return 0;
  }
  // RCNT-5: the count only, so a running counter keeps its configuration.
  *counterField(psxRcntIndex(spec), PSX_RCNT_COUNT_OFF) = 0;
  return 1;
}

}  // extern "C"
