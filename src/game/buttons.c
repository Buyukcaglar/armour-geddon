/*
 * The fire buttons (original: 1000:1156..11DF, run time 0800:..).
 *
 * Three button flags, each a word that is 1 while the button is down: [0B8A] the
 * left (fire), [0B8C] the right, [0B8E] the middle. read_buttons sets them from the
 * joystick's buttons ([0C1A] and [0C1B], when a joystick is in use, [0114]) and,
 * if neither is down, from the mouse (INT 33h function 5; [0B86] mouse present,
 * [0B88] its number of buttons). It returns the mouse's button state in AX, masked
 * to the buttons the mouse has.
 *
 *   1156 / 115D / 1164   set the left / right / middle flag
 *   116B poll_buttons    read_buttons if [0B84] is set
 *   1177 read_buttons
 *
 *   3B9E fresh_press     [22CC] = the buttons [3BAA] (cockpit, 3D24) on a new press, 0
 *                        while they stay down: [3BA6] is FFFFh between presses; when
 *                        all are let go it gets FFFFh, and [3BA8] (the repeat delay)
 *                        is 10h again
 *
 * 11E0, which waits until every button is let go, stays recompiled: it loops on
 * state that only interrupts change, and a native runs without them.
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

#define JOYSTICK_ON     0x0114          /* u8 */
#define POLL_BUTTONS    0x0B84
#define LEFT            0x0B8A
#define RIGHT           0x0B8C
#define MIDDLE          0x0B8E
#define MOUSE_PRESENT   0x0B86
#define MOUSE_BUTTONS   0x0B88
#define JOY_BUTTON_A    0x0C1A          /* u8: 1 while down */
#define JOY_BUTTON_B    0x0C1B
#define PRESSED         0x22CC
#define PRESS_LATCH     0x3BA6
#define REPEAT_DELAY    0x3BA8
#define COCKPIT_BUTTONS 0x3BAA

static uint64_t work;

static void set_flag(uint16_t flag) { ww(cpu.ds, flag, 1); work += 2; }

/* 1177 */
static void read_buttons(void)
{
    ww(cpu.ds, LEFT, 0);
    ww(cpu.ds, RIGHT, 0);
    ww(cpu.ds, MIDDLE, 0);
    f_sub8(rb(cpu.ds, JOYSTICK_ON), 0);
    work += 5;
    if (!cpu.zf) {
        f_sub8(rb(cpu.ds, JOY_BUTTON_A), 1);
        work += 2;
        if (cpu.zf) { push16(0x119A); set_flag(RIGHT); pop16(); work += 1; }
        f_sub8(rb(cpu.ds, JOY_BUTTON_B), 1);
        work += 2;
        if (cpu.zf) { push16(0x11A4); set_flag(LEFT); pop16(); work += 1; }
    }
    cpu.ax = f_or16(rw(cpu.ds, LEFT), rw(cpu.ds, RIGHT));
    work += 3;
    if (!cpu.zf) return;                /* a joystick button */
    f_sub16(rw(cpu.ds, MOUSE_PRESENT), 0);
    work += 2;
    if (cpu.zf) return;
    cpu.ax = 5;                         /* button status */
    cpu.bx = f_xor16(cpu.bx, cpu.bx);
    native_int(0x33);
    uint16_t ax = cpu.ax;
    push16(ax);
    static const uint16_t flags[3] = {LEFT, RIGHT, MIDDLE};
    for (int i = 0; i < 3; i++) {       /* shr ax,1; rcl word [flag],1 */
        cpu.ax = f_shr16(cpu.ax, 1);
        ww(cpu.ds, flags[i], f_rcl16(rw(cpu.ds, flags[i]), 1));
    }
    cpu.ax = pop16();
    cpu.cx = 3;
    f_sub16(rw(cpu.ds, MOUSE_BUTTONS), 2);
    if (!cpu.zf) cpu.cx = 7;
    cpu.ax = f_and16(cpu.ax, cpu.cx);
    work += 16;
}

static void done(void) { charge(work + 1); ret_near(); }

void native_set_left(void) { work = 0; set_flag(LEFT); done(); }
void native_set_right(void) { work = 0; set_flag(RIGHT); done(); }
void native_set_middle(void) { work = 0; set_flag(MIDDLE); done(); }

void native_read_buttons(void) { work = 0; read_buttons(); done(); }

/* 3B9E */
void native_fresh_press(void)
{
    work = 0;
    f_sub16(rw(cpu.ds, PRESS_LATCH), 0);
    work += 2;
    if (cpu.sf) {
        cpu.ax = rw(cpu.ds, COCKPIT_BUTTONS);
        cpu.ax = f_or16(cpu.ax, cpu.ax);
        work += 3;
        if (cpu.zf) { ww(cpu.ds, REPEAT_DELAY, 0x10); work += 1; }
    } else {
        f_sub16(rw(cpu.ds, COCKPIT_BUTTONS), 0);
        work += 2;
        if (cpu.zf) {
            ww(cpu.ds, PRESS_LATCH, 0xFFFF);
            ww(cpu.ds, REPEAT_DELAY, 0x10);
            work += 2;
        }
        cpu.ax = f_xor16(cpu.ax, cpu.ax);
        work += 1;
    }
    ww(cpu.ds, PRESSED, cpu.ax);
    charge(work + 2);
    ret_near();
}

/* 116B */
void native_poll_buttons(void)
{
    work = 0;
    f_sub16(rw(cpu.ds, POLL_BUTTONS), 0);
    work += 2;
    if (!cpu.zf) {
        push16(0x1176);                 /* call 1177 */
        read_buttons();
        pop16();
        work += 3;
    }
    done();
}
