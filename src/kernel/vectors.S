/*
 * Syscall dispatch trampolines and dispatchers.
 *
 * Implements docs/spec/02-syscall-layer.md, SYS-3, SYS-4, SYS-6 and SYS-8.
 *
 * The four trampolines must be the first thing in the kernel image and must stay
 * exactly 16 bytes each: the ROM installer copies three of them verbatim to
 * 0xA0/0xB0/0xC0, and that copy is a flat block move.
 */

#include <psx/hardware.inc>

    .set noreorder
    .set noat

    .section .kernel.trampolines, "ax", @progbits

/*
 * Slot 0 is not installed as a vector. The ROM calls it directly, at the kernel
 * image's base address, to prepare the kernel's RAM before anything else runs.
 */
    .globl kernelEntry
    .type kernelEntry, @function
kernelEntry:
    lui     $t0, %hi(kernelInit)
    addiu   $t0, $t0, %lo(kernelInit)
    jr      $t0
    nop
    .size kernelEntry, . - kernelEntry

/* Slot 1 -> 0xA0 */
    .globl trampolineA0
trampolineA0:
    lui     $t0, %hi(dispatchA0)
    addiu   $t0, $t0, %lo(dispatchA0)
    jr      $t0
    nop

/* Slot 2 -> 0xB0 */
    .globl trampolineB0
trampolineB0:
    lui     $t0, %hi(dispatchB0)
    addiu   $t0, $t0, %lo(dispatchB0)
    jr      $t0
    nop

/* Slot 3 -> 0xC0 */
    .globl trampolineC0
trampolineC0:
    lui     $t0, %hi(dispatchC0)
    addiu   $t0, $t0, %lo(dispatchC0)
    jr      $t0
    nop

/* -------------------------------------------------------------------------- */
/* Dispatchers.                                                               */
/* -------------------------------------------------------------------------- */

    .section .kernel.dispatch, "ax", @progbits

/*
 * $t1 holds the function number on entry. $t0 and $t1 are both destroyed, which
 * is part of the documented convention -- callers must not keep live values in
 * them across a BIOS call.
 *
 * Each dispatcher ends in `jr`, not `jal`, so $ra still points at the original
 * caller and the target function returns straight there. The dispatcher is not
 * on the return path.
 */
    .macro Dispatch base
    li      $t0, \base
    sll     $t1, $t1, 2
    /*
     * `add`, not `addu`: a wildly out-of-range function number then raises an
     * arithmetic overflow exception instead of loading a pointer from wherever
     * the sum happened to land. It is a weak guard -- the index is not bounds
     * checked -- but it costs nothing and the reference ROMs do the same.
     */
    add     $t0, $t0, $t1
    lw      $t0, 0($t0)
    nop                     /* load delay slot: $t0 is not ready yet */
    jr      $t0
    nop
    .endm

    .globl dispatchA0
    .type dispatchA0, @function
dispatchA0:
    Dispatch PSX_A0_TABLE
    .size dispatchA0, . - dispatchA0

    .globl dispatchB0
    .type dispatchB0, @function
dispatchB0:
    Dispatch PSX_B0_TABLE
    .size dispatchB0, . - dispatchB0

    .globl dispatchC0
    .type dispatchC0, @function
dispatchC0:
    Dispatch PSX_C0_TABLE
    .size dispatchC0, . - dispatchC0

/*
 * Slots whose reference entry crashes or hangs point here, and so do slots this
 * project has not written yet. Returning -1 rather than halting is deliberate:
 * software probes for optional functions by calling them, and a halt would turn
 * a survivable probe into a hang.
 *
 * ALIAS-4: this is not the stub for a slot the reference fills with a working
 * do-nothing. Those get syscallNoOp below, because there the reference answers
 * a caller rather than killing it.
 */
    .globl syscallUnimplemented
    .type syscallUnimplemented, @function
syscallUnimplemented:
    jr      $ra
    addiu   $v0, $zero, -1
    .size syscallUnimplemented, . - syscallUnimplemented

/*
 * ALIAS-4a's fifty-one slots. The reference fills each with a two-instruction
 * function that returns zero, so a caller gets a value and carries on; -1 there
 * would be a deviation with nothing to recommend it.
 */
    .globl syscallNoOp
    .type syscallNoOp, @function
syscallNoOp:
    jr      $ra
    move    $v0, $zero
    .size syscallNoOp, . - syscallNoOp

/*
 * Cross-vector thunk. Lets a slot in one table resolve to a function reached
 * through a different vector.
 *
 * $t2 is the scratch register because $t0 is about to be overwritten by the
 * destination dispatcher anyway, and $t1 must survive until the delay slot sets
 * it. As a `jr`, the redirection is invisible to the caller.
 */
    .macro SyscallThunk vector, number
    addiu   $t2, $zero, \vector
    jr      $t2
    addiu   $t1, $zero, \number
    nop
    .endm

/* B0(56h)/B0(57h) hand out the table addresses so that callers do not have to
 * hardcode them. */
    .globl getC0TableAddr
    .type getC0TableAddr, @function
getC0TableAddr:
    jr      $ra
    li      $v0, PSX_C0_TABLE
    .size getC0TableAddr, . - getC0TableAddr

    .globl getB0TableAddr
    .type getB0TableAddr, @function
getB0TableAddr:
    jr      $ra
    li      $v0, PSX_B0_TABLE
    .size getB0TableAddr, . - getB0TableAddr
