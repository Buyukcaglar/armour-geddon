/*
 * The mission clock (original: 1000:3FD1..404E, run time 0800:..).
 *
 * The clock is text, "DD HH:MM" in ASCII digits ending at DS:8C14 (minute units).
 * [3C0C] is set when a minute has gone by; 3FD1 then counts it:
 *   - minutes: units to '9', tens to '5', then the hour; 5383 shows the minutes
 *     (in VGA, 1BAA:090D with AL = 0 first, when the units wrap);
 *   - hours: units to '9', then tens, shown by 5325; "24" becomes "00" and a day
 *     goes by;
 *   - days: two digits up to "99", where they stay; then BE86 with [22F4] = 8E44h
 *     (the new day).
 * Each of 5383, 5325 and BE86 is reached by a jump, so it returns for 3FD1.
 *
 * AG_VERIFY=clock_tick compares it with the original.
 */
#include "native.h"

#define MINUTE_GONE     0x3C0C          /* u8 */
#define MINUTE_UNITS    0x8C14
#define VGA_MODE        0x196E          /* u8 */

static uint64_t work;

static uint8_t digit(void) { return rb(cpu.ds, cpu.si); }
static void set_digit(uint8_t v) { wb(cpu.ds, cpu.si, v); work += 1; }

/* inc byte [si]; cmp byte [si], limit: ZF if it reached it */
static int count(uint8_t limit)
{
    wb(cpu.ds, cpu.si, f_inc8(digit()));
    f_sub8(digit(), limit);
    work += 2;
    return cpu.zf;
}

/* a jump to a routine that returns for us */
static void jump(uint16_t target)
{
    charge(work + 1);
    cpu.ip = target;
    rt_call(RET_NEAR);
}

static void call(uint16_t target, uint16_t ret_ip)
{
    push16(ret_ip);
    cpu.ip = target;
    charge(work + 1);
    work = 0;
    rt_call(RET_NEAR);
}

static void done(void) { charge(work + 1); ret_near(); }

/* 3FD1 */
void native_clock_tick(void)
{
    work = 0;
    f_sub8(rb(cpu.ds, MINUTE_GONE), 0);
    work += 2;
    if (cpu.zf) { done(); return; }
    wb(cpu.ds, MINUTE_GONE, 0);
    cpu.si = MINUTE_UNITS;
    work += 2;
    if (!count(':')) { done(); return; }
    set_digit('0');
    cpu.si = f_dec16(cpu.si);
    f_sub8(rb(cpu.ds, VGA_MODE), 0);
    work += 3;
    if (!cpu.zf) {
        push16(cpu.si);
        cpu.al = f_xor8(cpu.al, cpu.al);
        push16(SEG_MAIN);
        push16(0x3FFC);
        cpu.cs = SEG_LOADER;
        cpu.ip = 0x090D;
        charge(work + 4);
        work = 0;
        rt_call(RET_FAR);
        cpu.si = pop16();
        work += 1;
    }
    if (!count('6')) { jump(0x5383); return; }      /* minute tens */
    set_digit('0');
    cpu.si = f_dec16(cpu.si);
    cpu.si = f_dec16(cpu.si);
    work += 2;
    if (count(':')) {                   /* hour units */
        set_digit('0');
        cpu.si = f_dec16(cpu.si);
        work += 1;
        wb(cpu.ds, cpu.si, f_inc8(digit()));   /* hour tens: no limit here */
        work += 1;
        jump(0x5325);
        return;
    }
    push16(cpu.si);
    call(0x5325, 0x4020);
    cpu.si = pop16();
    cpu.si = f_dec16(cpu.si);
    f_sub16(rw(cpu.ds, cpu.si), 0x3432);   /* "24" */
    work += 4;
    if (!cpu.zf) { done(); return; }
    ww(cpu.ds, cpu.si, 0x3030);
    cpu.si = f_sub16(cpu.si, 2);
    work += 2;
    if (count(':')) {                   /* day units */
        set_digit('0');
        cpu.si = f_dec16(cpu.si);
        work += 1;
        if (count(':')) { ww(cpu.ds, cpu.si, 0x3939); work += 1; }
    }
    ww(cpu.ds, 0x22F4, 0x8E44);
    work += 1;
    jump(0xBE86);
}
