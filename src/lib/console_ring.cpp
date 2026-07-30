// The console ring buffer: C0(15h), C0(17h), C0(18h), C0(19h).
//
// Implements docs/spec/26-console-ring.md.
//
// C-functions, so kernel-resident -- no PSX_ROM_UNIT. RING-9: nothing here is
// target-only, so tests/ builds the whole file.

#include <psx/console_ring.hpp>

#include <psx/printf.hpp>

namespace {

// RING-7.
int32_t g_ignore_flow_control;

// RING-8a: A0(B2h), which both psxIoAbort and the Ctrl-C branch end in, is unread. One
// internal entry point rather than two deferrals, so the call sites are already right
// when it is read. Deliberately not published at A0(B2h) -- claiming the slot would
// claim an implementation.
void abortExit(int32_t /*code*/) {}

// RING-2a: the reference compares against ring + 0x10C, which is this.
char* ringEnd(PsxConsoleRing* ring) { return ring->data + kPsxConsoleRingBytes; }

}  // namespace

extern "C" {

int32_t psxIgnoreFlowControl() { return g_ignore_flow_control; }

void psxSetIgnoreFlowControl(int32_t value) { g_ignore_flow_control = value; }

void psxIoAbort(const char* a, const char* b) {
  psxKernelPrintf("ioabort exit:%s %s\n", a, b);
  abortExit(1);
}

void psxCircPutc(int32_t c, PsxConsoleRing* ring) {
  char* next = ring->write + 1;
  if (next >= ringEnd(ring)) {
    next = ring->data;
  }
  // RING-4a: full. The character is dropped, and there is no return value to say so --
  // which is why the capacity is 255 and not 256 (RING-2b).
  if (next == ring->read) {
    return;
  }
  // The pre-increment pointer, so the wrap computed above only takes effect next time.
  *ring->write = static_cast<char>(c);
  ring->write = next;
}

int32_t psxCircGetc(PsxConsoleRing* ring) {
  if (ring->read == ring->write) {
    // RING-5a: diagnosed and then popped anyway -- the read pointer advances past the
    // write pointer and the ring reads as full. Not repaired; the caller is expected to
    // test emptiness first. RING-5c: the reference's second argument is whatever $a1
    // held, which is undefined behaviour rather than an observable result (HEAP-0).
    psxIoAbort("_circgetc", "");
  }
  // RING-5b: unsigned, unlike getc's sign-extended byte (CHR-4a).
  const int32_t c = static_cast<uint8_t>(*ring->read);
  ring->read += 1;
  if (ring->read >= ringEnd(ring)) {
    ring->read = ring->data;
  }
  return c;
}

void psxCdevInput(PsxConsoleRing* ring, int32_t c) {
  // RING-6: sign-extended from the low byte, which is what makes the seven-bit tests
  // below match 0x93 and 0x91 as well as 0x13 and 0x11 (RING-6a).
  const int8_t ch = static_cast<int8_t>(c);

  // A NUL and verbatim mode both skip the discipline and go straight to the store.
  if (ch != 0 && (ring->flags & kPsxRingVerbatim) == 0) {
    // Eight bits here, seven below. RING-6c: this falls through to the store, so a
    // Ctrl-C that does not abort still reaches the reader.
    if (static_cast<uint8_t>(ch) == 0x03 && (ring->flags & kPsxRingAbortOnCtrlC) != 0) {
      abortExit(1);
    }
    switch (ch & 0x7F) {
      case 0x13:  // XOFF
        // RING-7: when the switch is set the character is dropped and nothing stops.
        if (psxIgnoreFlowControl() == 0) {
          ring->flags |= kPsxRingStopped;
        }
        // RING-6d: not stored either way.
        return;
      case 0x11:  // XON
        ring->flags &= ~kPsxRingStopped;
        return;
      default:
        break;
    }
  }

  // RING-6b: the stop bit gates input too, so everything typed between the XOFF and the
  // XON is lost. The XON is matched above, which is the only reason this ever clears.
  if ((ring->flags & kPsxRingStopped) != 0) {
    return;
  }
  psxCircPutc(ch, ring);
}

}  // extern "C"
