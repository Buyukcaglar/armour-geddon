/*
 * The plain file layer of ARMOUR (original: 1000:0DE0..0EC4, run time 0800:0DE0..).
 *
 * Unpacked files on disk: save games, the scores, SOUND.CFG, and the first try of
 * the packed-file loader (loader.c). Every routine is a near call that works on
 * the caller's DS:
 *   [013C] the file name (DS offset)       [013E] the open handle, 0 if none
 *   [0134]:[0136] the buffer (seg:off)     [0138] the byte count read or to write
 *   [0546] the byte count to read          [0B62] the error code, 0 if none
 * Error codes: 1 open, 2 read, 3 close, 4 create, 5 write (or written short).
 * Opening and creating clear the code; reading, writing and closing only set it on
 * a failure, so after a load or a save it holds the last failure's code.
 *
 *   0DE0 load:   open, read, close     0DE9 save:  create, write, close
 *   0DF2 create                        0E17 open for reading
 *   0E3A write [0138] bytes             0E68 read [0546] bytes, count into [0138]
 *   0E92 close (and stop the motor)    0EB0 stop the floppy motor
 *
 * Write and read do nothing without an open file. Each native leaves the registers,
 * flags and stack as the original; AG_VERIFY=file_<name> compares them.
 */
#include "native.h"

/* The caller's DS */
#define BUF_SEG         0x0134
#define BUF_OFF         0x0136
#define COUNT           0x0138
#define FILE_NAME       0x013C
#define HANDLE          0x013E
#define READ_SIZE       0x0546
#define ERROR           0x0B62

enum { ERR_OPEN = 1, ERR_READ = 2, ERR_CLOSE = 3, ERR_CREATE = 4, ERR_WRITE = 5 };

#define FDC_DOR         0x3F2           /* floppy controller: digital output register */

static uint64_t work;                   /* instructions of the original's own code */

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void ds_set(uint16_t off, uint16_t v) { ww(cpu.ds, off, v); }

/* 0EB0: switches the motor of drive A: or B: off if that is the current drive.
 * Keeps AX, DX and the flags. */
static void motor_off(void)
{
    uint16_t flags = get_flags(), ax = cpu.ax, dx = cpu.dx;
    push16(flags); push16(ax); push16(dx);
    cpu.ah = 0x19;                      /* current drive */
    native_int(0x21);
    f_sub8(cpu.al, 2);
    work += 7;
    if (cpu.al < 2) {
        cpu.al = f_or8(cpu.al, 0x0C);   /* that drive selected, DMA and the controller on */
        cpu.dx = FDC_DOR;
        port_out8(FDC_DOR, cpu.al);
        work += 3;
    }
    cpu.dx = pop16(); cpu.ax = pop16(); set_flags(pop16());
    work += 4;
}

/* 0DF2 */
static void create(void)
{
    ds_set(HANDLE, 0);
    ds_set(ERROR, 0);
    cpu.dx = ds_w(FILE_NAME);
    cpu.cx = f_xor16(cpu.cx, cpu.cx);   /* no attributes */
    cpu.ax = 0x3C02;
    native_int(0x21);
    if (cpu.cf) ds_set(ERROR, ERR_CREATE);
    else ds_set(HANDLE, cpu.ax);
    work += 9;
}

/* 0E17 */
static void open_read(void)
{
    ds_set(HANDLE, 0);
    ds_set(ERROR, 0);
    cpu.dx = ds_w(FILE_NAME);
    cpu.al = f_xor8(cpu.al, cpu.al);    /* read only */
    cpu.ah = 0x3D;
    native_int(0x21);
    if (cpu.cf) ds_set(ERROR, ERR_OPEN);
    else ds_set(HANDLE, cpu.ax);
    work += 9;
}

/* 0E3A and 0E68: AH = 40h write [0138] bytes, 3Fh read [0546] */
static void transfer(uint8_t fn)
{
    f_sub16(ds_w(HANDLE), 0);
    work += 2;
    if (cpu.zf) return;                 /* no file open */
    cpu.ax = ds_w(BUF_SEG);
    cpu.bx = ds_w(HANDLE);
    cpu.cx = ds_w(fn == 0x40 ? COUNT : READ_SIZE);
    cpu.dx = ds_w(BUF_OFF);
    uint16_t ds = cpu.ds;
    push16(ds);
    cpu.ds = cpu.ax;
    cpu.ah = fn;
    native_int(0x21);
    cpu.ds = pop16();
    work += 10;
    if (fn == 0x40) {
        if (!cpu.cf) {
            f_sub16(cpu.ax, ds_w(COUNT));
            work += 2;
            if (cpu.zf) return;         /* all written */
        }
        ds_set(ERROR, ERR_WRITE);
        work += 1;
    } else {
        ds_set(COUNT, cpu.ax);
        work += 1;
        if (cpu.cf) { ds_set(ERROR, ERR_READ); work += 1; }
    }
}

/* 0E92 */
static void close_file(void)
{
    cpu.bx = f_or16(ds_w(HANDLE), ds_w(HANDLE));
    work += 3;
    if (cpu.zf) return;                 /* nothing open */
    ds_set(HANDLE, 0);
    cpu.ah = 0x3E;
    native_int(0x21);
    push16(0x0EA7);                     /* call 0EB0 */
    motor_off();
    pop16();
    work += 5;
    if (cpu.cf) { ds_set(ERROR, ERR_CLOSE); work += 1; }
}

/* A near call from 0800:<ret_ip> inside this file, for the dead stack it leaves */
#define CALLED_FROM(ret_ip, body) do { push16(ret_ip); body; pop16(); work += 2; } while (0)

static void done(void) { charge(work); ret_near(); }

void native_file_load(void)
{
    work = 0;
    CALLED_FROM(0x0DE3, open_read());
    CALLED_FROM(0x0DE6, transfer(0x3F));
    close_file();                       /* jmp 0E92 */
    work += 1;
    done();
}

void native_file_save(void)
{
    work = 0;
    CALLED_FROM(0x0DEC, create());
    CALLED_FROM(0x0DEF, transfer(0x40));
    close_file();
    work += 1;
    done();
}

void native_file_create(void) { work = 0; create(); done(); }
void native_file_open(void) { work = 0; open_read(); done(); }
void native_file_write(void) { work = 0; transfer(0x40); done(); }
void native_file_read(void) { work = 0; transfer(0x3F); done(); }
void native_file_close(void) { work = 0; close_file(); done(); }
void native_motor_off(void) { work = 0; motor_off(); done(); }
