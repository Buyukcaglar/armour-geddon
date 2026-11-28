/*
 * The equipment screen's records and item details (original: 1000:3618..3629 and
 * 364A..36D1, run time 0800:..).
 *
 * Items in stock are records of [3BA0] bytes from DS:6CB4, the player's vehicles
 * records of [3BA2] bytes from DS:2308. [3B9C] is the item on show; items above
 * 11h are not vehicles.
 *
 *   364A item_record     SI = [2300] = 6CB4 + AX * [3BA0]
 *   3658 vehicle_record  SI = [22FC] = 2308 + AX * [3BA2]
 *   3666 item_details    [3B9E] = item [3B9C]'s record. A vehicle: its +4A and its
 *                        +16 (at most 999) and the name at [+0] go into the text at
 *                        DS:7559..7571. Another item: its kind (item - 11h) and +16 / 8
 *                        and name go into DS:7592..75BA, which is printed (8x8 font)
 *                        with the description at [+2]; item 16h (the [737E] / 2
 *                        amount at DS:8443) only prints the description.
 *
 *   40C4 clear_vehicles  CX vehicle records of 134h bytes from ES:[22FC] made empty:
 *                        +0, +1A, +3E, +8E = FFFFh, +5A, +122 = 0; [22FC] ends past
 *                        the last
 *
 * Two more vehicle records lie at DS:FD70 and FD70 + 134h:
 *   FAB2 spare_empty     both made empty: +0 and +1A = FFFFh (DS)
 *   FACC spare_clear     both cleared, 268h zero bytes at ES:FD70 (through FAD7)
 *   FAD7 spare_ptr       ES:DI = the game's DS : FD70
 *
 * And a block of 1F48h bytes at DS:D73A, next to them (what it holds is not known):
 *   F846 clear_d73a      cleared to 0
 *   FA54 point_d73a      ES:DI = the game's DS : D73A
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* DS */
#define ITEM            0x3B9C
#define ITEM_RECORD_PTR 0x3B9E
#define ITEM_SIZE       0x3BA0
#define VEHICLE_SIZE    0x3BA2
#define RECORD          0x2300
#define VEHICLE         0x22FC
#define ITEMS           0x6CB4
#define VEHICLES        0x2308
#define LAST_VEHICLE    0x11
#define SPARE           0xFD70
#define VEHICLE_BYTES   0x134
#define BLOCK_D73A      0xD73A

/* CS (0800) */
#define CS_DS           0x12FC

#define BIG_TEXT        0x344A

static uint64_t work;

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void ds_set(uint16_t off, uint16_t v) { ww(cpu.ds, off, v); }

/* 364A */
static void item_record(void)
{
    f_mul16(ds_w(ITEM_SIZE));
    cpu.si = ITEMS;
    cpu.si = f_add16(cpu.si, cpu.ax);
    ds_set(RECORD, cpu.si);
    work += 4;
}

void native_item_record(void) { work = 0; item_record(); charge(work + 1); ret_near(); }

/* 3658 */
void native_vehicle_record(void)
{
    f_mul16(ds_w(VEHICLE_SIZE));
    cpu.si = VEHICLES;
    cpu.si = f_add16(cpu.si, cpu.ax);
    ds_set(VEHICLE, cpu.si);
    charge(5);
    ret_near();
}

/* the name at DI to SI, with its 0 */
static void copy_name(void)
{
    do {
        cpu.al = rb(cpu.ds, cpu.di);
        cpu.di = f_inc16(cpu.di);
        wb(cpu.ds, cpu.si, cpu.al);
        cpu.si = f_inc16(cpu.si);
        cpu.al = f_or8(cpu.al, cpu.al);
        work += 6;
    } while (!cpu.zf);
}

/* jmp 344A: it returns for us */
static void tail_big_text(void)
{
    charge(work + 1);
    cpu.ip = BIG_TEXT;
    rt_call(RET_NEAR);
}

/* 3666 */
void native_item_details(void)
{
    work = 0;
    cpu.ax = ds_w(ITEM);
    push16(0x366C);
    item_record();
    pop16();
    ds_set(ITEM_RECORD_PTR, cpu.si);
    cpu.di = rw(cpu.ds, cpu.si);
    f_sub16(ds_w(ITEM), LAST_VEHICLE);
    work += 6;
    if (cpu.zf || cpu.sf != cpu.of) {   /* jg not taken: a vehicle */
        cpu.ax = rw(cpu.ds, (uint16_t)(cpu.si + 0x4A));
        ds_set(0x7559, cpu.ax);
        cpu.ax = rw(cpu.ds, (uint16_t)(cpu.si + 0x16));
        f_sub16(cpu.ax, 999);
        work += 5;
        if (!(cpu.cf || cpu.zf)) { cpu.ax = 999; work += 1; }
        ds_set(0x756A, cpu.ax);
        cpu.si = 0x7571;
        work += 2;
        copy_name();
        charge(work + 1);
        ret_near();
        return;
    }
    cpu.ax = ds_w(ITEM);
    cpu.ax = f_sub16(cpu.ax, LAST_VEHICLE);
    f_sub16(cpu.ax, 5);
    work += 4;
    if (cpu.zf) {                       /* jmp 3618 */
        cpu.ax = ds_w(0x737E);
        cpu.ax = f_shr16(cpu.ax, 1);
        ds_set(0x8443, cpu.ax);
        cpu.si = ds_w(RECORD);
        cpu.si = rw(cpu.ds, (uint16_t)(cpu.si + 2));
        work += 6;
        tail_big_text();
        return;
    }
    wb(cpu.ds, 0x7592, cpu.al);
    cpu.ax = rw(cpu.ds, (uint16_t)(cpu.si + 0x16));
    cpu.ax = f_shr16(cpu.ax, 3);
    ds_set(0x75A7, cpu.ax);
    cpu.si = 0x75BA;
    work += 5;
    copy_name();
    cpu.si = 0x7582;
    push16(0x36C8);
    cpu.ip = BIG_TEXT;
    charge(work + 2);
    work = 0;
    rt_call(RET_NEAR);
    cpu.si = ds_w(RECORD);
    cpu.si = rw(cpu.ds, (uint16_t)(cpu.si + 2));
    work += 2;
    tail_big_text();
}

/* 40C4 */
void native_clear_vehicles(void)
{
    work = 0;
    do {
        cpu.si = ds_w(VEHICLE);
        ww(cpu.es, cpu.si, 0xFFFF);
        ww(cpu.es, (uint16_t)(cpu.si + 0x1A), 0xFFFF);
        ww(cpu.es, (uint16_t)(cpu.si + 0x8E), 0xFFFF);
        ww(cpu.es, (uint16_t)(cpu.si + 0x3E), 0xFFFF);
        ww(cpu.es, (uint16_t)(cpu.si + 0x5A), 0);
        ww(cpu.es, (uint16_t)(cpu.si + 0x122), 0);
        ds_set(VEHICLE, f_add16(ds_w(VEHICLE), 0x134));
        work += 9;
    } while (--cpu.cx);
    charge(work + 1);
    ret_near();
}

/* FAB2 */
void native_spare_empty(void)
{
    cpu.si = SPARE;
    cpu.di = cpu.si + VEHICLE_BYTES;
    ds_set(cpu.si, 0xFFFF);
    ds_set(cpu.di, 0xFFFF);
    ds_set((uint16_t)(cpu.si + 0x1A), 0xFFFF);
    ds_set((uint16_t)(cpu.di + 0x1A), 0xFFFF);
    charge(7);
    ret_near();
}

/* FAD7 */
static void spare_ptr(void)
{
    cpu.es = rw(SEG_MAIN, CS_DS);
    cpu.di = SPARE;
    work += 3;
}

void native_spare_ptr(void) { work = 0; spare_ptr(); charge(work); ret_near(); }

/* FACC */
void native_spare_clear(void)
{
    work = 0;
    spare_ptr();
    cpu.al = f_xor8(cpu.al, cpu.al);
    cpu.cx = 2 * VEHICLE_BYTES;
    str_stosb(REP, cpu.es);
    charge(work + 5);
    ret_near();
}

/* F846 */
void native_clear_d73a(void)
{
    cpu.es = rw(SEG_MAIN, CS_DS);
    cpu.di = BLOCK_D73A;
    cpu.al = f_xor8(cpu.al, cpu.al);
    cpu.cx = 0x1F48;
    str_stosb(REP, cpu.es);
    charge(6);
    ret_near();
}

/* FA54 */
void native_point_d73a(void)
{
    cpu.es = rw(SEG_MAIN, CS_DS);
    cpu.di = BLOCK_D73A;
    charge(3);
    ret_near();
}
