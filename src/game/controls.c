/*
 * Reading the vehicle controls (original: 1000:3DD6, run time 0800:3DD6).
 *
 * Called once per frame from the vehicle loop (0800:3CF8). It turns the key table,
 * the joystick buttons and the mouse into the values the vehicle's physics read:
 *   - the throttle request DS:22E8 (and its copy B0BA), from = and - (Shift: the
 *     vehicle's limits);
 *   - the turn request B0B4, from , and .;
 *   - the stick B0B6/B0B8 (centre A0h/64h, range 0..130h / 0..B8h) when the vehicle
 *     steers by stick (DS:3C02 negative); otherwise the same input moves the
 *     cockpit's mouse pointer B90/B92;
 *   - the fire request 3C06, set once per press of the fire button (3BAA bit 1).
 * Which input moves the stick depends on the control mode DS:3728 chosen on the main
 * menu: 0 keyboard, 1 joystick, 2 nothing, 3 mouse (a jump table at 0800:3E64).
 *
 * Two helpers set the mode from the main menu's control setting [372A]; other
 * settings leave it alone:
 *   44E1 controls_menu   setting 4 or 5: mouse ([3728] = 3)
 *   44F6 controls_play   setting 4: joystick (1), 5: keyboard (0)
 *
 * Keys for the cockpit's commands:
 *   B252 held_key        BX = the last key pressed [0126]; [0126] = 0 if that key
 *                        is no longer down. Returns with the flags of OR BL,BL
 *                        (ZF: no key), BX unchanged.
 *
 * The C leaves registers and flags as the original's last instructions do, so the
 * recompiled caller and AG_VERIFY=read_controls see no difference.
 */
#include "native.h"

/* The key table: one byte per scan code, nonzero while the key is down (0800:01FF) */
#define KEYS            0x0B9D
#define KEY(scan)       rb(SEG_DATA, (uint16_t)(KEYS + (scan)))
#define SC_MINUS        0x0C
#define SC_EQUALS       0x0D
#define SC_LSHIFT       0x2A
#define SC_COMMA        0x33
#define SC_PERIOD       0x34
#define SC_RSHIFT       0x36
#define SC_UP           0x5C            /* the E0 arrow keys, moved up by the ISR */
#define SC_DOWN         0x5D
#define SC_LEFT         0x5E
#define SC_RIGHT        0x5F

#define LAST_KEY        0x0126          /* the scan code the ISR saw last */

/* Game state (DS) */
#define JOY_BUTTONS     0x0B9A          /* u8: joystick directions, 8 up, 4 down, 2 left, 1 right */
#define POINTER_X       0x0B90          /* the cockpit's mouse pointer */
#define POINTER_Y       0x0B92
#define THROTTLE_REQ    0x22E8          /* throttle change this frame */
#define CONTROL_MODE    0x3728          /* 0 keyboard, 1 joystick, 2 none, 3 mouse */
#define CONTROL_SETTING 0x372A          /* the main menu's choice */
#define FIRE_BUTTONS    0x3BAA          /* bit 1: fire */
#define STEERING        0x3C02          /* negative: the input moves the stick, else the pointer */
#define FIRE            0x3C06          /* u8: FFh in the frame the fire button went down */
#define FIRE_HELD       0x3C07          /* u8: FFh while it stays down */
#define POINTER_MIN_Y   0x3C08
#define POINTER_MAX_X   0x3C0A
#define VEHICLE         0x3D4C          /* the vehicle record driven, negative if none */
#define V_LIMIT_A       0xBC            /* vehicle record: throttle limits */
#define V_LIMIT_B       0xD8
#define TURN_REQ        0xB0B4
#define STICK_X         0xB0B6
#define STICK_Y         0xB0B8
#define THROTTLE_COPY   0xB0BA

#define STICK_CENTRE_X  0xA0
#define STICK_CENTRE_Y  0x64
#define STICK_MAX_X     0x130
#define STICK_MAX_Y     0xB8
#define POINTER_MAX_Y   0xBB

static uint64_t work;                   /* instructions the original executes */

static int16_t ds_s16(uint16_t off) { return (int16_t)rw(SEG_DATA, off); }

/* 3F31: the throttle copy and the fire request. Leaves DI = the throttle request. */
static void fire_and_throttle(void)
{
    cpu.di = rw(SEG_DATA, THROTTLE_REQ);
    ww(SEG_DATA, THROTTLE_COPY, cpu.di);
    if (rb(SEG_DATA, FIRE_BUTTONS) & 2) {
        if (!rb(SEG_DATA, FIRE_HELD)) {
            wb(SEG_DATA, FIRE, 0xFF);
            wb(SEG_DATA, FIRE_HELD, 0xFF);
            work += 2;
        }
        work += 6;
    } else {
        wb(SEG_DATA, FIRE, 0);
        wb(SEG_DATA, FIRE_HELD, 0);
        work += 6;
    }
}

/* 3F9D: moves the pointer by AX, BX, kept within 0..[3C0A] and [3C08]..BBh */
static void move_pointer(void)
{
    uint16_t x = f_add16(cpu.ax, rw(SEG_DATA, POINTER_X));
    if ((int16_t)x < 0) x = 0;
    else {
        uint16_t max = rw(SEG_DATA, POINTER_MAX_X);
        f_sub16(x, max);
        if ((int16_t)x > (int16_t)max) x = max;
    }
    cpu.ax = x;
    ww(SEG_DATA, POINTER_X, x);

    uint16_t y = f_add16(cpu.bx, rw(SEG_DATA, POINTER_Y));
    uint16_t min = rw(SEG_DATA, POINTER_MIN_Y);
    f_sub16(y, min);                    /* the flags the original returns with */
    if ((int16_t)y < (int16_t)min) y = min;
    else {
        f_sub16(y, POINTER_MAX_Y);
        if (y > POINTER_MAX_Y) y = POINTER_MAX_Y;     /* unsigned, as the original's JBE */
    }
    cpu.bx = y;
    ww(SEG_DATA, POINTER_Y, y);
    work += 12;
}

/* One stick axis: value + delta, kept within 0..max (the flags of the last test stay) */
static uint16_t stick_axis(uint16_t delta, uint16_t off, uint16_t max)
{
    uint16_t v = f_add16(delta, rw(SEG_DATA, off));
    if ((int16_t)v < 0) v = f_xor16(v, v);
    else {
        f_sub16(v, max);
        if ((int16_t)v > (int16_t)max) v = max;
    }
    ww(SEG_DATA, off, v);
    return v;
}

/* 3F5E: the end shared by the keyboard and the joystick. AX/BX are the pointer's
 * steps, CX/DX the stick's. */
static void apply_directions(void)
{
    fire_and_throttle();
    cpu.bp = f_or16(cpu.ax, cpu.bx);
    work += 4;
    if (!cpu.bp) return;                /* nothing pressed */
    if (ds_s16(STEERING) >= 0) {
        move_pointer();
        return;
    }
    cpu.cx = stick_axis(cpu.cx, STICK_X, STICK_MAX_X);
    cpu.dx = stick_axis(cpu.dx, STICK_Y, STICK_MAX_Y);
    work += 10;
}

/* Four directions as the keyboard and the joystick give them: up/left step -4
 * (stick -10), down/right +4 (stick +10); both of a pair: 0 for the pointer. */
static void directions(int up, int down, int left, int right)
{
    if (up) { cpu.bx = 0xFFFC; cpu.dx = 0xFFF6; }
    if (down) { cpu.bx += 4; cpu.dx = 10; }
    if (left) { cpu.ax = 0xFFFC; cpu.cx = 0xFFF6; }
    if (right) { cpu.ax += 4; cpu.cx = 10; }
    if (!cpu.ax) ww(SEG_DATA, STICK_X, STICK_CENTRE_X);     /* let go: the stick centres */
    if (!cpu.bx) ww(SEG_DATA, STICK_Y, STICK_CENTRE_Y);
    work += 16;
    apply_directions();
}

void native_read_controls(void)
{
    work = 0;

    /* = and -: the throttle request. With Shift, the vehicle's limits at once. */
    ww(SEG_DATA, THROTTLE_REQ, 0);
    int shift = KEY(SC_LSHIFT) || KEY(SC_RSHIFT);
    if (shift) {
        cpu.di = rw(SEG_DATA, VEHICLE);
        if ((int16_t)cpu.di >= 0) {
            if (KEY(SC_MINUS)) {
                int16_t limit = (int16_t)rw(SEG_DATA, (uint16_t)(cpu.di + V_LIMIT_A));
                if (limit <= 0) limit = (int16_t)rw(SEG_DATA, (uint16_t)(cpu.di + V_LIMIT_B));
                ww(SEG_DATA, THROTTLE_REQ, (uint16_t)-limit);
                work += 6;
            }
            if (KEY(SC_EQUALS)) {
                int16_t limit = (int16_t)-rw(SEG_DATA, (uint16_t)(cpu.di + V_LIMIT_A));
                if (limit <= 0) limit = (int16_t)rw(SEG_DATA, (uint16_t)(cpu.di + V_LIMIT_B));
                ww(SEG_DATA, THROTTLE_REQ, (uint16_t)limit);
                work += 7;
            }
            work += 4;
        }
        work += 3;
    } else {
        if (KEY(SC_MINUS)) ww(SEG_DATA, THROTTLE_REQ, 0xFFFC);
        if (KEY(SC_EQUALS)) ww(SEG_DATA, THROTTLE_REQ, (uint16_t)(rw(SEG_DATA, THROTTLE_REQ) + 4));
        work += 4;
    }

    /* , and .: the turn request */
    uint16_t turn = 0;
    if (KEY(SC_PERIOD)) turn = 0xFFF8;
    if (KEY(SC_COMMA)) turn = 8;
    ww(SEG_DATA, TURN_REQ, turn);

    cpu.ax = cpu.bx = cpu.cx = cpu.dx = 0;
    cpu.si = f_shl16(rw(SEG_DATA, CONTROL_MODE), 1);
    work += 15;

    switch (cpu.si) {
    case 0:                             /* 3E6C: the arrow keys */
        directions(KEY(SC_UP), KEY(SC_DOWN), KEY(SC_LEFT), KEY(SC_RIGHT));
        break;
    case 2: {                           /* 3EBA: the joystick */
        uint8_t joy = rb(SEG_DATA, JOY_BUTTONS);
        directions(joy & 8, joy & 4, joy & 2, joy & 1);
        break;
    }
    case 4:                             /* C353: a bare RET */
        work += 1;
        break;
    case 6:                             /* 3F04: the mouse moves the stick, or the pointer */
        cpu.ax = rw(SEG_DATA, POINTER_X);
        cpu.bx = rw(SEG_DATA, POINTER_Y);
        if (ds_s16(STEERING) < 0) {
            ww(SEG_DATA, STICK_X, cpu.ax);
            ww(SEG_DATA, STICK_Y, cpu.bx);
        }
        fire_and_throttle();
        cpu.ax = cpu.bx = 0;
        f_sub16(rw(SEG_DATA, STEERING), 0);
        work += 12;
        if (ds_s16(STEERING) >= 0) move_pointer();
        break;
    default:
        fprintf(stderr, "read_controls: control mode %u\n", rw(SEG_DATA, CONTROL_MODE));
        abort();
    }
    charge(work);
    ret_near();
}

/* 44E1 and 44F6: compare [372A] with 4, then 5 */
static int control_setting(void)
{
    f_sub16(rw(cpu.ds, CONTROL_SETTING), 4);
    if (cpu.zf) return 4;
    f_sub16(rw(cpu.ds, CONTROL_SETTING), 5);
    return cpu.zf ? 5 : 0;
}

void native_controls_menu(void)
{
    int n = control_setting();
    if (n) ww(cpu.ds, CONTROL_MODE, 3);
    charge(n == 4 ? 4 : n == 5 ? 5 : 5);
    ret_near();
}

void native_controls_play(void)
{
    int n = control_setting();
    if (n == 4) ww(cpu.ds, CONTROL_MODE, 1);
    else if (n == 5) ww(cpu.ds, CONTROL_MODE, 0);
    charge(n == 4 ? 4 : 5);
    ret_near();
}

/* B252 */
void native_held_key(void)
{
    cpu.bx = rw(cpu.ds, LAST_KEY);
    f_sub8(rb(cpu.ds, (uint16_t)(cpu.bx + KEYS)), 1);
    if (!cpu.zf) { ww(cpu.ds, LAST_KEY, 0); charge(1); }
    f_or8(cpu.bl, cpu.bl);
    charge(5);
    ret_near();
}
