/*
 * Small helpers the screens share (original: 1000:170C..173E, 2006..201A, 3AB1..3AC3,
 * 4545..4549; run time 0800:..).
 *
 *   170C / 1714 / 172E  view_*: one of the 3D projection presets (11 words: centre,
 *                       clip window and scale, docs/RENDERER.md) from DS:1ADC, 1AF2
 *                       or 1B1E to DS:1B34
 *   2006 show_picture   picture descriptor AX into the screen art buffer CS:1316
 *                       (load_picture 0C79, pictures.c), unless AX is [367E]
 *   3AB1 item_sprite    a sprite from the screen art CS:1312 (DX): SI = [22F0],
 *                       DI = [22E0], AX = [22E4], then 0628 (driver.c)
 *   4545 set_text_ptr   [3C4E] = SI
 *
 * 171C, the preset chosen by the vehicle's +18 sign, has no callers and stays
 * recompiled. AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

#define PROJECTION      0x1B34          /* DS */
#define CS_DS           0x12FC

/* 1734 from the preset at SI */
static void set_view(uint16_t preset)
{
    cpu.si = preset;
    cpu.di = PROJECTION;
    cpu.es = rw(SEG_MAIN, CS_DS);
    cpu.cx = 11;
    str_movsw(REP, cpu.ds);
    charge(6);
    ret_near();
}

void native_view_1adc(void) { set_view(0x1ADC); charge(1); }
void native_view_1af2(void) { set_view(0x1AF2); charge(1); }
void native_view_1b1e(void) { set_view(0x1B1E); }

/* 2006 */
void native_show_picture(void)
{
    f_sub16(cpu.ax, rw(cpu.ds, 0x367E));
    if (cpu.zf) { charge(3); ret_near(); return; }
    ww(cpu.ds, 0x0324, cpu.ax);
    cpu.ax = rw(SEG_MAIN, 0x1316);
    ww(SEG_MAIN, 0x0B02, cpu.ax);
    charge(6);
    cpu.ip = 0x0C79;                    /* jmp: it returns for us */
    rt_call(RET_NEAR);
}

/* 3AB1 */
void native_item_sprite(void)
{
    cpu.si = rw(cpu.ds, 0x22F0);
    cpu.di = rw(cpu.ds, 0x22E0);
    cpu.ax = rw(cpu.ds, 0x22E4);
    cpu.dx = rw(SEG_MAIN, 0x1312);
    charge(5);
    cpu.ip = 0x0628;
    rt_call(RET_NEAR);
}

/* 4545 */
void native_set_text_ptr(void)
{
    ww(cpu.ds, 0x3C4E, cpu.si);
    charge(2);
    ret_near();
}
