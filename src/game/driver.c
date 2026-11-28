/*
 * The wrappers around the video driver's slots (original: 1000:0514..081A, run time
 * 0800:..; docs/formats/VIDEO_DRIVER.md has every slot).
 *
 * The driver (256.ENC or EGA.ENC) is called through the far-pointer table at
 * CS:047C, slot n at CS:047C + 4n. Each slot has one wrapper here, which sets up
 * the slot's registers from the game's variables and puts DS back afterwards. The
 * slot itself is driver code and runs as the original (rt_call).
 *
 * A user of slot 18h is here too: B912 two_digits, AX / 10 as two digits of the
 * compass art (B92C, which only it calls) at x BX and BX + 8, row DI.
 *
 * Not translated, so they stay recompiled:
 *   - 074C (slot 0Ch, wait for the vertical retrace) and 0735 (slot 0Dh, the palette,
 *     which also waits): a native runs the driver without interrupts, so the timer
 *     would stop while they wait;
 *   - 0661, 0705, 07BB and 07CB..07F1: enhanced mode and the EGA/VGA switch probe
 *     them (natives.c), and a probe inside a native would never fire;
 *   - 0815 (slot 04h, the border colour): only the bordered message at 1000:EE50
 *     calls it, and no test reaches that, so it can't be verified.
 *
 * AG_VERIFY=drv_<slot> compares each wrapper with the original.
 */
#include "native.h"

/* DS */
#define WIDE_SCREEN     0x01CA
#define TEXT_ROW        0x3B96          /* slot 10h: row, column, colours */
#define TEXT_COLUMN     0x3B98
#define TEXT_COLOURS    0x3B9A
#define SMALL_ROW       0x3C5A          /* slot 11h */
#define SMALL_COLUMN    0x3C54
#define SMALL_COLOURS   0x3C60
#define POINTER_HIDDEN  0x3C04          /* u8: 1 = no pointer drawn */
#define POINTER_ON      0x0B84
#define POINTER_X       0x0B90
#define POINTER_Y       0x0B92
#define SCREEN_ROWS     0x0C9E          /* row -> offset (hardware.c) */
#define EGA_ROWS        0x0E2E
#define PAGE_COPY_FLAG  0x195A          /* u8: keep [1958] / CS:1308 on the draw page */
#define PAGE_SEG        0x1958
#define FLASH           0x3BE5
#define VEHICLE         0x3D4A
#define READOUT_SKIP    0xB044          /* 6: no readout boxes */
#define STATIC_ROW      0x0DB0
#define BAR_ROW         0x0DF6
#define COMPASS_ROW     0x0E1A
#define CLEAR_ROW       0x0E1C

/* CS (0800) */
#define CS_DS           0x12FC
#define FONT            0x049C          /* DS: 8x8 font */
#define SMALL_FONT      0x07DC          /* DS: 4x6 font, 6 bytes per character */
#define POINTER_SHAPES  0x0B1C
#define COMPASS_STRIPS  0x0C22
#define KEY_COLOUR      0x12F9
#define DRAW_PAGE       0x12FA
#define FULL_BUFFER     0x1300
#define PAGE_SEG_CS     0x1306
#define WORK_BUFFER     0x1308          /* the 4-plane buffer (EGA) or the draw page */
#define WORK_ROWS       0x130A          /* its row table */
#define DRIVER_ID       0x130C
#define POINTER_ART     0x1312
#define PICTURE         0x1316
#define COMPASS_ART     0x131A
#define PICTURE_REQUEST 0x0AF8

static uint64_t work;

static uint16_t cs_w(uint16_t off) { return rw(SEG_MAIN, off); }
static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void game_ds(void) { cpu.ds = cs_w(CS_DS); work += 1; }

/* lcall cs:[047C + 4 * n] from 0800:<ret_ip>; 0 if it did not come back */
static int slot(unsigned n, uint16_t ret_ip)
{
    uint16_t ptr = (uint16_t)(0x047C + 4 * n);
    push16(SEG_MAIN);
    push16(ret_ip);
    cpu.cs = cs_w((uint16_t)(ptr + 2));
    cpu.ip = cs_w(ptr);
    rt_call(RET_FAR);
    work += 1;
    return cpu.cs == SEG_MAIN && cpu.ip == ret_ip;
}

/* DI = the screen row table's entry for row DI (shl di,1; mov di,[di+0C9E]) */
static void row_offset(uint16_t table)
{
    cpu.di = f_shl16(cpu.di, 1);
    cpu.di = ds_w((uint16_t)(cpu.di + table));
    work += 2;
}

static void done(int returned)
{
    charge(work);
    if (returned) ret_near();
}

/* the slot, then RET */
static void slot_and_return(unsigned n, uint16_t ret_ip)
{
    int returned = slot(n, ret_ip);
    work += returned;
    done(returned);
}

#define BEGIN work = 0
/* a wrapper that only calls its slot */
#define PLAIN(name, n, ret) void native_drv_##name(void) { BEGIN; slot_and_return(n, ret); }

PLAIN(print_char, 0x01, 0x07AF)         /* 07AA */
PLAIN(copy_page, 0x03, 0x07F7)          /* 07F2 */
PLAIN(show_page, 0x05, 0x0814)          /* 080F */
PLAIN(recolour, 0x15, 0x067D)           /* 0678 */
PLAIN(detect, 0x13, 0x06D5)             /* 06D0 */
PLAIN(set_mode, 0x14, 0x06DB)           /* 06D6 */
PLAIN(ega_palette, 0x12, 0x06E1)        /* 06DC */
PLAIN(pointer_init, 0x1A, 0x060D)       /* 0608 */
PLAIN(dither_table, 0x1F, 0x05C6)       /* 05C1 */

/* 09F7: clears the flag 09F1 sets once the palette 09FE asked for is in (CS:09F0) */
void native_palette_flag_clear(void)
{
    wb(SEG_MAIN, 0x09F0, 0);
    charge(2);
    ret_near();
}

/* 0789: the page the driver switched to */
static void note_page(void)
{
    wb(SEG_MAIN, DRAW_PAGE, cpu.al);
    ww(SEG_MAIN, PAGE_SEG_CS, cpu.bx);
    f_sub8(rb(cpu.ds, PAGE_COPY_FLAG), 0);
    work += 4;
    if (!cpu.zf) {
        ww(cpu.ds, PAGE_SEG, cpu.bx);
        ww(SEG_MAIN, WORK_BUFFER, cpu.bx);
        work += 2;
    }
    work += 1;
}

/* 0784 slot 00h: switch drawing to the other page */
void native_drv_flip(void)
{
    BEGIN;
    if (!slot(0x00, 0x0789)) { done(0); return; }
    note_page();
    done(1);
}

/* 07A3 slot 02h: back to page 0 */
void native_drv_page0(void)
{
    BEGIN;
    if (!slot(0x02, 0x07A8)) { done(0); return; }
    work += 1;                          /* jmp 0789 */
    note_page();
    done(1);
}

/* 07B0 slot 08h: read the draw page into the full-screen buffer */
void native_drv_read_page(void)
{
    BEGIN;
    cpu.es = cs_w(FULL_BUFFER);
    work += 1;
    slot_and_return(0x08, 0x07BA);
}

/* 07F8 slot 06h: convert the loaded picture (pictures.c fills the request) */
void native_drv_convert(void)
{
    BEGIN;
    cpu.ax = SEG_MAIN;
    cpu.ds = cpu.ax;
    cpu.si = PICTURE_REQUEST;
    cpu.al = rb(SEG_MAIN, KEY_COLOUR);
    work += 4;
    if (!slot(0x06, 0x0809)) { done(0); return; }
    game_ds();
    done(1);
}

/* 0752 slot 0Bh: remove the mouse pointer, unless pointers are off */
void native_drv_hide_pointer(void)
{
    BEGIN;
    f_sub8(rb(cpu.ds, POINTER_HIDDEN), 1);
    work += 2;
    if (!cpu.zf) {
        if (!slot(0x0B, 0x075E)) { done(0); return; }
        game_ds();
    }
    work += 1;
    done(1);
}

/* 0764 slot 0Ah: draw the mouse pointer at [0B90], [0B92] */
void native_drv_show_pointer(void)
{
    BEGIN;
    f_sub8(rb(cpu.ds, POINTER_HIDDEN), 1);
    work += 2;
    if (!cpu.zf) {
        f_sub16(ds_w(POINTER_ON), 0);
        work += 2;
        if (!cpu.zf) {
            cpu.ax = ds_w(POINTER_X);
            cpu.bx = ds_w(POINTER_Y);
            work += 2;
            if (!slot(0x0A, 0x077E)) { done(0); return; }
            game_ds();
        }
    }
    work += 1;
    done(1);
}

/* 071D slot 0Eh: rows of the picture buffer CS:1316 to the draw page, SI = DI = the
 * first row */
static int copy_rows(void)
{
    cpu.si = cpu.di;
    row_offset(SCREEN_ROWS);
    cpu.ds = cs_w(PICTURE);
    work += 2;
    if (!slot(0x0E, 0x072F)) return 0;
    game_ds();
    work += 1;
    return 1;
}

void native_drv_copy_rows(void) { BEGIN; done(copy_rows()); }

/* 06E2 slot 0Fh: EGA copies the rectangle from the picture to the work buffer;
 * other drivers copy the rows (071D) */
void native_drv_copy_rect(void)
{
    BEGIN;
    f_sub16(cs_w(DRIVER_ID), 1);
    work += 2;
    if (!cpu.zf) { done(copy_rows()); return; }
    row_offset(EGA_ROWS);
    cpu.ds = cs_w(PICTURE);
    cpu.es = cs_w(FULL_BUFFER);
    work += 2;
    if (!slot(0x0F, 0x06FF)) { done(0); return; }
    game_ds();
    work += 1;
    done(1);
}

/* 067E slot 10h: the 8x8 character AL at the text cursor, which moves on */
void native_drv_char8(void)
{
    BEGIN;
    uint16_t si = cpu.si;
    push16(si);
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    cpu.ax = f_shl16(cpu.ax, 3);
    cpu.ax = f_add16(cpu.ax, FONT);
    cpu.si = cpu.ax;
    cpu.di = ds_w(TEXT_ROW);
    row_offset(SCREEN_ROWS);
    cpu.ax = ds_w(TEXT_COLUMN);
    cpu.bx = ds_w(TEXT_COLOURS);
    work += 8;
    if (!slot(0x10, 0x069F)) { done(0); return; }
    ww(cpu.ds, TEXT_COLUMN, f_inc16(ds_w(TEXT_COLUMN)));
    cpu.si = pop16();
    work += 3;
    done(1);
}

/* 06A5 slot 11h: the 4x6 character AL at the small-text cursor, which moves on */
void native_drv_char4(void)
{
    BEGIN;
    uint16_t si = cpu.si;
    push16(si);
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    cpu.ax = f_shl16(cpu.ax, 1);
    cpu.si = cpu.ax;
    cpu.ax = f_shl16(cpu.ax, 1);
    cpu.si = f_add16(cpu.si, cpu.ax);   /* 6 bytes per character */
    cpu.si = f_add16(cpu.si, SMALL_FONT);
    cpu.di = ds_w(SMALL_ROW);
    row_offset(SCREEN_ROWS);
    cpu.ax = ds_w(SMALL_COLUMN);
    cpu.bx = ds_w(SMALL_COLOURS);
    work += 10;
    if (!slot(0x11, 0x06CA)) { done(0); return; }
    ww(cpu.ds, SMALL_COLUMN, f_inc16(ds_w(SMALL_COLUMN)));
    cpu.si = pop16();
    work += 3;
    done(1);
}

/* 064A slot 17h: clear 49 rows of the work buffer from row 100 */
void native_drv_clear_lower(void)
{
    BEGIN;
    cpu.es = cs_w(WORK_BUFFER);
    cpu.di = cs_w(WORK_ROWS);
    cpu.di = ds_w((uint16_t)(cpu.di + 0xC8));
    cpu.cx = 0x31;
    work += 4;
    slot_and_return(0x17, 0x0660);
}

/* 0624 / 0628 slot 18h: the sprite DX:SI at x AX, row DI (negative: clipped at the
 * top by that many rows); CX = 0 copy, 1 masked */
static void sprite(void)
{
    cpu.bp = f_xor16(cpu.bp, cpu.bp);
    cpu.di = f_or16(cpu.di, cpu.di);
    work += 3;
    if (cpu.sf) {
        cpu.bp = cpu.di;
        cpu.di = f_xor16(cpu.di, cpu.di);
        cpu.bp = f_neg16(cpu.bp);
        work += 3;
    }
    row_offset(SCREEN_ROWS);
    cpu.ds = cpu.dx;
    work += 1;
    if (!slot(0x18, 0x0644)) { done(0); return; }
    game_ds();
    work += 1;
    done(1);
}

void native_drv_sprite(void) { BEGIN; cpu.cx = f_xor16(cpu.cx, cpu.cx); work += 2; sprite(); }
void native_drv_sprite_masked(void) { BEGIN; cpu.cx = 1; work += 1; sprite(); }

/* B92C: the digit AL (a sprite of the compass art, from the strip table) at x BX, row
 * DI; it jumps into 0624 */
static void digit(void)
{
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    cpu.ax = f_add16(cpu.ax, 0);
    cpu.si = cpu.ax;
    cpu.si = f_shl16(cpu.si, 1);
    cpu.si = cs_w((uint16_t)(cpu.si + COMPASS_STRIPS));
    cpu.dx = cs_w(COMPASS_ART);
    cpu.ax = cpu.bx;
    cpu.cx = f_xor16(cpu.cx, cpu.cx);
    work += 10;
    sprite();
}

/* B912: the number AX / 10 (two digits, 0..99) at x BX and BX + 8, row DI;
 * SI = [22FC] afterwards */
void native_two_digits(void)
{
    BEGIN;
    cpu.cl = 10;
    f_div8(cpu.cl);
    push16(cpu.ax);
    push16(cpu.bx);
    push16(cpu.di);
    push16(0xB91C);
    work += 6;
    digit();
    if (cpu.cs != SEG_MAIN || cpu.ip != 0xB91C) return;
    BEGIN;
    cpu.di = pop16();
    cpu.bx = pop16();
    cpu.bx = f_add16(cpu.bx, 8);
    cpu.ax = pop16();
    cpu.al = cpu.ah;
    push16(0xB927);
    work += 6;
    digit();
    if (cpu.cs != SEG_MAIN || cpu.ip != 0xB927) return;
    cpu.si = ds_w(0x22FC);
    charge(2);
    ret_near();
}

/* 060E slot 19h: clear 104 rows of the work buffer from row 16 */
void native_drv_clear_view(void)
{
    BEGIN;
    cpu.es = cs_w(WORK_BUFFER);
    cpu.di = cs_w(WORK_ROWS);
    cpu.di = ds_w((uint16_t)(cpu.di + 0x20));
    cpu.ax = 0x68;
    work += 4;
    slot_and_return(0x19, 0x0623);
}

/* 05ED slot 1Bh: the pointer shape for this screen */
void native_drv_pointer_shape(void)
{
    BEGIN;
    cpu.si = f_shl16(ds_w(WIDE_SCREEN), 1);
    cpu.si = cs_w((uint16_t)(cpu.si + POINTER_SHAPES));
    cpu.ds = cs_w(POINTER_ART);
    work += 4;
    if (!slot(0x1B, 0x0602)) { done(0); return; }
    game_ds();
    work += 1;
    done(1);
}

/* 05DF slot 1Ch: copy the draw page to the other one, keeping the pointer right
 * (0800:3D09 first) */
void native_drv_copy_page_pointer(void)
{
    BEGIN;
    push16(0x05E2);
    cpu.ip = 0x3D09;
    rt_call(RET_NEAR);
    work += 1;
    if (cpu.cs != SEG_MAIN || cpu.ip != 0x05E2) { done(0); return; }
    if (!slot(0x1C, 0x05E7)) { done(0); return; }
    game_ds();
    work += 1;
    done(1);
}

/* 05C7 / 05D3 slots 1Dh / 1Eh: plot pixel AL at x BX, row DI (1Eh only where the
 * screen is 0) */
void native_drv_plot(void) { BEGIN; row_offset(SCREEN_ROWS); slot_and_return(0x1D, 0x05D2); }
void native_drv_plot_behind(void) { BEGIN; row_offset(SCREEN_ROWS); slot_and_return(0x1E, 0x05DE); }

/* 059C slot 20h: clear 9 rows at [0E1C] */
void native_drv_clear_rows(void)
{
    BEGIN;
    cpu.di = ds_w(CLEAR_ROW);
    cpu.cx = 9;
    work += 2;
    slot_and_return(0x20, 0x05A8);
}

/* 05A9 slot 21h: a cockpit status light at x BL, row BH, state AX */
void native_drv_status_light(void)
{
    BEGIN;
    cpu.cl = cpu.bh;
    cpu.ch = f_xor8(cpu.ch, cpu.ch);
    cpu.di = cpu.cx;
    row_offset(SCREEN_ROWS);
    cpu.cx = cpu.ax;
    cpu.dl = rb(cpu.ds, FLASH);
    work += 5;
    slot_and_return(0x21, 0x05C0);
}

/* 058B slot 22h: clear the top 24 - BP rows of a cockpit bar */
void native_drv_clear_bar(void)
{
    BEGIN;
    cpu.cx = 0x18;
    cpu.cx = f_sub16(cpu.cx, cpu.bp);
    work += 3;
    if (cpu.cx) {
        cpu.di = ds_w(BAR_ROW);
        work += 1;
        if (!slot(0x22, 0x059B)) { done(0); return; }
    }
    work += 1;
    done(1);
}

/* 0556 slot 23h: the compass strip for the vehicle's heading */
void native_drv_compass(void)
{
    BEGIN;
    cpu.si = ds_w(VEHICLE);
    cpu.ax = ds_w((uint16_t)(cpu.si + 0x56));
    cpu.ax = f_add16(cpu.ax, 0x100);
    cpu.ax = f_neg16(cpu.ax);
    cpu.ax = f_and16(cpu.ax, 0x7FE);
    cpu.ax = f_shr16(cpu.ax, 4);
    cpu.si = cpu.ax;
    cpu.si = f_and16(cpu.si, 7);
    cpu.si = f_add16(cpu.si, 0x0A);
    cpu.si = f_shl16(cpu.si, 1);
    cpu.si = cs_w((uint16_t)(cpu.si + COMPASS_STRIPS));
    cpu.di = ds_w(COMPASS_ROW);
    cpu.ds = cs_w(COMPASS_ART);
    work += 13;
    if (!slot(0x23, 0x0585)) { done(0); return; }
    game_ds();
    work += 1;
    done(1);
}

/* 052F slot 24h: a readout box at row BH, x BL, from the list DS:SI */
static void readout(void)
{
    cpu.es = cs_w(WORK_BUFFER);
    cpu.al = cpu.bh;
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    cpu.ax = f_shl16(cpu.ax, 1);
    cpu.di = cs_w(WORK_ROWS);
    cpu.di = f_add16(cpu.di, cpu.ax);
    cpu.di = ds_w(cpu.di);
    cpu.al = cpu.bl;
    cpu.ah = f_xor8(cpu.ah, cpu.ah);
    work += 9;
    slot_and_return(0x24, 0x054C);
}

/* 0521: the box of [AFF6] (unless [B044] = 6) */
void native_drv_readout_a(void)
{
    BEGIN;
    f_sub16(ds_w(READOUT_SKIP), 6);
    work += 2;
    if (cpu.zf) { work += 1; done(1); return; }
    cpu.si = 0xB6EC;
    cpu.bx = ds_w(0xAFF6);
    work += 2;
    readout();
}

/* 054D: the speed box of [AFF4] */
void native_drv_readout_speed(void)
{
    BEGIN;
    cpu.si = 0xB6F2;
    cpu.bx = ds_w(0xAFF4);
    work += 3;
    readout();
}

/* 0514 slot 25h: radar static, 46 rows at [0DB0] */
void native_drv_static(void)
{
    BEGIN;
    cpu.di = ds_w(STATIC_ROW);
    cpu.cx = 0x2E;
    work += 2;
    slot_and_return(0x25, 0x0520);
}
