// The boot screen, stubbed for the shell's tests.
//
// SCR-8's real one talks to the GPU and reads a header the target build generates, neither
// of which a host test wants. What the shell's tests DO care about is SCR-1's ordering --
// the screen is drawn before the wait starts, not after it -- so this counts calls.

#include <psx/boot_screen.hpp>

namespace {
int32_t g_screens = 0;
}

int32_t psxTestScreenCount() { return g_screens; }
void psxTestScreenReset() { g_screens = 0; }

extern "C" void psxBootScreen() { ++g_screens; }
