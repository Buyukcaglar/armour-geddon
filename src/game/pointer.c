/*
 * The mouse pointer of the menus and the cockpit (original: 1000:123E..12F8, run
 * time 0800:..). 0800:11FE, which reads the mouse once a frame, stays recompiled
 * (the EGA/VGA switch probes it); these are the routines it and the screens call.
 *
 * The pointer is at [0B90], [0B92], within 0..130h (0..136h when [01CA] is 2) and
 * 0..BBh. It moves one pixel per step, so a move of n steps stops at the edge.
 *
 *   123E move_x        CX steps right (negative: left)
 *   1252 move_y        CX steps down (negative: up)
 *   1266 / 127E        one step right / left
 *   128A / 1297        one step down / up
 *   12A3 hide_flip_twice  twice: hide the pointer (0752), then show the next page (0784);
 *                      it calls 12A6 and runs on into it
 *   3D09 / 3D15        the cockpit's stick steering off / on: [3C02] 0 / FFFFh and the
 *                      pointer-hidden byte [3C04] 0 / 1; 3D15 first runs 12A3
 *   12AC hit_region    the click region under the pointer: the screen's table at
 *                      [0B98] of (y, x, height, width) words, ended by FFFFh; CF set
 *                      and BX = the region's number if one is hit (ZF set for 0)
 *
 * 12E6 (the three button flags to 0) has no callers and stays recompiled.
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

#define WIDE_SCREEN     0x01CA          /* 2: the pointer goes to 136h */
#define POINTER_X       0x0B90
#define POINTER_Y       0x0B92
#define REGIONS         0x0B98          /* the current screen's click regions */
#define MAX_Y           0xBB

static uint64_t work;

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }

/* 1266 */
static void step_right(void)
{
    cpu.ax = 0x136;
    f_sub16(ds_w(WIDE_SCREEN), 2);
    if (!cpu.zf) cpu.ax = 0x130;
    f_sub16(ds_w(POINTER_X), cpu.ax);
    work += 5;
    if (!cpu.zf) { ww(cpu.ds, POINTER_X, f_inc16(ds_w(POINTER_X))); work += 1; }
    work += 1;
}

/* 127E, 128A, 1297: a step towards limit, unless there already */
static void step(uint16_t var, uint16_t limit, int up)
{
    f_sub16(ds_w(var), limit);
    work += 3;
    if (!cpu.zf) ww(cpu.ds, var, up ? f_inc16(ds_w(var)) : f_dec16(ds_w(var)));
}

static void step_left(void) { step(POINTER_X, 0, 0); }
static void step_down(void) { step(POINTER_Y, MAX_Y, 1); }
static void step_up(void) { step(POINTER_Y, 0, 0); }

/* 123E and 1252: CX steps, each "call step; loop", from 0800:<ret> */
static void move(void (*forward)(void), void (*back)(void), uint16_t ret_fwd, uint16_t ret_back)
{
    cpu.cx = f_or16(cpu.cx, cpu.cx);
    work += 2;
    if (cpu.zf) { work += 1; return; }
    work += 1;
    void (*fn)(void) = forward;
    uint16_t ret = ret_fwd;
    if (cpu.sf) {
        cpu.cx = f_neg16(cpu.cx);
        fn = back;
        ret = ret_back;
        work += 1;
    }
    do {
        push16(ret);
        fn();
        pop16();
        work += 2;
    } while (--cpu.cx);
    work += 1;
}

/* 12AC */
static void hit_region(void)
{
    cpu.si = ds_w(REGIONS);
    cpu.bx = f_xor16(cpu.bx, cpu.bx);
    work += 2;
    for (;;) {
        cpu.ax = ds_w(cpu.si);
        f_sub16(cpu.ax, 0xFFFF);
        work += 3;
        if (cpu.zf) { cpu.cf = 0; work += 2; return; }
        f_sub16(ds_w(POINTER_Y), cpu.ax);
        work += 2;
        if (!cpu.cf) {
            cpu.ax = f_add16(cpu.ax, ds_w((uint16_t)(cpu.si + 4)));
            f_sub16(ds_w(POINTER_Y), cpu.ax);
            work += 3;
            if (cpu.cf) {
                cpu.ax = ds_w((uint16_t)(cpu.si + 2));
                f_sub16(ds_w(POINTER_X), cpu.ax);
                work += 3;
                if (!cpu.cf) {
                    cpu.ax = f_add16(cpu.ax, ds_w((uint16_t)(cpu.si + 6)));
                    f_sub16(ds_w(POINTER_X), cpu.ax);
                    work += 3;
                    if (cpu.cf) {
                        cpu.bx = f_or16(cpu.bx, cpu.bx);
                        cpu.cf = 1;
                        work += 3;
                        return;
                    }
                }
            }
        }
        cpu.si = f_add16(cpu.si, 8);
        cpu.bx = f_inc16(cpu.bx);
        work += 3;
    }
}

static void done(void) { charge(work); ret_near(); }

/* 12A6: call 0752; jmp 0784 */
static void hide_and_flip(uint16_t ret_ip)
{
    push16(ret_ip);
    cpu.ip = 0x0752;
    rt_call(RET_NEAR);
    charge(2);
    cpu.ip = 0x0784;
    rt_call(RET_NEAR);
}

/* 3D09 */
void native_steering_off(void)
{
    ww(cpu.ds, 0x3C02, 0);
    wb(cpu.ds, 0x3C04, 0);
    charge(3);
    ret_near();
}

void native_hide_flip_twice(void);

/* 3D15 */
void native_steering_on(void)
{
    push16(0x3D18);
    cpu.ip = 0x12A3;
    charge(1);
    rt_call(RET_NEAR);
    ww(cpu.ds, 0x3C02, 0xFFFF);
    wb(cpu.ds, 0x3C04, 1);
    charge(3);
    ret_near();
}

void native_hide_flip_twice(void)
{
    push16(0x12A6);
    charge(1);
    hide_and_flip(0x12A9);
    hide_and_flip(0x12A9);
}

void native_move_x(void) { work = 0; move(step_right, step_left, 0x1247, 0x124F); done(); }
void native_move_y(void) { work = 0; move(step_down, step_up, 0x125B, 0x1263); done(); }
void native_step_right(void) { work = 0; step_right(); done(); }
void native_step_left(void) { work = 0; step_left(); work += 1; done(); }
void native_step_down(void) { work = 0; step_down(); work += 1; done(); }
void native_step_up(void) { work = 0; step_up(); work += 1; done(); }
void native_hit_region(void) { work = 0; hit_region(); done(); }

