/*
 * The resource cache (original: 1000:0F4A..113D, run time 0800:0F4A..).
 *
 * ARMOUR keeps the files it has unpacked so that a screen it returns to does not
 * read the disk again. Each cached file is an entry of the table at DS:0A1E
 * (10 bytes, ended by an id of FFFFh; [0A1C] points past the last one):
 *   +0 the file's id (the caller's [0324])   +2 its segment, or FFFFh if it is in EMS
 *   +4 its size                              +6 the EMS handle   +8 the EMS pages
 * Entries in EMS are mapped into the page frame ([0B7E]) when they are used. The
 * game caches in EMS only when it found a driver (0800:109B sets [0B7D]); the ids
 * listed at DS:0466 (ended by FFFFh) are never cached.
 *
 *   0F4A cached_load  the file [013C] into [0134]:[0136]: from the cache if it is
 *                     there, else through the packed-file loader (loader.c), then
 *                     into the cache. A file that cannot be loaded ends the game
 *                     (0800:00D7), as in the original.
 *   0F75 cache_store  the file just loaded ([0138] bytes) into EMS
 *   0FE9 cache_fetch  copies a cached file to the destination; ZF set if found
 *   1035 to_upper     AL, a-z only
 *   1061 drive_ready  ZF set when the file's drive answers (A: and B: are asked
 *                     for a sector, others always answer)
 *   109B ems_detect   [0B7D] = 1 if an EMS 3.0+ driver with free pages is there
 *   1105 cache_free   gives back the EMS of every cached file
 *   112A ems_map      maps logical pages 0..BX-1 of handle DX to physical 0..
 *
 * The caller's DS is the game's data segment, which is also SS (the original
 * reads the table through SS while DS points elsewhere). Each native leaves the
 * registers, flags and stack as the original; AG_VERIFY=<name> compares them.
 */
#include "native.h"

/* DS */
#define DEST_SEG        0x0134
#define DEST_OFF        0x0136
#define FILE_SIZE       0x0138
#define FILE_NAME       0x013C
#define FILE_ID         0x0324
#define NO_CACHE_IDS    0x0466          /* ids never cached, ended by FFFFh */
#define CACHE_END       0x0A1C          /* past the last entry */
#define CACHE           0x0A1E          /* the entries */
#define ERROR           0x0B62
#define EMS_DEVICE_NAME 0x0B74          /* "EMMXXXX0" */
#define EMS_ON          0x0B7D          /* u8: cache in EMS */
#define EMS_FRAME       0x0B7E          /* the page frame's segment */
#define EMS_TOTAL       0x0B80          /* pages in all */
#define EMS_FREE        0x0B82          /* pages free at the start */
#define LOADED_SIZE     0xBE42          /* set by the packed-file loader */

#define E_ID            0
#define E_SEG           2
#define E_SIZE          4
#define E_HANDLE        6
#define E_PAGES         8
#define ENTRY_SIZE      10
#define IN_EMS          0xFFFF
#define EMS_PAGE        0x4000

#define CS_DS           0x12FC          /* CS: the game's DS */
#define LOAD_FAILED     0x00D7          /* ends the game */

static uint64_t work;                   /* instructions of the original's own code */

static uint16_t game_ds(void) { return rw(SEG_MAIN, CS_DS); }
static uint16_t ss_w(uint16_t off) { return rw(cpu.ss, off); }

/* A near call inside this file, for the stack the original leaves */
#define CALLED_FROM(ret_ip, body) do { push16(ret_ip); body; pop16(); work += 2; } while (0)

/* 112A: logical page i of handle DX into physical page i, for i < BX */
static void ems_map(void)
{
    cpu.cx = cpu.bx;
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    work += 2;
    do {
        uint16_t ax = cpu.ax, cx = cpu.cx, dx = cpu.dx;
        push16(ax); push16(cx); push16(dx);
        cpu.bx = cpu.ax;
        cpu.ah = 0x44;
        native_int(0x67);
        cpu.dx = pop16(); cpu.cx = pop16(); cpu.ax = pop16();
        cpu.ax = f_inc16(cpu.ax);       /* keeps CF from the driver */
        work += 10;
    } while (--cpu.cx);
    work += 1;
}

/* 0FE9 */
static void cache_fetch(void)
{
    cpu.si = CACHE;
    cpu.ax = rw(cpu.ds, FILE_ID);
    work += 2;
    for (;;) {
        f_sub16(rw(cpu.ds, cpu.si), 0xFFFF);
        work += 2;
        if (cpu.zf) {                   /* 1032: not cached */
            cpu.al = f_or8(cpu.al, 1);
            work += 2;
            return;
        }
        f_sub16(rw(cpu.ds, cpu.si), cpu.ax);
        work += 2;
        if (cpu.zf) break;
        cpu.si = f_add16(cpu.si, ENTRY_SIZE);
        work += 2;
    }
    f_sub16(rw(cpu.ds, (uint16_t)(cpu.si + E_SEG)), IN_EMS);
    work += 2;
    if (!cpu.zf) {
        cpu.ds = rw(cpu.ds, (uint16_t)(cpu.si + E_SEG));
        work += 1;
    } else {
        cpu.dx = rw(cpu.ds, (uint16_t)(cpu.si + E_HANDLE));
        cpu.bx = rw(cpu.ds, (uint16_t)(cpu.si + E_PAGES));
        uint16_t si = cpu.si;
        push16(si);
        CALLED_FROM(0x100D, ems_map());
        cpu.si = pop16();
        cpu.ds = ss_w(EMS_FRAME);
        work += 6;
    }
    cpu.cx = ss_w((uint16_t)(cpu.si + E_SIZE));
    cpu.si = f_xor16(cpu.si, cpu.si);
    cpu.es = ss_w(DEST_SEG);
    cpu.di = ss_w(DEST_OFF);
    str_movsb(REP, cpu.ds);
    cpu.ds = game_ds();
    cpu.al = f_xor8(cpu.al, cpu.al);
    work += 8;
}

/* 1035 */
static void to_upper(void)
{
    f_sub8(cpu.al, 'a');
    work += 2;
    if (cpu.cf) { work += 1; return; }
    f_sub8(cpu.al, 'z');
    work += 2;
    if (!cpu.cf && !cpu.zf) { work += 1; return; }
    cpu.al = f_and8(cpu.al, 0xDF);
    work += 2;
}

/* 1061: ZF set when the drive answers */
static void drive_ready(void)
{
    cpu.si = rw(cpu.ds, FILE_NAME);
    cpu.al = rb(cpu.ds, cpu.si);
    f_sub8(rb(cpu.ds, (uint16_t)(cpu.si + 1)), ':');
    work += 4;
    if (!cpu.zf) {                      /* no drive in the name: the current one */
        cpu.ah = 0x19;
        native_int(0x21);
        cpu.al = f_add8(cpu.al, 'A');
        work += 3;
    }
    CALLED_FROM(0x1076, to_upper());
    cpu.al = f_sub8(cpu.al, 'A');
    f_sub8(cpu.al, 2);
    work += 3;
    if (!cpu.cf) {                      /* not a floppy */
        cpu.al = f_xor8(cpu.al, cpu.al);
        work += 2;
        return;
    }
    cpu.dl = cpu.al;
    cpu.dh = 0;
    cpu.cx = 0x0101;                    /* track 1, sector 1 */
    cpu.ax = 0x0401;                    /* verify one sector */
    native_int(0x13);
    cpu.ah = f_and8(cpu.ah, 0x80);      /* the time-out bit: no disk, or not ready */
    work += 7;
}

/* 0F75 */
static void cache_store(void)
{
    cpu.si = NO_CACHE_IDS;
    work += 1;
    for (;;) {
        cpu.ax = rw(cpu.ds, cpu.si);
        cpu.si = (uint16_t)(cpu.si + (cpu.df ? -2 : 2));
        f_sub16(cpu.ax, rw(cpu.ds, FILE_ID));
        work += 3;
        if (cpu.zf) { work += 1; return; }
        f_sub16(cpu.ax, 0xFFFF);
        work += 2;
        if (cpu.zf) break;
    }
    f_sub8(rb(cpu.ds, EMS_ON), 0);
    work += 2;
    if (cpu.zf) { work += 1; return; }

    cpu.bx = 1;                         /* pages needed */
    cpu.ax = rw(cpu.ds, FILE_SIZE);
    work += 2;
    for (;;) {
        cpu.ax = f_sub16(cpu.ax, EMS_PAGE);
        work += 3;
        if (cpu.cf || cpu.zf) break;
        cpu.bx = f_inc16(cpu.bx);
        work += 2;
    }
    cpu.ah = 0x43;                      /* allocate BX pages */
    uint16_t bx = cpu.bx;
    push16(bx);
    native_int(0x67);
    cpu.bx = pop16();
    cpu.ah = f_or8(cpu.ah, cpu.ah);
    work += 6;
    if (!cpu.zf) { work += 1; return; }

    cpu.es = game_ds();
    cpu.di = rw(cpu.ds, CACHE_END);
    uint16_t words[5] = {rw(cpu.ds, FILE_ID), IN_EMS, rw(cpu.ds, FILE_SIZE), cpu.dx, cpu.bx};
    for (int i = 0; i < 5; i++) {
        cpu.ax = words[i];
        ww(cpu.es, cpu.di, cpu.ax);
        cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
    }
    ww(cpu.ds, CACHE_END, cpu.di);
    work += 15;
    CALLED_FROM(0x0FCA, ems_map());
    cpu.bx = rw(cpu.ds, EMS_FRAME);
    cpu.si = rw(cpu.ds, DEST_OFF);
    cpu.ds = rw(cpu.ds, DEST_SEG);
    cpu.es = cpu.bx;
    cpu.di = f_xor16(cpu.di, cpu.di);
    cpu.cx = ss_w(FILE_SIZE);
    str_movsb(REP, cpu.ds);
    cpu.ds = game_ds();
    work += 10;
}

/* 0F4A */
void native_cached_load(void)
{
    work = 0;
    ww(cpu.ds, ERROR, 0);
    CALLED_FROM(0x0F53, cache_fetch());
    work += 2;
    if (cpu.zf) goto done;              /* it was in the cache */
    do {
        CALLED_FROM(0x0F59, drive_ready());
        work += 1;
    } while (!cpu.zf);
    push16(SEG_MAIN);                   /* lcall 1BAA:6A33 */
    push16(0x0F60);
    cpu.cs = SEG_LOADER;
    cpu.ip = 0x6A33;
    rt_call(RET_FAR);
    work += 2;
    if (cpu.cf) {                       /* 0F6C: the game cannot go on */
        cpu.ah = 0x19;
        native_int(0x21);
        f_sub8(cpu.al, 2);
        cpu.ip = LOAD_FAILED;
        charge(work + 4);
        return;
    }
    cpu.ax = rw(cpu.ds, LOADED_SIZE);
    ww(cpu.ds, FILE_SIZE, cpu.ax);
    work += 2;
    CALLED_FROM(0x0F6B, cache_store());
done:
    work += 1;
    charge(work);
    ret_near();
}

/* 109B */
void native_ems_detect(void)
{
    work = 0;
    int ok = 0;
    cpu.dx = EMS_DEVICE_NAME;
    cpu.ax = 0x3D00;                    /* open "EMMXXXX0" */
    native_int(0x21);
    work += 3;
    if (cpu.cf) goto out;
    cpu.bx = cpu.ax;
    cpu.ax = 0x4400;                    /* device information */
    native_int(0x21);
    work += 4;
    if (cpu.cf) goto out;
    cpu.dx = f_and16(cpu.dx, 0x80);     /* a device, not a file */
    work += 2;
    if (cpu.zf) goto out;
    cpu.ax = 0x4407;                    /* output status: ready */
    native_int(0x21);
    work += 3;
    if (cpu.cf) goto out;
    cpu.al = f_or8(cpu.al, cpu.al);
    work += 2;
    if (cpu.zf) goto out;
    cpu.ah = 0x3E;
    native_int(0x21);
    work += 3;
    if (cpu.cf) goto out;
    cpu.ah = 0x40;                      /* status */
    native_int(0x67);
    cpu.ah = f_or8(cpu.ah, cpu.ah);
    work += 4;
    if (!cpu.zf) goto out;
    cpu.ah = 0x46;                      /* version, at least 3.0 */
    native_int(0x67);
    cpu.ah = f_or8(cpu.ah, cpu.ah);
    work += 4;
    if (!cpu.zf) goto out;
    f_sub8(cpu.al, 0x30);
    work += 2;
    if (cpu.cf) goto out;
    cpu.ah = 0x41;                      /* the page frame */
    native_int(0x67);
    cpu.ah = f_or8(cpu.ah, cpu.ah);
    work += 4;
    if (!cpu.zf) goto out;
    ww(cpu.ds, EMS_FRAME, cpu.bx);
    cpu.ah = 0x42;                      /* pages: BX free, DX in all */
    native_int(0x67);
    cpu.ah = f_or8(cpu.ah, cpu.ah);
    work += 5;
    if (!cpu.zf) goto out;
    ww(cpu.ds, EMS_TOTAL, cpu.dx);
    ww(cpu.ds, EMS_FREE, cpu.bx);
    cpu.bx = f_or16(cpu.bx, cpu.bx);
    work += 4;
    if (!cpu.zf) ok = 1;
out:
    wb(cpu.ds, EMS_ON, (uint8_t)ok);
    work += 2;
    charge(work);
    ret_near();
}

/* 1105 */
void native_cache_free(void)
{
    work = 0;
    f_sub8(rb(cpu.ds, EMS_ON), 0);
    work += 2;
    if (!cpu.zf) {
        cpu.si = CACHE;
        work += 1;
        for (;;) {
            f_sub16(rw(cpu.ds, cpu.si), 0xFFFF);
            work += 2;
            if (cpu.zf) break;
            uint16_t si = cpu.si;
            push16(si);
            f_sub16(rw(cpu.ds, (uint16_t)(cpu.si + E_SEG)), IN_EMS);
            work += 3;
            if (cpu.zf) {
                cpu.dx = rw(cpu.ds, (uint16_t)(cpu.si + E_HANDLE));
                cpu.ah = 0x45;          /* free the handle */
                native_int(0x67);
                work += 3;
            }
            cpu.si = pop16();
            cpu.si = f_add16(cpu.si, ENTRY_SIZE);
            work += 3;
        }
    }
    work += 1;
    charge(work);
    ret_near();
}

void native_cache_fetch(void) { work = 0; cache_fetch(); work += 1; charge(work); ret_near(); }
void native_cache_store(void) { work = 0; cache_store(); work += 1; charge(work); ret_near(); }
void native_drive_ready(void) { work = 0; drive_ready(); work += 1; charge(work); ret_near(); }
void native_to_upper(void) { work = 0; to_upper(); charge(work); ret_near(); }
void native_ems_map(void) { work = 0; ems_map(); work += 1; charge(work); ret_near(); }
