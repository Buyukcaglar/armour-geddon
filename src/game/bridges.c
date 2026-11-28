/*
 * Calls between the main code and the loader segment (original: 1000:E24E..E26A,
 * run time 0800:..).
 *
 *   E24E / E254 / E25A  far calls into 1BAA (1358, 0FD4, 0E80) for near callers
 *   E260 / E265 / E268  for far callers from 1BAA: a near call through [B4A8], AX or
 *                       BP, then RETF. AX usually comes from the jump table at
 *                       0800:E26B.
 *   E454, F83E, FA5D,   more far calls into 1BAA for near callers, one per routine
 *   FA93, FA99, FAA5,   (thunk_<1BAA offset>); CCD3 first sets ES = CS:[E886].
 *   FAAB, FAE0, CCD3    The others at FA63..FA9F are the same, but no test reaches
 *                       them, so they stay recompiled; so does E260 (bridge_b4a8)
 *
 *
 * E265 is not a native: the loader enters game code through it that runs for a long
 * time (a whole screen) before it returns, and a native would run all of it nested,
 * out of reach of the main loop (no frames, no instruction budget: the demo hung).
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* lcall 1BAA:off; ret */
static void to_loader(uint16_t off, uint16_t ret_ip)
{
    push16(SEG_MAIN);
    push16(ret_ip);
    cpu.cs = SEG_LOADER;
    cpu.ip = off;
    charge(1);
    rt_call(RET_FAR);
    if (cpu.cs != SEG_MAIN || cpu.ip != ret_ip) return;
    charge(1);
    ret_near();
}

void native_loader_1358(void) { to_loader(0x1358, 0xE253); }
void native_loader_0fd4(void) { to_loader(0x0FD4, 0xE259); }
void native_loader_0e80(void) { to_loader(0x0E80, 0xE25F); }

/* FA5D..FAAB, FAE0: lcall 1BAA:off at `at`, then ret */
#define THUNK(at, off) void native_thunk_##off(void) { to_loader(0x##off, (uint16_t)(0x##at + 5)); }
THUNK(E454, 6080)
THUNK(F83E, 88C0)
THUNK(FA5D, B322)
THUNK(FA8D, 9EA4)
THUNK(FA93, A113)
THUNK(FA99, 9C2E)
THUNK(FAA5, 9A10)
THUNK(FAAB, 9440)
THUNK(FAE0, C5E0)

void native_thunk_4BAE(void)
{
    cpu.es = rw(SEG_MAIN, 0xE886);
    charge(1);
    to_loader(0x4BAE, 0xCCDD);
}

/* call target; retf */
static void bridge(uint16_t target, uint16_t ret_ip)
{
    push16(ret_ip);
    cpu.ip = target;
    charge(1);
    rt_call(RET_NEAR);
    if (cpu.cs != SEG_MAIN || cpu.ip != ret_ip) return;
    charge(1);
    ret_far();
}

/* E260 stays recompiled (not reached by any test) */
void native_bridge_b4a8(void) { bridge(rw(cpu.ds, 0xB4A8), 0xE264); }
void native_bridge_bp(void) { bridge(cpu.bp, 0xE26A); }
