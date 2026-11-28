/*
 * Start-up helpers of ARMOUR (original: 1000:0EC5..0F1D, 1042..105F, 113E..1155;
 * run time 0800:..). Not translated in between: 0F2D (MOV CX,20h; RET, with no
 * callers) and 0F31, the "Not enough memory" exit, which no test reaches.
 *
 *   0EC5 screen_tables  per video driver (CS:130C: 0 VGA, 1 EGA): the three mode
 *                       words DS:054E/0556/055E from the tables at DS:0548/0550/0558,
 *                       the EGA buffer row table DS:0E2E (400 words, row n = n *
 *                       CS:1304) and the screen row table DS:0C9E (200 words, row n =
 *                       n * 50h on VGA, n * 28h on EGA); then clears the picture
 *                       buffer (it runs on into 0F1E)
 *   1042 floppies       from the BIOS equipment word: [0B64] = 1 if there is a
 *                       floppy drive, [0B65] = 1 if there are two or more
 *   113E mouse_init     INT 33h reset: [0B86] = 1 and [0B88] = the buttons if a
 *                       mouse driver is there, else [0B86] = 0
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* DS */
#define MODE_WORDS_SRC  0x0548          /* three tables of a word per driver, 8 apart */
#define MODE_WORDS      0x054E
#define SCREEN_ROWS     0x0C9E
#define EGA_ROWS        0x0E2E
#define HAS_FLOPPY      0x0B64
#define TWO_FLOPPIES    0x0B65
#define MOUSE_PRESENT   0x0B86
#define MOUSE_BUTTONS   0x0B88

/* CS */
#define EGA_ROW_BYTES   0x1304
#define DRIVER_ID       0x130C
#define CS_DS           0x12FC


void native_clear_buffer(void);

static uint64_t work;

/* 0EC5 */
void native_screen_tables(void)
{
    work = 0;
    cpu.es = cpu.ds = rw(SEG_MAIN, CS_DS);
    cpu.bx = f_shl16(rw(SEG_MAIN, DRIVER_ID), 1);
    for (int t = 0; t < 3; t++) {       /* 0558 -> 055E, 0548 -> 054E, 0550 -> 0556 */
        static const uint16_t order[3] = {0x10, 0x00, 0x08};
        cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + MODE_WORDS_SRC + order[t]));
        ww(cpu.ds, (uint16_t)(MODE_WORDS + order[t]), cpu.ax);
    }
    work += 9;

    cpu.di = EGA_ROWS;
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    cpu.cx = 400;
    do {
        ww(cpu.es, cpu.di, cpu.ax);
        cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
        cpu.ax = f_add16(cpu.ax, rw(SEG_MAIN, EGA_ROW_BYTES));
        work += 3;
    } while (--cpu.cx);
    work += 3;

    cpu.di = SCREEN_ROWS;
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    cpu.cx = 200;
    do {
        ww(cpu.es, cpu.di, cpu.ax);
        cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
        cpu.bx = f_shl16(rw(SEG_MAIN, DRIVER_ID), 1);
        uint16_t step = rw(SEG_MAIN, (uint16_t)(cpu.bx + 0x0F10)) == 0x0F14 ? 0x50 : 0x28;
        cpu.ax = f_add16(cpu.ax, step);
        work += 7;
    } while (--cpu.cx);
    work += 3;
    charge(work);
    native_clear_buffer();              /* falls into 0F1E, whose RET returns */
}

/* 1042 */
void native_floppies(void)
{
    work = 0;
    native_int(0x11);
    f_and8(cpu.al, 1);
    work += 3;
    if (!cpu.zf) {
        wb(cpu.ds, HAS_FLOPPY, 1);
        cpu.al = f_and8(cpu.al, 0xC0);  /* drives - 1 */
        cpu.cl = 6;
        cpu.al = f_shr8(cpu.al, cpu.cl);
        cpu.al = f_inc8(cpu.al);
        f_sub8(cpu.al, 1);
        work += 7;
        if (!cpu.zf) { wb(cpu.ds, TWO_FLOPPIES, 1); work += 1; }
    }
    charge(work + 1);
    ret_near();
}

/* 113E */
void native_mouse_init(void)
{
    work = 0;
    ww(cpu.ds, MOUSE_PRESENT, 0);
    cpu.ax = 0;
    native_int(0x33);
    cpu.ax = f_or16(cpu.ax, cpu.ax);
    work += 5;
    if (!cpu.zf) {
        ww(cpu.ds, MOUSE_BUTTONS, cpu.bx);
        ww(cpu.ds, MOUSE_PRESENT, f_inc16(rw(cpu.ds, MOUSE_PRESENT)));
        work += 2;
    }
    charge(work + 1);
    ret_near();
}
