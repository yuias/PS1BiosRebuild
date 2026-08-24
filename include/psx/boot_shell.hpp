#pragma once

#include <stdint.h>

// The boot shell slot: docs/spec/48-boot-shell.md.
//
// The reference puts a 416 KiB program between POST 7 and POST 8. Only one thing that
// program does is a contract with the rest of the boot -- it holds the boot until the
// drive reports a disc -- and only that is implemented here (SHELL-2).

extern "C" {

// SHELL-1. Arms the drive, then waits. Returns once a disc is present; on a machine with
// an empty drive it does not return, which is the point.
void psxBootShell();

// SHELL-4: one probe. 1 a disc, 0 no disc, -1 the drive did not answer at all.
//
// The three-way answer is what makes SHELL-6's recovery possible: -1 is the only outcome
// that says nothing about the drive's contents, and it is the one that re-arms.
int32_t psxBootShellProbe();

// SHELL-5's seam. Forwards to psxCdAsyncGetId on the target -- there is no vector to
// cross, both ends being ROM-resident, so this exists for one reason: it lets tests/ put
// a fake drive under the loop above, the same way CDF-19 does for the file system.
int32_t psxRomCdAsyncGetId(uint8_t* dest, uint8_t* err_dest);

}  // extern "C"
