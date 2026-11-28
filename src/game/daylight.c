/*
 * The colours of the time of day (original: 1000:5325..54CB, run time 0800:..).
 *
 * The hour of the clock (clock.c, DS:8C10 "HH") picks two colour sets, by day
 * [3E60] and by night [3E62], from the tables at DS:3D84 and 3DB6 (one per hour).
 * At dawn and dusk (hours 04, 05, 22, 23 and 00) the minute tens pick them instead,
 * from per-hour tables (3DE8.., 3E24..). The set in use, [3E64], is 24 words copied
 * to DS:3E66; +30h of it is the sky's index into the tables at DS:A23C (or A250
 * when [D068] is not 1), which gives [3D80]. In VGA the palette module (3465:0962,
 * 09E9, 0D0F; 1BAA:090D) is told as well. [D067] = 1 turns the sky part off.
 *
 *   5325 hour_colours     the hour's sets (and 4774 at 22:00, 4746 at 03:00), then 53DD
 *   5364 colours_now      VGA set-up, 5325, then on into 5383
 *   5383 minute_colours   dawn and dusk steps by the minute tens, then 53DD
 *   53DD apply_colours    if [3D64]: by night when the player's vehicle [3D4C] has
 *                         +18 = 0 and +94 set, the A2F7 set when +18 = 2, else by day
 *   543F install_colours  54A2, then the set in use to DS:3E66
 *   54A2 sky_index        [3D7E] and [3D80] from the set in use
 *   5469 sky_update       4714 when [3D80] changed
 *   5488 frame_colours    5469; and the flash byte [3BE5] flips when [3BE2] is set
 *
 * 53DD and 54A2 are only reached from inside this group.
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

#define HOUR            0x8C10          /* "HH" */
#define MINUTE_TENS     0x8C13          /* u8 */
#define VGA_MODE        0x196E          /* u8 */
#define DAY_SET         0x3E60
#define NIGHT_SET       0x3E62
#define SET_IN_USE      0x3E64
#define COLOURS         0x3E66
#define SKY_OFF         0xD067          /* u8 */
#define SKY_TABLE_B     0xD068          /* u8 */
#define SKY_BYTE        0x3D7E          /* u8 */
#define SKY_SHOWN       0x3D7F          /* u8 */
#define SKY             0x3D80
#define SKY_DONE        0x3D82
#define PALETTE_STEPS   0x3EE0
#define SEG_PALETTE     0x3465

static uint64_t work;

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void ds_set(uint16_t off, uint16_t v) { ww(cpu.ds, off, v); }
static int vga(void) { f_sub8(rb(cpu.ds, VGA_MODE), 0); work += 2; return !cpu.zf; }

static int near_call(uint16_t target, uint16_t ret_ip)
{
    push16(ret_ip);
    cpu.ip = target;
    charge(work + 1);
    work = 0;
    rt_call(RET_NEAR);
    return cpu.cs == SEG_MAIN && cpu.ip == ret_ip;
}

static int far_call(uint16_t seg, uint16_t off, uint16_t ret_ip)
{
    push16(SEG_MAIN);
    push16(ret_ip);
    cpu.cs = seg;
    cpu.ip = off;
    charge(work + 1);
    work = 0;
    rt_call(RET_FAR);
    return cpu.cs == SEG_MAIN && cpu.ip == ret_ip;
}

/* mov cx,[3EE0]; lcall 3465:0962 (from ret_a); lcall 3465:09E9 (to ret_b) */
static int palette_steps(uint16_t ret_a, uint16_t ret_b)
{
    cpu.cx = ds_w(PALETTE_STEPS);
    work += 1;
    return far_call(SEG_PALETTE, 0x0962, ret_a) && far_call(SEG_PALETTE, 0x09E9, ret_b);
}

/* 54A2 */
static void sky_index(void)
{
    f_sub8(rb(cpu.ds, SKY_OFF), 1);
    work += 2;
    if (cpu.zf) return;
    cpu.si = ds_w(SET_IN_USE);
    cpu.al = rb(cpu.ds, (uint16_t)(cpu.si + 0x30));
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    wb(cpu.ds, SKY_BYTE, cpu.al);
    cpu.si = 0xA23C;
    f_sub8(rb(cpu.ds, SKY_TABLE_B), 1);
    work += 6;
    if (!cpu.zf) { cpu.si = 0xA250; work += 1; }
    cpu.ax = f_shl16(cpu.ax, 1);
    cpu.si = f_add16(cpu.si, cpu.ax);
    cpu.ax = rw(cpu.ds, cpu.si);
    ds_set(SKY, cpu.ax);
    work += 4;
}

/* 543F; 0 if a callee did not return */
static int install_colours(void)
{
    push16(0x5442);
    sky_index();
    pop16();
    work += 1;
    if (vga() && !palette_steps(0x5452, 0x5457)) return 0;
    cpu.si = ds_w(SET_IN_USE);
    cpu.di = COLOURS;
    cpu.es = rw(SEG_MAIN, 0x12FC);
    cpu.cx = 0x18;
    str_movsw(REP, cpu.ds);
    work += 5;
    return 1;
}

/* 53DD */
static int apply_colours(void)
{
    f_sub16(ds_w(0x3D64), 0);
    work += 2;
    if (cpu.zf) return 1;
    ds_set(0x3D66, 0xFFFF);
    cpu.si = ds_w(0x3D4C);
    f_sub16(rw(cpu.ds, (uint16_t)(cpu.si + 0x18)), 0);
    work += 4;
    int night = 0;
    if (cpu.zf) {
        f_sub16(rw(cpu.ds, (uint16_t)(cpu.si + 0x94)), 0);
        work += 2;
        night = !cpu.zf;
    }
    if (night) {
        cpu.ax = ds_w(NIGHT_SET);
        ds_set(SET_IN_USE, cpu.ax);
        work += 2;
        if (vga() && !palette_steps(0x5412, 0x5417)) return 0;
        work += 1;
    } else {
        cpu.ax = ds_w(DAY_SET);
        ds_set(SET_IN_USE, cpu.ax);
        f_sub16(rw(cpu.ds, (uint16_t)(cpu.si + 0x18)), 2);
        work += 4;
        if (cpu.zf) {
            ds_set(0x3D66, 0);
            ds_set(SET_IN_USE, 0xA2F7);
            work += 2;
            if (vga() && !far_call(SEG_PALETTE, 0x0D0F, 0x543D)) return 0;
            work += 1;
        }
    }
    return install_colours();
}

/* 5325 */
static int hour_colours(void)
{
    cpu.ax = ds_w(HOUR);
    uint8_t t = cpu.ah; cpu.ah = cpu.al; cpu.al = t;
    f_sub16(cpu.ax, 0x3232);            /* "22" */
    work += 3;
    if (cpu.zf) {
        push16(cpu.ax);
        if (!near_call(0x4774, 0x5333)) return 0;
        cpu.ax = pop16();
        work += 2;
    } else {
        f_sub16(cpu.ax, 0x3033);        /* "03" */
        work += 1;
        if (cpu.zf) {
            push16(cpu.ax);
            if (!near_call(0x4746, 0x533F)) return 0;
            cpu.ax = pop16();
            work += 1;
        }
    }
    cpu.ax = f_sub16(cpu.ax, 0x3030);
    cpu.bx = cpu.ax;
    cpu.al = cpu.ah;
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    cpu.dx = 10;
    f_mul16(cpu.dx);
    cpu.bh = f_xor8(cpu.bh, cpu.bh);
    cpu.bx = f_add16(cpu.bx, cpu.ax);
    cpu.bx = f_shl16(cpu.bx, 1);
    ds_set(DAY_SET, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + 0x3D84)));
    ds_set(NIGHT_SET, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + 0x3DB6)));
    work += 14;
    return apply_colours();
}

/* 5383 */
static int minute_colours(void)
{
    static const struct { uint16_t hour, day, night; } steps[5] = {
        {0x3034, 0x3DE8, 0x3E24}, {0x3035, 0x3DF4, 0x3E30}, {0x3232, 0x3E00, 0x3E3C},
        {0x3233, 0x3E0C, 0x3E48}, {0x3030, 0x3E18, 0x3E54},
    };
    cpu.ax = ds_w(HOUR);
    uint8_t t = cpu.ah; cpu.ah = cpu.al; cpu.al = t;
    work += 2;
    int k;
    for (k = 0; k < 5; k++) {
        f_sub16(cpu.ax, steps[k].hour);
        work += 2;
        if (cpu.zf) break;
    }
    if (k == 5) return 1;
    cpu.di = steps[k].day;
    cpu.si = steps[k].night;
    cpu.bl = rb(cpu.ds, MINUTE_TENS);
    cpu.bl = f_sub8(cpu.bl, '0');
    cpu.bh = f_xor8(cpu.bh, cpu.bh);
    cpu.bx = f_shl16(cpu.bx, 1);
    ds_set(DAY_SET, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + cpu.di)));
    ds_set(NIGHT_SET, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + cpu.si)));
    work += 11;
    return apply_colours();
}

static void done(int returned) { charge(work + 1); if (returned) ret_near(); }

void native_hour_colours(void) { work = 0; done(hour_colours()); }
void native_minute_colours(void) { work = 0; done(minute_colours()); }
void native_install_colours(void) { work = 0; done(install_colours()); }

/* 5364 */
void native_colours_now(void)
{
    work = 0;
    if (vga()) {
        cpu.al = 1;
        if (!far_call(SEG_LOADER, 0x090D, 0x5372)) return;
        if (!palette_steps(0x537B, 0x5380)) return;
    }
    push16(0x5383);
    int ok = hour_colours();
    if (!ok) return;
    pop16();
    work += 1;
    done(minute_colours());
}

/* 5469 */
static int sky_update(void)
{
    f_sub8(rb(cpu.ds, SKY_OFF), 1);
    work += 2;
    if (cpu.zf) return 1;
    cpu.si = ds_w(SKY);
    f_sub16(cpu.si, ds_w(SKY_DONE));
    work += 2;
    if (cpu.zf) return 1;
    ds_set(SKY_DONE, cpu.si);
    work += 1;
    if (!near_call(0x4714, 0x5481)) return 0;
    cpu.al = rb(cpu.ds, SKY_BYTE);
    wb(cpu.ds, SKY_SHOWN, cpu.al);
    work += 2;
    return 1;
}

void native_sky_update(void) { work = 0; done(sky_update()); }

/* 5488 */
void native_frame_colours(void)
{
    work = 0;
    push16(0x548B);
    if (!sky_update()) return;
    pop16();
    f_sub16(ds_w(0x3BE2), 0);
    work += 3;
    if (!cpu.zf) {
        ds_set(0x3BE2, 0);
        wb(cpu.ds, 0x3BE5, (uint8_t)~rb(cpu.ds, 0x3BE5));
        wb(cpu.ds, 0x3BE6, 1);
        work += 3;
    }
    done(1);
}
