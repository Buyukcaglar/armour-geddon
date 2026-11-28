/* Helpers for the hand-written replacements of original functions (see rt.h, Native).
 *
 * A native works on the same machine state as the original code: the registers in
 * `cpu` and the 1 MB `mem`. Variables the original keeps in memory stay there,
 * because other original code reads them; the C names them. Each native leaves
 * every register and flag as the original does, so the recompiled code around it
 * keeps working, and `AG_VERIFY=<name>` can compare the two. */
#ifndef AG_NATIVE_H
#define AG_NATIVE_H

#include <stdio.h>
#include <stdlib.h>

#include "recomp/rt.h"

/* Run-time segments of the ARMOUR image (Ghidra segment - 0x800) */
#define SEG_MAIN    0x0800              /* Ghidra 1000 */
#define SEG_LOADER  0x1BAA              /* Ghidra 23AA: file loading, LZSS, 3D objects */
#define SEG_DATA    0x3615              /* Ghidra 3E15: DS */

static inline void ret_near(void) { cpu.ip = pop16(); }
static inline void ret_far(void) { cpu.ip = pop16(); cpu.cs = pop16(); }

/* The time the original would have taken, in instructions: real-time mode derives
 * its clock from this count. */
static inline void charge(uint64_t instructions) { cpu.icount += instructions; }

/* INT n as the original executes it. Only DOS/BIOS services the platform provides
 * can be called this way (the game does not hook INT 21h). */
static inline void native_int(uint8_t n)
{
    if (rw(0, (uint16_t)(n * 4 + 2)) != 0xF000) {
        fprintf(stderr, "native: INT %02Xh is hooked by the program\n", n);
        abort();
    }
    do_int(n);
}

/* Flags as a CMP of two equal bytes leaves them */
static inline void flags_equal(void)
{
    cpu.zf = 1; cpu.pf = 1; cpu.cf = 0; cpu.sf = 0; cpu.of = 0; cpu.af = 0;
}

#endif
