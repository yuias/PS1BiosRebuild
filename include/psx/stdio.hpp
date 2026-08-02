#pragma once

// Character I/O: B0(3Ah)-B0(3Dh) and B0(3Fh).
//
// Implements docs/spec/24-character-io.md.
//
// SYS-7's adjustA0Table republishes these as A0(08h), A0(09h) and A0(3Bh)-A0(3Eh), with
// no code here -- CHR-1a. Note the shift: A0(3Eh) is puts, not putchar.
//
// Three things catch callers out:
//
//   * putchar is a terminal, putc is not. putchar expands a tab to the next eight-column
//     stop, sends CRLF for a newline and tracks a column; putc(c, 1) does none of that.
//   * getchar is not getc(0). It masks to seven bits and ignores the read's result, so
//     it can never report end of input.
//   * puts adds no newline and prints "<NULL>" for a null pointer.

#include <stdint.h>

extern "C" {

// B0(3Ah). The sign-extended byte, or -1. CHR-4a: a data byte of 0xFF is the same value
// as the failure return, and that is deliberate.
int32_t psxGetc(int32_t fd);

// B0(3Bh). Character first, descriptor second -- the opposite of fputc. Returns write's
// result. CHR-6a: none of putchar's terminal behaviour applies.
int32_t psxPutc(int32_t c, int32_t fd);

// B0(3Ch). CHR-5: masks 0x7F and does not check the read, so it never returns -1 and
// never reports end of input.
int32_t psxGetchar();

// B0(3Dh). CHR-3. Always writes to descriptor 1 (CHR-3d).
int32_t psxPutchar(int32_t c);

// B0(3Fh). CHR-7: no trailing newline, and "<NULL>" for a null pointer.
void psxPuts(const char* s);

// B0(3Eh), and A0(3Dh) through SYS-7's adjuster. A line editor, not a read: it loops on
// getchar, echoes through putchar, and handles six control characters (STD-2).
//
// Three things catch callers out:
//
//   * `buf` must be at least 126 BYTES. STD-2 bounds the line at 125 characters and puts
//     the terminator on the byte after -- gets takes no size, so the reference chose one.
//   * It NEVER returns null, and it cannot end on end of input: CHR-6's getchar has no
//     way to report one, so only 0x0A or 0x0D leaves the loop.
//   * Everything it refuses -- a full line, or a character the class table calls
//     unprintable -- is answered with a 0x07 rather than dropped silently.
const char* psxGets(char* buf);

// CHR-2: the column putchar tracks. Exported so C0(1Bh) can clear it with the console
// and so tests can observe it.
int32_t psxTerminalColumn();
void psxResetTerminalColumn();

}  // extern "C"
