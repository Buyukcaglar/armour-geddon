/*
 * Requests to the sound driver (original: 1000:1679..16FD and 3547..3576, run time
 * 0800:..). The driver (SOUND.EXE's choice: AdLib, Sound Blaster, Roland, ...) is
 * loaded at segment 18A8; far entry 18A8:0004 is its service call, and the bytes
 * at 18A8:0008 (music), 000A and 000B (effects) are requests it picks up from the
 * timer. [1A0E] is set once a driver is in.
 *
 *   1679 sound_service    the service call with SI = 0, if there is a driver
 *   16A2 sound_load       loads the driver file named at DX into 18A8:0000 (the
 *                         packed loader, 1BAA:6A33) and starts it: the eight
 *                         bytes at DS:1A00 go to DS:AFF8, then the service call
 *                         with SI = AFF8 and AX = [010C]; CF set if either fails
 *   16F0 sound_effect     effect AL (18A8:000A)
 *   3547, 354C, 3551, 3556
 *                         effect 5, 9, 9, 4, AX kept
 *
 * The other effect entries stay recompiled: 3565, 356A and 356F (effects 5, 6, 7)
 * are only called on paths no test reaches (a weapon lock, damage), and 3541,
 * 355B and 3560 have no direct callers.
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

#define SEG_SOUND       0x18A8
#define SERVICE         0x0004
#define EFFECT          0x000A

/* DS */
#define DEST_SEG        0x0134
#define DEST_OFF        0x0136
#define FILE_NAME       0x013C
#define START_AX        0x010C
#define START_ARGS      0x1A00
#define START_COPY      0xAFF8
#define DRIVER_IN       0x1A0E          /* u8 */

/* CS */
#define CS_DS           0x12FC

static uint64_t work;

/* lcall from 0800:<ret_ip> to seg:off; 0 if it did not come back */
static int call_far(uint16_t seg, uint16_t off, uint16_t ret_ip)
{
    push16(SEG_MAIN);
    push16(ret_ip);
    cpu.cs = seg;
    cpu.ip = off;
    rt_call(RET_FAR);
    work += 1;
    return cpu.cs == SEG_MAIN && cpu.ip == ret_ip;
}

static void done(void) { charge(work + 1); ret_near(); }

/* 1679 */
void native_sound_service(void)
{
    work = 0;
    f_sub8(rb(cpu.ds, DRIVER_IN), 0);
    work += 2;
    if (!cpu.zf) {
        cpu.si = f_xor16(cpu.si, cpu.si);
        work += 1;
        if (!call_far(SEG_SOUND, SERVICE, 0x1687)) { charge(work); return; }
        cpu.ds = rw(SEG_MAIN, CS_DS);
        work += 1;
    }
    done();
}

/* 16A2 */
void native_sound_load(void)
{
    work = 0;
    ww(cpu.ds, FILE_NAME, cpu.dx);
    ww(cpu.ds, DEST_OFF, 0);
    ww(cpu.ds, DEST_SEG, SEG_SOUND);
    work += 4;
    if (!call_far(SEG_LOADER, 0x6A33, 0x16B7)) { charge(work); return; }
    work += 1;
    if (!cpu.cf) {
        cpu.es = rw(SEG_MAIN, CS_DS);
        cpu.di = START_COPY;
        cpu.si = START_ARGS;
        cpu.cx = 4;
        str_movsw(REP, cpu.ds);
        cpu.ax = SEG_SOUND;
        cpu.es = cpu.ax;
        cpu.ax = rw(cpu.ds, START_AX);
        cpu.si = START_COPY;
        work += 9;
        if (!call_far(SEG_SOUND, SERVICE, 0x16D9)) { charge(work); return; }
        cpu.al = f_or8(cpu.al, cpu.al);
        work += 2;
        if (!cpu.zf) { cpu.cf = 0; work += 1; done(); return; }
    }
    cpu.cf = 1;
    work += 1;
    done();
}

/* 16F0 */
static void effect(void)
{
    push16(cpu.es);
    push16(cpu.ax);
    cpu.ax = SEG_SOUND;
    cpu.es = cpu.ax;
    cpu.ax = pop16();
    wb(cpu.es, EFFECT, cpu.al);
    cpu.es = pop16();
    work += 7;
}

void native_sound_effect(void) { work = 0; effect(); done(); }

/* push ax; mov al, n; call 16F0; pop ax */
static void effect_n(uint8_t n)
{
    work = 0;
    push16(cpu.ax);
    cpu.al = n;
    push16(0x3575);
    effect();
    pop16();
    cpu.ax = pop16();
    work += 5;
    done();
}

void native_effect_5(void) { effect_n(5); }
void native_effect_9(void) { effect_n(9); }
void native_effect_4(void) { effect_n(4); }
