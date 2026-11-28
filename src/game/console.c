/*
 * Start-up memory and messages (original: 1000:02CC..033B, run time 0800:..).
 *
 *   02CC alloc_bytes    DOS memory for BX bytes (BX / 16 + 1 paragraphs), AX = its
 *                       segment; if there is not enough, the "Not enough memory" exit
 *                       (0F31), which does not return
 *   02DC print_string   the string at SS:BP, ended by 0, through 02EA
 *   02EA print_byte     AL, with BP at it: once the game is in graphics ([0132] set)
 *                       the video driver prints it (0800:07AA, driver.c); before that
 *                       it goes to the text screen (segment CS:12FE) at [0130] in the
 *                       colour [012E]. 10h c sets the colour, 11h row column the place
 *                       (row * 160 + column * 2); BP is left on the last byte used.
 *   01DF unhook_keys    if the game's keyboard handler is in ([0114] set), the
 *                       vector it replaced (DS:0110, offset then segment) goes back
 *                       to int 9 and [0114] = 0. DX, AX, DI changed; flags as the
 *                       test of [0114] left them
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* DS */
#define TEXT_COLOUR     0x012E          /* u8 */
#define TEXT_AT         0x0130
#define GRAPHICS        0x0132
#define OLD_INT9        0x0110          /* far pointer */
#define KEYS_HOOKED     0x0114          /* u8 */

/* CS */
#define CS_DS           0x12FC
#define TEXT_SCREEN     0x12FE

#define PRINT_CHAR      0x07AA
#define NO_MEMORY       0x0F31

static uint64_t work;

/* 02CC */
void native_alloc_bytes(void)
{
    work = 0;
    cpu.bx = f_shr16(cpu.bx, 4);
    cpu.bx = f_inc16(cpu.bx);
    push16(cpu.si);
    cpu.ah = 0x48;
    native_int(0x21);
    cpu.si = pop16();
    work += 6;
    if (cpu.cf) {                       /* jmp 0F31: the game ends there */
        cpu.ip = NO_MEMORY;
        charge(work + 2);
        return;
    }
    charge(work + 2);                   /* jae, ret */
    ret_near();
}

/* 02EA; 0 if it went to the driver, which returned for it */
static int print_byte(void)
{
    cpu.es = rw(SEG_MAIN, CS_DS);
    f_sub16(rw(cpu.ds, GRAPHICS), 0);
    work += 2;
    if (!cpu.zf) {                      /* jmp 07AA */
        charge(work + 1);
        work = 0;
        cpu.ip = PRINT_CHAR;
        rt_call(RET_NEAR);
        return 0;
    }
    f_sub8(cpu.al, 0x10);
    work += 2;
    if (cpu.zf) {                       /* colour */
        cpu.bp = (uint16_t)(cpu.bp + 1);
        cpu.al = rb(cpu.ss, cpu.bp);
        wb(cpu.ds, TEXT_COLOUR, cpu.al);
        work += 4;
        return 1;
    }
    f_sub8(cpu.al, 0x11);
    work += 2;
    if (cpu.zf) {                       /* row, column */
        cpu.al = rb(cpu.ss, (uint16_t)(cpu.bp + 1));
        cpu.cx = 0xA0;
        cpu.ah = f_xor8(cpu.ah, cpu.ah);
        f_mul16(cpu.cx);
        cpu.bx = cpu.ax;
        cpu.al = rb(cpu.ss, (uint16_t)(cpu.bp + 2));
        cpu.ah = f_xor8(cpu.ah, cpu.ah);
        cpu.ax = f_shl16(cpu.ax, 1);
        cpu.bx = f_add16(cpu.bx, cpu.ax);
        ww(cpu.ds, TEXT_AT, cpu.bx);
        cpu.bp = f_add16(cpu.bp, 2);
        work += 12;
        return 1;
    }
    cpu.es = rw(SEG_MAIN, TEXT_SCREEN);
    cpu.di = rw(cpu.ds, TEXT_AT);
    cpu.ah = rb(cpu.ds, TEXT_COLOUR);
    ww(cpu.es, cpu.di, cpu.ax);
    ww(cpu.ds, TEXT_AT, f_add16(rw(cpu.ds, TEXT_AT), 2));
    work += 6;
    return 1;
}

void native_print_byte(void)
{
    work = 0;
    if (print_byte()) { charge(work); ret_near(); }
}

/* 02DC */
void native_print_string(void)
{
    work = 0;
    for (;;) {
        cpu.al = rb(cpu.ss, cpu.bp);
        cpu.al = f_or8(cpu.al, cpu.al);
        work += 2;
        if (cpu.zf) break;
        push16(0x02E6);
        work += 1;
        if (print_byte()) { pop16(); charge(work); work = 0; }
        cpu.bp = f_inc16(cpu.bp);
        work += 2;
    }
    charge(work + 1);
    ret_near();
}

/* 01DF */
void native_unhook_keys(void)
{
    f_sub8(rb(cpu.ds, KEYS_HOOKED), 0);
    if (cpu.zf) { charge(3); ret_near(); return; }
    uint8_t c = cpu.cf, z = cpu.zf, sg = cpu.sf, o = cpu.of, p = cpu.pf, a = cpu.af;
    push16(cpu.ds);
    cpu.di = OLD_INT9;
    cpu.dx = rw(cpu.ds, (uint16_t)(cpu.di + 2));
    cpu.ax = rw(cpu.ds, cpu.di);
    cpu.ds = cpu.ax;
    cpu.ah = 0x25;
    cpu.al = 9;
    native_int(0x21);
    cpu.ds = pop16();
    wb(cpu.ds, KEYS_HOOKED, 0);
    cpu.cf = c; cpu.zf = z; cpu.sf = sg; cpu.of = o; cpu.pf = p; cpu.af = a;
    charge(13);
    ret_near();
}
