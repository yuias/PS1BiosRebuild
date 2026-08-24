#pragma once

#include <stdint.h>

// How many times psxBootScreen has been called, so SCR-1's "before the wait" is testable.
int32_t psxTestScreenCount();
void psxTestScreenReset();
