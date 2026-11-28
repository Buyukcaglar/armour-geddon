/*
 * Text in the 8x8 font (original: 1000:344A..3540) and the small font (454A..4678;
 * run time 0800:..). Both print a string at DS:SI, ended by 0, with the same kind of
 * control bytes.
 *
 * The 8x8 font (0800:067E, driver.c) at [3B98] (x) and [3B96] (y):
 *   00            end
 *   01..1A        move x right by that many pixels
 *   1B            new line: y + 8, x back to the left margin [3B94]
 *   1C n w        the word w in n digits (1..5), leading zeros as spaces
 *   1D x y        left margin and x to x, y to y
 *   1E w          the word w, without leading zeros
 *   1F, 80..FF c  colours (as 1F below) into [3B9A] and [3B9B]
 * A digit is found by adding -10000, -1000, -100 and -10 until there is no carry.
 * The step for tens sets only CL, so it relies on CH being FFh from the step before.
 *
 *   344A big_text       the whole string (CALL 3452, the loop, until AL is 0)
 *
 * The small font (0800:06A5, driver.c) at [3C54] (x) and [3C5A] (y). Bytes below 20h (compared signed, so 80h..FFh too)
 * are controls:
 *   00            end
 *   01..1A, 80..  move x by that many pixels (signed)
 *   1B            new line: y + 6, x back to the left margin [3C56]
 *   1C n w        the word w as an n-digit number, leading zeros as spaces
 *   1D x y        left margin and x to x, y to y
 *   1E n w        as 1C, signed: a minus sign before the first digit
 *   1F c          colours: c's bits 7, 5, 3, 1 into [3C60], bits 6, 4, 2, 0 into [3C61]
 * A number has at most five digits; the last is always printed.
 *
 *   454A small_text     the whole string (CALL 4552 until AL is 0)
 *   4552 small_string   the same, the loop itself (one caller enters here)
 *   4653 colour_byte    reads the 1F argument at SI: CH and AH as above
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* DS */
#define DIGITS          0x22E4          /* digits of the number being printed */
#define X               0x3C54
#define MARGIN          0x3C56
#define Y               0x3C5A
#define NEGATIVE        0x3C5C          /* < 0: a minus sign is due */
#define DIGIT_SEEN      0x3C5E          /* FFFFh after the first digit printed */
#define COLOUR_A        0x3C60          /* u8 */
#define COLOUR_B        0x3C61          /* u8 */
#define DIGIT           0x3C62

#define BIG_NUMBER_PAD  0x3B92          /* 1: leading zeros as spaces */
#define BIG_MARGIN      0x3B94
#define BIG_Y           0x3B96
#define BIG_X           0x3B98
#define BIG_COLOUR_A    0x3B9A          /* u8 */
#define BIG_COLOUR_B    0x3B9B          /* u8 */

#define CHAR8           0x067E
#define CHAR4           0x06A5

static uint64_t work;

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void ds_set(uint16_t off, uint16_t v) { ww(cpu.ds, off, v); }

static void lodsb(void) { cpu.al = rb(cpu.ds, cpu.si); cpu.si = (uint16_t)(cpu.si + (cpu.df ? -1 : 1)); }
static void lodsw(void) { cpu.ax = rw(cpu.ds, cpu.si); cpu.si = (uint16_t)(cpu.si + (cpu.df ? -2 : 2)); }

/* call 06A5 from 0800:<ret_ip>: the character AL */
static void char4(uint16_t ret_ip)
{
    push16(ret_ip);
    cpu.ip = CHAR4;
    rt_call(RET_NEAR);
    work += 1;
}

static void colour_byte(void);

/* call 067E from 0800:353D with BX, CX, DX kept: the character AL */
static void char8(void)
{
    push16(cpu.bx);
    push16(cpu.cx);
    push16(cpu.dx);
    push16(0x353D);
    cpu.ip = CHAR8;
    rt_call(RET_NEAR);
    cpu.dx = pop16();
    cpu.cx = pop16();
    cpu.bx = pop16();
    work += 7;
}

/* 3533: the digit AL, counted in BL */
static void big_digit(void)
{
    cpu.bl = f_inc8(cpu.bl);
    cpu.al = f_add8(cpu.al, '0');
    work += 2;
    char8();
}

/* 3511: the digit of DX for the place -CX */
static void big_place(void)
{
    cpu.al = f_xor8(cpu.al, cpu.al);
    work += 1;
    do {
        cpu.dx = f_add16(cpu.dx, cpu.cx);
        cpu.al = f_inc8(cpu.al);
        work += 3;
    } while (cpu.cf);
    cpu.dx = f_sub16(cpu.dx, cpu.cx);
    cpu.al = f_dec8(cpu.al);
    work += 3;
    if (!cpu.zf) { big_digit(); return; }
    f_sub16(ds_w(BIG_NUMBER_PAD), 1);
    work += 2;
    if (!cpu.zf) {
        cpu.bl = f_or8(cpu.bl, cpu.bl);
        work += 2;
        if (cpu.zf) { work += 1; return; }      /* a leading zero: nothing */
    }
    cpu.al = ' ';
    cpu.bl = f_or8(cpu.bl, cpu.bl);
    work += 3;
    if (cpu.zf) { char8(); return; }    /* padding */
    cpu.al = f_xor8(cpu.al, cpu.al);
    work += 1;
    big_digit();
}

/* 34F2, 34FA, 3500, 3506, 350B: DX from the place `first` (0: ten thousands) down */
static void big_number(int first)
{
    static const uint16_t rets[4] = {0x34FA, 0x3500, 0x3506, 0x350B};
    if (first == 0) { cpu.bl = f_xor8(cpu.bl, cpu.bl); work += 1; }
    for (int place = first; place < 4; place++) {
        switch (place) {
        case 0: cpu.cx = 0xD8F0; break; /* -10000 */
        case 1: cpu.cx = 0xFC18; break; /* -1000 */
        case 2: cpu.cx = 0xFF9C; break; /* -100 */
        case 3: cpu.cl = 0xF6; break;   /* -10 with CH = FFh */
        }
        push16(rets[place]);
        big_place();
        pop16();
        work += 2;
    }
    cpu.al = cpu.dl;                    /* the ones, always */
    push16(0x3510);
    big_digit();
    pop16();
    work += 3;
}

/* 3452 */
static void big_string(void)
{
    for (;;) {
        lodsb();
        cpu.al = f_or8(cpu.al, cpu.al);
        work += 3;
        if (cpu.zf) return;
        f_sub8(cpu.al, 0x20);
        work += 2;
        if (cpu.sf == cpu.of) {
            push16(0x345F);
            cpu.ip = CHAR8;
            rt_call(RET_NEAR);
            work += 2;
            continue;
        }
        f_sub8(cpu.al, 0x1B);
        work += 2;
        if (cpu.cf) {                   /* move x */
            cpu.ax = (uint16_t)(int16_t)(int8_t)cpu.al;
            ds_set(BIG_X, f_add16(ds_w(BIG_X), cpu.ax));
            work += 3;
            continue;
        }
        work += 1;
        if (cpu.zf) {                   /* new line */
            cpu.ax = ds_w(BIG_MARGIN);
            ds_set(BIG_X, cpu.ax);
            ds_set(BIG_Y, f_add16(ds_w(BIG_Y), 8));
            work += 4;
            continue;
        }
        f_sub8(cpu.al, 0x1D);
        work += 2;
        if (cpu.zf) {                   /* position */
            lodsb();
            cpu.ah = f_xor8(cpu.ah, cpu.ah);
            ds_set(BIG_X, cpu.ax);
            ds_set(BIG_MARGIN, cpu.ax);
            lodsb();
            ds_set(BIG_Y, cpu.ax);
            work += 7;
            continue;
        }
        f_sub8(cpu.al, 0x1E);
        work += 2;
        if (cpu.zf) {                   /* number, no padding */
            lodsw();
            cpu.dx = cpu.ax;
            push16(cpu.si);
            ds_set(BIG_NUMBER_PAD, 0);
            push16(0x349F);
            work += 6;
            big_number(0);
            pop16();
            cpu.si = pop16();
            continue;
        }
        f_sub8(cpu.al, 0x1C);
        work += 2;
        if (cpu.zf) {                   /* number in n digits */
            ds_set(BIG_NUMBER_PAD, 1);
            lodsb();
            cpu.bh = cpu.al;
            lodsw();
            cpu.dx = cpu.ax;
            push16(cpu.si);
            cpu.bl = f_xor8(cpu.bl, cpu.bl);
            work += 7;
            static const uint16_t rets[5] = {0x34CC, 0x34D1, 0x34D6, 0x34DB, 0x34E0};
            int first = 0;
            for (int n = 1; n <= 4; n++) {      /* cmp bh, n; je */
                f_sub8(cpu.bh, (uint8_t)n);
                work += 2;
                if (cpu.zf) { first = 5 - n; break; }
            }
            push16(rets[first]);
            if (first == 4) { cpu.al = cpu.dl; push16(0x3510); big_digit(); pop16(); work += 2; }
            else big_number(first);
            pop16();
            cpu.si = pop16();
            work += 3;
            continue;
        }
        push16(0x34E7);                 /* colours */
        colour_byte();
        pop16();
        wb(cpu.ds, BIG_COLOUR_B, cpu.ah);
        wb(cpu.ds, BIG_COLOUR_A, cpu.ch);
        work += 4;
    }
}

/* 4653 */
static void colour_byte(void)
{
    lodsb();
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    cpu.ch = f_xor8(cpu.ch, cpu.ch);
    for (int i = 0; i < 4; i++) {
        cpu.al = f_shl8(cpu.al, 1);
        cpu.ch = f_rcl8(cpu.ch, 1);
        cpu.al = f_shl8(cpu.al, 1);
        cpu.ah = f_rcl8(cpu.ah, 1);
    }
    work += 20;
}

/* 462A..4652 with SI and DX pushed and [3C62] set: the digit, after a minus sign
 * if one is due; then AX = the remainder, DX = 0 */
static void digit_tail(int print_space)
{
    if (!print_space) {
        f_sub16(ds_w(NEGATIVE), 0);
        work += 2;
        if (cpu.sf) {
            cpu.al = '-';
            ds_set(X, f_dec16(ds_w(X)));
            char4(0x463A);
            ds_set(NEGATIVE, 0);
            work += 3;
        }
        cpu.ax = ds_w(DIGIT);
        cpu.al = f_add8(cpu.al, '0');
        ds_set(DIGIT_SEEN, 0xFFFF);
        work += 3;
    }
    char4(0x464E);
    cpu.ax = pop16();
    cpu.dx = f_xor16(cpu.dx, cpu.dx);
    cpu.si = pop16();
    work += 3;
}

/* 4618: the digit AL (a space for a leading zero) */
static void digit(void)
{
    push16(cpu.si);
    push16(cpu.dx);
    ds_set(DIGIT, cpu.ax);
    cpu.al = f_or8(cpu.al, cpu.al);
    work += 5;
    int space = 0;
    if (cpu.zf) {
        cpu.al = ' ';
        f_sub16(ds_w(DIGIT_SEEN), 0);
        work += 3;
        space = cpu.zf;
    }
    digit_tail(space);
}

/* 45C1: the number AX, [22E4] digits */
static void number(void)
{
    static const struct { uint16_t digits, divisor, ret; } places[4] = {
        {5, 10000, 0x45D2}, {4, 1000, 0x45E1}, {3, 100, 0x45F0}, {2, 10, 0x45FF},
    };
    cpu.dx = f_xor16(cpu.dx, cpu.dx);
    work += 1;
    for (int i = 0; i < 4; i++) {
        f_sub16(ds_w(DIGITS), places[i].digits);
        work += 2;
        if (cpu.sf != cpu.of) continue;
        cpu.cx = places[i].divisor;
        f_div16(cpu.cx);
        push16(places[i].ret);
        digit();
        pop16();
        work += 3;
    }
    /* the last digit: its RET goes back to the loop at 4552 */
    cpu.bx = 0x4552;
    push16(cpu.bx);
    push16(cpu.si);
    push16(cpu.dx);
    ds_set(DIGIT, cpu.ax);
    work += 6;
    digit_tail(0);
    pop16();
}

/* 4552 */
static void string(void)
{
    for (;;) {
        lodsb();
        cpu.al = f_or8(cpu.al, cpu.al);
        work += 3;
        if (cpu.zf) return;
        f_sub8(cpu.al, 0x20);
        work += 2;
        if (cpu.sf == cpu.of) { char4(0x455F); work += 1; continue; }
        f_sub8(cpu.al, 0x1B);
        work += 2;
        if (cpu.sf != cpu.of) {         /* move x */
            cpu.ax = (uint16_t)(int16_t)(int8_t)cpu.al;
            ds_set(X, f_add16(ds_w(X), cpu.ax));
            work += 3;
            continue;
        }
        work += 1;
        if (cpu.zf) {                   /* new line */
            ds_set(Y, f_add16(ds_w(Y), 6));
            cpu.ax = ds_w(MARGIN);
            ds_set(X, cpu.ax);
            work += 4;
            continue;
        }
        f_sub8(cpu.al, 0x1D);
        work += 2;
        if (cpu.zf) {                   /* position */
            lodsb();
            cpu.ah = f_xor8(cpu.ah, cpu.ah);
            ds_set(MARGIN, cpu.ax);
            ds_set(X, cpu.ax);
            lodsb();
            ds_set(Y, cpu.ax);
            work += 7;
            continue;
        }
        f_sub8(cpu.al, 0x1C);
        work += 2;
        if (cpu.zf) {                   /* number */
            lodsb();
            cpu.ah = f_xor8(cpu.ah, cpu.ah);
            ds_set(DIGITS, cpu.ax);
            lodsw();
            ds_set(NEGATIVE, 0);
            ds_set(DIGIT_SEEN, 0);
            work += 7;
            number();
            continue;
        }
        f_sub8(cpu.al, 0x1E);
        work += 2;
        if (cpu.zf) {                   /* signed number */
            lodsb();
            cpu.ah = f_xor8(cpu.ah, cpu.ah);
            ds_set(DIGITS, cpu.ax);
            lodsw();
            ds_set(DIGIT_SEEN, 0);
            ds_set(NEGATIVE, cpu.ax);
            cpu.ax = f_or16(cpu.ax, cpu.ax);
            work += 8;
            if (cpu.sf) { cpu.ax = f_neg16(cpu.ax); work += 1; }
            number();
            continue;
        }
        push16(0x460D);                 /* colours */
        colour_byte();
        pop16();
        wb(cpu.ds, COLOUR_B, cpu.ah);
        wb(cpu.ds, COLOUR_A, cpu.ch);
        work += 4;
    }
}

static void done(void) { charge(work + 1); ret_near(); }

void native_small_string(void) { work = 0; string(); done(); }

/* 344A */
void native_big_text(void)
{
    work = 0;
    push16(0x344D);
    big_string();
    pop16();
    cpu.al = f_or8(cpu.al, cpu.al);
    work += 3;
    done();
}
void native_colour_byte(void) { work = 0; colour_byte(); done(); }

/* 454A */
void native_small_text(void)
{
    work = 0;
    push16(0x454D);
    string();
    pop16();
    cpu.al = f_or8(cpu.al, cpu.al);
    work += 3;
    done();
}
