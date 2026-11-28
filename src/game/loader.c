/*
 * Loading a packed file (original: 23AA:6A33, run time 1BAA:6A33, called far).
 *
 * The loader behind every resource the game reads: the video drivers (0800:14B7), the
 * CODELIST, the pictures, the 3D objects. The caller sets, in its DS:
 *   [013C] the file name (DS offset), [0134]:[0136] the destination (segment:offset).
 * The file is looked for on disk first (0800:0E17, a plain DOS open that also clears
 * the error code [0B62] and sets it to 1 if the file is not there), then in the SHADOW
 * archive (17DF:04D7, the virtual open; docs/RESOURCES.md). Its first kilobyte goes
 * into the loader's input buffer 1BAA:6AD2 and LZSS (1BAA:7EEC, lzss.c) unpacks the
 * whole file to the destination, reading the rest as it needs it; then the file is
 * closed and the floppy motor stopped (0800:0EB0). Returns CF clear and the unpacked
 * size in AX and [BE42] (0 while loading or after an error), CF set if the file could
 * not be opened or read.
 *
 * When the destination is in the general file buffer (segment [1952], where nearly
 * every resource is loaded before it is used), two zero words are stored after the
 * data, as an end mark.
 *
 * The routines it calls (files.c, the archive's open, LZSS) run through rt_call (their natives if they have one, else
 * the original), with the return addresses the original's calls push, so the stack
 * and every register come out the same; AG_VERIFY=load_packed compares them.
 */
#include "native.h"

/* The caller's DS */
#define DEST_SEG        0x0134
#define DEST_OFF        0x0136
#define FILE_NAME       0x013C
#define FILE_HANDLE     0x013E
#define FILE_BUFFER     0x1952          /* segment of the general file buffer */
#define LOADED_SIZE     0xBE42

/* Variables in the loader's code segment (1BAA) */
#define LZ_HANDLE       0x7EE6          /* the file LZSS reads from */
#define LZ_DEST_OFF     0x7EE8
#define LZ_DEST_SEG     0x7EEA
#define LZ_SIZE         0x7FDF          /* bytes LZSS wrote */
#define LZ_INPUT        0x6AD2          /* 1 KB input buffer */
#define INPUT_SIZE      0x400

/* Code addresses */
#define CALL_AX_RET     0xE267          /* 0800:E265 "call ax; retf": a far entry to near code */
#define OPEN_ON_DISK    0x0E17          /* 0800:0E17 */
#define MOTOR_OFF       0x0EB0          /* 0800:0EB0 */
#define SEG_FILES       0x17DF
#define ARCHIVE_OPEN    0x04D7          /* 17DF:04D7 */
#define LZSS_DECOMPRESS 0x7EEC          /* 1BAA:7EEC */

static uint64_t work;                   /* instructions of the original's own code */

/* A far call from 1BAA:<ret_ip> to seg:off, run as the original */
static void call_far(uint16_t seg, uint16_t off, uint16_t ret_ip)
{
    push16(SEG_LOADER);
    push16(ret_ip);
    cpu.cs = seg;
    cpu.ip = off;
    rt_call(RET_FAR);
}

/* lcall 0800:E265 from 1BAA:<ret_ip>: the bridge's "call ax; retf", done here so
 * that the near routine AX (files.c) is reached through rt_call too */
static void call_main_near(uint16_t ret_ip)
{
    push16(SEG_LOADER);
    push16(ret_ip);
    cpu.cs = SEG_MAIN;
    push16(CALL_AX_RET);
    cpu.ip = cpu.ax;
    rt_call(RET_NEAR);
    ret_far();
    charge(2);                          /* the bridge's two instructions */
}

/* 6AA4: unpacks the open file AX into the destination set in CS:7EE8/7EEA and closes
 * it. CF set if the first read fails (the file stays open, as in the original). */
static int unpack_and_close(void)
{
    uint16_t ds = cpu.ds;
    push16(ds);
    cpu.ds = SEG_LOADER;
    ww(SEG_LOADER, LZ_HANDLE, cpu.ax);
    cpu.bx = cpu.ax;
    cpu.cx = INPUT_SIZE;
    cpu.ax = 0x3F00;
    cpu.dx = LZ_INPUT;
    native_int(0x21);                   /* read the first kilobyte */
    work += 10;
    if (cpu.cf) {
        cpu.ds = pop16();
        work += 2;
        return 1;
    }
    push16(0x6ABD);                     /* call 7EEC */
    cpu.ip = LZSS_DECOMPRESS;
    rt_call(RET_NEAR);                  /* lzss.c */
    cpu.ax = 0x3E00;
    cpu.bx = rw(SEG_LOADER, LZ_HANDLE);
    native_int(0x21);                   /* close */
    cpu.ax = MOTOR_OFF;
    call_main_near(0x6ACF);
    cpu.cf = 0;
    cpu.ds = pop16();
    work += 9;
    return 0;
}

/* push ax; the destination into CS:7EE8/7EEA; pop ax */
static void set_destination(void)
{
    ww(SEG_LOADER, LZ_DEST_OFF, rw(cpu.ds, DEST_OFF));
    ww(SEG_LOADER, LZ_DEST_SEG, rw(cpu.ds, DEST_SEG));
    push16(cpu.ax);                     /* the original's push, left on the dead stack */
    pop16();
    work += 7;
}

void native_load_packed(void)
{
    work = 0;
    ww(cpu.ds, LOADED_SIZE, 0);
    cpu.ax = OPEN_ON_DISK;
    call_main_near(0x6A41);
    work += 4;
    if (!cpu.cf) {                      /* a file on disk */
        set_destination();
        push16(0x6A56);                 /* call 6AA4 ... ret */
        int failed = unpack_and_close();
        pop16();
        work += 1;
        if (failed) goto fail;
        work += 1;
    } else {                            /* a member of the archive */
        cpu.dx = rw(cpu.ds, FILE_NAME);
        cpu.ax = 0x3D00;
        call_far(SEG_FILES, ARCHIVE_OPEN, 0x6A67);
        work += 5;
        if (cpu.cf) goto fail;
        ww(cpu.ds, FILE_HANDLE, cpu.ax);
        set_destination();
        push16(0x6A7F);                 /* call 6AA4 ... ret */
        int failed = unpack_and_close();
        pop16();
        work += 1;
        if (failed) goto fail;
    }

    /* 6A81 */
    cpu.ax = rw(cpu.ds, DEST_SEG);
    f_sub16(cpu.ax, rw(cpu.ds, FILE_BUFFER));
    work += 3;
    if (cpu.zf) {                       /* the end mark after the data */
        cpu.es = cpu.ax;
        cpu.di = (uint16_t)(rw(cpu.ds, DEST_OFF) + rw(SEG_LOADER, LZ_SIZE));
        cpu.ax = f_xor16(cpu.ax, cpu.ax);
        for (int i = 0; i < 2; i++) {
            ww(cpu.es, cpu.di, 0);
            cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
        }
        work += 6;
    }
    cpu.ax = rw(SEG_LOADER, LZ_SIZE);
    ww(cpu.ds, LOADED_SIZE, cpu.ax);
    cpu.cf = 0;
    work += 4;
    charge(work);
    ret_far();
    return;

fail:
    cpu.cf = 1;
    work += 2;
    charge(work);
    ret_far();
}
