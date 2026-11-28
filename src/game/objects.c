/*
 * The object list's pending calls (original: 1000:573C..5752 and 5F08..5F3E, run
 * time 0800:..).
 *
 * Objects are records in the segment at CS:574A, linked by their first word from
 * the head ES:[15E0]; +16 is the object's handler, a near routine in 0800.
 * [4892] counts the pending calls less one (FFFFh: none), [4890] goes with it.
 *
 *   5F08 run_pending    calls the handler of [4892] + 1 objects from the head, with
 *                       [2300]:[2302] = the object, then clears the count
 *   573C clear_pending  [4892] = FFFFh, [4890] = 0
 *   574C none_found     [22CC] = FFFFh
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

#define OBJECT_SEG      0x574A          /* CS */
#define HEAD            0x15E0
#define HANDLER         0x16
#define PENDING         0x4892
#define PENDING_B       0x4890

static void clear_pending(void)
{
    ww(cpu.ds, PENDING, 0xFFFF);
    ww(cpu.ds, PENDING_B, 0);
}

void native_clear_pending(void) { clear_pending(); charge(3); ret_near(); }

void native_none_found(void) { ww(cpu.ds, 0x22CC, 0xFFFF); charge(2); ret_near(); }

/* 5F08 */
void native_run_pending(void)
{
    uint64_t work = 0;
    cpu.cx = rw(cpu.ds, PENDING);
    cpu.cx = f_or16(cpu.cx, cpu.cx);
    work += 2;
    if (cpu.sf) { charge(work + 2); ret_near(); return; }
    cpu.es = rw(SEG_MAIN, OBJECT_SEG);
    cpu.si = rw(cpu.es, HEAD);
    work += 2;
    do {
        push16(cpu.cx);
        push16(cpu.es);
        push16(cpu.si);
        ww(cpu.ds, 0x2300, cpu.si);
        ww(cpu.ds, 0x2302, cpu.es);
        push16(0x5F29);
        cpu.ip = rw(cpu.es, (uint16_t)(cpu.si + HANDLER));
        charge(work + 6);
        work = 0;
        rt_call(RET_NEAR);
        if (cpu.cs != SEG_MAIN || cpu.ip != 0x5F29) return;
        cpu.si = pop16();
        cpu.es = pop16();
        cpu.cx = pop16();
        cpu.si = rw(cpu.es, cpu.si);
        cpu.cx = f_dec16(cpu.cx);
        work += 5;
    } while (!cpu.sf);
    clear_pending();
    charge(work + 3);
    ret_near();
}
