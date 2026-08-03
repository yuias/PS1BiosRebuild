// The chain node the controller pad and the memory card share.
//
// Implements docs/spec/41-controller-pad.md, PAD-2.
//
// B-functions reach this, so kernel-resident -- no PSX_ROM_UNIT. The hardware accessors
// are CARD-9's shim, reused verbatim (PAD-9).

#include <psx/port_node.hpp>

#include <psx/card.hpp>
#include <psx/pad.hpp>
#include <psx/rcnt.hpp>

namespace {

PsxExcNode g_node;

}  // namespace

extern "C" {

// B0(5Bh)'s flag. Named storage because the function itself now lives in the patch
// surface (src/kernel/pad_patch_surface.S) -- it is the anchor games measure their
// patch offsets from (PATCH-1), so its body must head that fixed-layout region.
int32_t psxPortPadClearWord;

PsxExcNode* psxPortNode() { return &g_node; }
int32_t psxPortPadClearFlag() { return psxPortPadClearWord; }

void psxPortNodeFill() {
  g_node.next = nullptr;
  g_node.handler = psxPortNodeHandler;
  g_node.verifier = psxPortNodeVerifier;
}

int32_t psxPortNodeVerifier() {
  // PAD-2b, SCHED-1a: IRQ-5's shape, for VBLANK. Mask before status.
  if ((psxCardIrqMask() & kPsxCardIrqVblank) == 0) {
    return 0;
  }
  return (psxCardIrqStat() & kPsxCardIrqVblank) != 0 ? 1 : 0;
}

void psxPortNodeHandler(int32_t) {
  // PAD-2a: the pad runs before the acknowledge and the card after it, so a slow frame of
  // polling delays the acknowledge for both.
  if (psxPadEnabled() != 0) {
    psxPadTick();
  }

  // SCHED-1c: clearing this flag leaves VBLANK asserted with the timer node already told
  // not to clear it, and the machine takes the interrupt again immediately. Reproduced,
  // and not guarded against -- and now it is the whole node that hangs, not the card.
  if (psxPortPadClearWord != 0) {
    psxCardAcknowledgeIrq(kPsxCardIrqVblank);
  }

  if (psxCardRunning() != 0) {
    psxCardTick();
  }
  // SCHED-1b: returns, so the chain walk continues. IRQ-6b's timer handlers resume the
  // thread instead; this one deliberately gets out of the way.
}

int32_t psxPortNodeStart(int32_t ack_vblank, int32_t* client_flag) {
  // PAD-3, CARD-7d: first, and outside the critical section, as the reference has it.
  psxStartPort();
  psxCardEnterCriticalSection();
  // CARD-7: dequeue first, so a second call replaces rather than doubles. That is what
  // makes both StartPad and StartCard idempotent, and what makes calling them in either
  // order leave exactly one registration.
  psxSysDeqIntRP(2, &g_node);
  psxSysEnqIntRP(2, &g_node);
  // PAD-2d: the one difference between the two starts.
  if (ack_vblank != 0) {
    psxCardAcknowledgeIrq(kPsxCardIrqVblank);
  }
  psxCardUnmaskVblank();
  psxChangeClearPad(1);
  // CARD-7a: RCNT-1's zero case -- the timer node must stop acknowledging VBLANK so this
  // node can. Spec 3 is VBLANK (IRQ-3).
  psxChangeClearRCnt(3, 0);
  if (client_flag != nullptr) {
    *client_flag = 1;
  }
  psxCardExitCriticalSection();
  return 1;
}

void psxPortNodeStop(int32_t* client_flag) {
  psxCardEnterCriticalSection();
  psxChangeClearRCnt(3, 1);
  psxSysDeqIntRP(2, &g_node);
  if (client_flag != nullptr) {
    *client_flag = 0;
  }
  psxCardExitCriticalSection();
  // CARD-7b: and that is all. VBLANK stays unmasked, ChangeClearPad is not undone, and
  // the controller port is not stopped. StopRCnt is asymmetric the same way (RCNT-7).
}

// psxChangeClearPad itself is src/kernel/pad_patch_surface.S -- see the note on
// psxPortPadClearWord above. tests/ substitutes a host version (pad_stub.cpp).

}  // extern "C"
