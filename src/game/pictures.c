/*
 * Loading pictures (original: 1000:0C6A..0DDF and 0F1E, run time 0800:..).
 *
 * A picture is named by a descriptor in DS, whose address [0324] also identifies
 * it in the resource cache (cache.c):
 *   +0 its EGA file name, +2 its VGA one (offsets in segment 17B5, the file names)
 *   +6, +8 two words for the video driver (CS:0B0C, CS:0B10)
 * load_picture clears the picture buffer (segment CS:1300, 64 KB), loads the file
 * there through the cache, and has the video driver unpack it (0800:07F8, which
 * far-calls driver slot CS:0494 with DS:SI = 0800:0AF8, the request below). The
 * caller sets the request's destination CS:0B02 and CS:0B08 first; the four entry
 * points set its two flag bytes CS:0AF8 and CS:0AF9:
 *   0C6A: 1, 1   0C6F: 1, 0   0C74: 0, 1   0C79: 0, 0
 * A descriptor of 0, or one without a name for the current mode, loads nothing.
 *
 *   0CFD load_screen_art   the six pictures every screen uses, into CS:1312..1324
 *   0D8E load_cockpit      vehicle BX's three cockpit pictures (tables at DS:0300,
 *                          030C, 0318), into CS:1326, 131E and 1320
 *   0F1E clear_buffer      zeroes the picture buffer
 *
 * The calls out (the cache, the driver, the floppy motor) go through rt_call. A load
 * that fails ends the game in cached_load, which does not return; then neither do
 * these. AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* DS */
#define DEST_SEG        0x0134
#define DEST_OFF        0x0136
#define FILE_NAME       0x013C
#define NAME_BUF        0x02EE          /* the file name, copied out of segment 17B5 */
#define NAME_PTR        0x02FE          /* where it came from */
#define COCKPIT_A       0x0300          /* descriptors per vehicle */
#define COCKPIT_B       0x030C
#define COCKPIT_C       0x0318
#define PICTURE         0x0324          /* the descriptor being loaded */
#define VGA_MODE        0x196E          /* u8: nonzero in 256 colours */
#define D_EGA_NAME      0
#define D_VGA_NAME      2
#define D_ARG1          6
#define D_ARG2          8

/* CS (0800) */
#define REQ_FLAG_A      0x0AF8          /* the driver request at CS:0AF8 */
#define REQ_FLAG_B      0x0AF9
#define REQ_DEST_SEG    0x0B02
#define REQ_BUSY        0x0B04
#define REQ_DEST        0x0B08
#define REQ_ARG1        0x0B0C
#define REQ_ARG2        0x0B10
#define CS_DS           0x12FC
#define PICTURE_BUFFER  0x1300
#define SEG_NAMES       0x17B5

/* Code */
#define DRAW_PICTURE    0x07F8
#define CACHED_LOAD     0x0F4A
#define MOTOR_OFF       0x0EB0

static uint64_t work;                   /* instructions of the original's own code */

static uint16_t cs_w(uint16_t off) { return rw(SEG_MAIN, off); }
static void cs_set(uint16_t off, uint16_t v) { ww(SEG_MAIN, off, v); }

/* A near call from 0800:<ret_ip> through rt_call; 0 if the callee did not return */
static int call_near(uint16_t target, uint16_t ret_ip)
{
    push16(ret_ip);
    cpu.ip = target;
    rt_call(RET_NEAR);
    work += 1;
    return cpu.cs == SEG_MAIN && cpu.ip == ret_ip;
}

/* lodsb / stosb / or al,al until the NUL */
static void copy_name(uint16_t src_seg)
{
    do {
        cpu.al = rb(src_seg, cpu.si);
        cpu.si = (uint16_t)(cpu.si + (cpu.df ? -1 : 1));
        wb(cpu.es, cpu.di, cpu.al);
        cpu.di = (uint16_t)(cpu.di + (cpu.df ? -1 : 1));
        cpu.al = f_or8(cpu.al, cpu.al);
        work += 4;
    } while (!cpu.zf);
}

/* 0F1E */
static void clear_buffer(void)
{
    cpu.es = cs_w(PICTURE_BUFFER);
    cpu.di = f_xor16(cpu.di, cpu.di);
    cpu.ax = cpu.di;
    cpu.cx = 0x8000;
    str_stosw(REP, cpu.es);
    work += 5;
}

/* 0C7B, with AL/AH the request's flags; 0 if the game ended inside */
static int load_picture(void)
{
    wb(SEG_MAIN, REQ_FLAG_A, cpu.al);
    wb(SEG_MAIN, REQ_FLAG_B, cpu.ah);
    cpu.bx = f_or16(rw(cpu.ds, PICTURE), rw(cpu.ds, PICTURE));
    work += 4;
    if (!cpu.zf) {
        cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + D_EGA_NAME));
        f_sub8(rb(cpu.ds, VGA_MODE), 0);
        work += 3;
        if (!cpu.zf) { cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + D_VGA_NAME)); work += 1; }
        cpu.ax = f_or16(cpu.ax, cpu.ax);
        work += 2;
    }
    if (!cpu.zf) {
        cpu.es = cs_w(CS_DS);
        cpu.di = NAME_BUF;
        cpu.si = cpu.ax;
        ww(cpu.ds, NAME_PTR, cpu.ax);
        uint16_t ds = cpu.ds;
        push16(ds);
        cpu.ax = SEG_NAMES;
        cpu.ds = cpu.ax;
        work += 7;
        copy_name(cpu.ds);
        cpu.ds = pop16();
        ww(cpu.ds, FILE_NAME, NAME_BUF);
        cs_set(REQ_ARG1, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + D_ARG1)));
        cs_set(REQ_ARG2, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + D_ARG2)));
        work += 7;
        push16(0x0CCD);                 /* call 0F1E */
        clear_buffer();
        pop16();
        cpu.ax = cs_w(PICTURE_BUFFER);
        ww(cpu.ds, DEST_SEG, cpu.ax);
        ww(cpu.ds, DEST_OFF, 0);
        work += 4;
        if (!call_near(CACHED_LOAD, 0x0CDD)) return 0;
        /* the name back where it came from */
        cpu.ax = SEG_NAMES;
        cpu.es = cpu.ax;
        cpu.di = rw(cpu.ds, NAME_PTR);
        cpu.si = NAME_BUF;
        work += 4;
        copy_name(cpu.ds);
        if (!call_near(DRAW_PICTURE, 0x0CF2)) return 0;
    }
    if (!call_near(MOTOR_OFF, 0x0CF5)) return 0;
    cs_set(REQ_BUSY, 0);
    work += 2;
    return 1;
}

static void finish(int returned)
{
    charge(work);
    if (returned) ret_near();
}

static void entry(uint16_t flags)
{
    work = 0;
    cpu.ax = flags;
    work += 2;
    finish(load_picture());
}

void native_load_picture_11(void) { entry(0x0101); }
void native_load_picture_10(void) { entry(0x0001); }
void native_load_picture_01(void) { entry(0x0100); }
void native_load_picture_00(void)
{
    work = 0;
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    work += 1;
    finish(load_picture());
}

/* One "mov [0324],desc; mov ax,cs:[buf]; mov cs:[0B02],ax; mov cs:[0B08],dest; call
 * 0C6A or 0C74" of the callers below; 0 if the game ended */
static int load_into(uint16_t desc, uint16_t buffer_var, uint16_t dest, uint16_t flags, uint16_t ret_ip)
{
    ww(cpu.ds, PICTURE, desc);
    cpu.ax = cs_w(buffer_var);
    cs_set(REQ_DEST_SEG, cpu.ax);
    cs_set(REQ_DEST, dest);
    push16(ret_ip);
    cpu.ax = flags;
    work += 7;
    int returned = load_picture();
    if (!returned) return 0;
    pop16();
    return 1;
}

/* 0CFD */
void native_load_screen_art(void)
{
    static const struct { uint16_t desc, buffer, dest, flags, ret; } art[] = {
        {0x0330, 0x1322, 0x0C5C, 0x0100, 0x0D15},
        {0x0326, 0x1312, 0x0B1C, 0x0101, 0x0D2D},
        {0x033A, 0x1314, 0x0B18, 0x0101, 0x0D45},
        {0x034E, 0x1324, 0x0C46, 0x0101, 0x0D5D},
        {0x0344, 0x131A, 0x0C22, 0x0100, 0x0D75},
        {0x0394, 0x131C, 0x0BFC, 0x0101, 0x0D8D},
    };
    work = 0;
    for (unsigned i = 0; i < sizeof art / sizeof art[0]; i++)
        if (!load_into(art[i].desc, art[i].buffer, art[i].dest, art[i].flags, art[i].ret)) {
            finish(0);
            return;
        }
    finish(1);
}

/* 0D8E: BX = the vehicle */
void native_load_cockpit(void)
{
    static const struct { uint16_t table, buffer, dest, flags, ret; } art[] = {
        {COCKPIT_A, 0x1326, 0x0C68, 0x0100, 0x0DAA},
        {COCKPIT_B, 0x131E, 0x0BF0, 0x0100, 0x0DC5},
        {COCKPIT_C, 0x1320, 0x0BBA, 0x0101, 0x0DDF},
    };
    work = 0;
    cpu.bx = f_shl16(cpu.bx, 1);
    work += 1;
    for (unsigned i = 0; i < 3; i++) {
        uint16_t bx = cpu.bx;
        if (i < 2) push16(bx);          /* push bx ... pop bx around the first two */
        work += 1;
        if (!load_into(rw(cpu.ds, (uint16_t)(bx + art[i].table)), art[i].buffer, art[i].dest,
                       art[i].flags, art[i].ret)) {
            finish(0);
            return;
        }
        if (i < 2) { cpu.bx = pop16(); work += 1; }
    }
    finish(1);
}

void native_clear_buffer(void) { work = 0; clear_buffer(); work += 1; finish(1); }
