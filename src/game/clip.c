/*
 * Clipping a polygon to the sides of the view (original: 1000:6EC9..72D6, run time
 * 0800:..; docs/RENDERER.md, 73C9).
 *
 * The view is the pyramid |x| <= z, |y| <= z. 73C9 runs four passes, one per side,
 * each taking the polygon's points (x, y, z words) from [22F8] and writing the
 * clipped polygon to [22FC]; both pointers end past what was read and written.
 * A pass walks the edges P -> Q: P is kept if it is inside, and where an edge
 * crosses the side, the crossing point is added (72D7 clip_lerp, vector.c,
 * interpolates the other two coordinates).
 *
 *   6FD4 clip_right   x <= z; the points by index: the words at ES:[22F0] (ES =
 *                     [22F2], loaded once) are offsets from [22F8], [22F0] moves on by 2 per
 *                     edge. [22CC] = edges - 1 counts down, [22E8] = points - 1
 *                     out
 *   6EC9 clip_left    -x <= z; [22E8] counts, [22CC] out
 *   70DA clip_top     y <= z; [22CC] counts, [22E8] out
 *   71CD clip_bottom  -y <= z; [22E8] counts, [22CC] out
 *
 * The tested coordinate is kept at [22D0] (P) and [22DC] (Q), the other at [22D4]
 * and [22E0], z at [22D8] and [22E4] (the high words of each 32-bit slot travel
 * with them when P and Q are swapped). For -c <= z the pass negates c in place to
 * test it; when both ends are outside, the two stay negated.
 *
 * AG_VERIFY=<name> compares each with the original.
 */
#include "native.h"

/* DS */
#define P_C             0x22D0          /* the tested coordinate */
#define P_OTHER         0x22D4
#define P_Z             0x22D8
#define Q_C             0x22DC
#define Q_OTHER         0x22E0
#define Q_Z             0x22E4
#define COUNT_A         0x22CC
#define COUNT_B         0x22E8
#define INDEX           0x22F0          /* far pointer */
#define IN              0x22F8
#define OUT             0x22FC

#define CLIP_LERP       0x72D7

typedef struct {
    int y;                              /* the side tests y (else x) */
    int negative;                       /* -c <= z (else c <= z) */
    int indexed;
    uint16_t counter, out_count;
    uint16_t lerp_ret;                  /* where clip_lerp returns to */
} Pass;

static uint64_t work;

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void ds_set(uint16_t off, uint16_t v) { ww(cpu.ds, off, v); }
static void ds_neg(uint16_t off) { ds_set(off, (uint16_t)-ds_w(off)); }

/* the point at SI, which moves on, one more out */
static void put(const Pass *p, uint16_t x, uint16_t y, uint16_t z)
{
    ww(cpu.ds, cpu.si, x);
    ww(cpu.ds, (uint16_t)(cpu.si + 2), y);
    ww(cpu.ds, (uint16_t)(cpu.si + 4), z);
    cpu.si = f_add16(cpu.si, 6);
    ds_set(p->out_count, f_inc16(ds_w(p->out_count)));
}

/* P and Q swapped, all three 32-bit slots */
static void swap_ends(void)
{
    for (uint16_t off = P_C; off < Q_C; off += 2) {
        uint16_t v = ds_w(off);
        ds_set(off, ds_w((uint16_t)(off + 12)));
        ds_set((uint16_t)(off + 12), v);
    }
    cpu.ax = ds_w(0x22E6);              /* as the last XCHG leaves it */
    work += 18;
}

/* where P -> Q (P inside) crosses the side */
static void crossing(const Pass *p)
{
    /* how far inside P is (z - c, or z + c) to [22D0], and that minus how far inside
     * Q is to [22DC]: clip_lerp's fraction of the edge */
    uint16_t pc = ds_w(P_C), qc = ds_w(Q_C), pz = ds_w(P_Z), qz = ds_w(Q_Z);
    if (p->negative) {
        ds_set(Q_C, (uint16_t)(pc + pz - qc - qz));
        ds_set(P_C, (uint16_t)(pc + pz));
    } else {
        ds_set(Q_C, (uint16_t)(qc + pz - pc - qz));
        ds_set(P_C, (uint16_t)(pz - pc));
    }
    work += 9;
    push16(p->lerp_ret);
    cpu.ip = CLIP_LERP;
    rt_call(RET_NEAR);

    /* the crossing: c = +-z there */
    uint16_t z = ds_w(Q_Z), other = ds_w(Q_OTHER);
    uint16_t c = p->negative ? (uint16_t)-z : z;
    if (p->negative && !p->y) cpu.bx = other;
    cpu.ax = z;
    if (p->y) put(p, other, c, z); else put(p, c, other, z);
    work += p->negative ? 10 : 9;
}

static void run(const Pass *p)
{
    work = 0;
    if (p->indexed) {
        cpu.di = ds_w(IN);
        cpu.si = ds_w(OUT);
        ds_set(p->out_count, 0xFFFF);
        cpu.es = ds_w(INDEX + 2);
        work += 1;
    } else {
        ds_set(p->out_count, 0xFFFF);
        cpu.di = ds_w(IN);
        cpu.si = ds_w(OUT);
    }
    work += 3;
    uint16_t c_at = p->y ? 2 : 0, other_at = p->y ? 0 : 2;
    do {
        uint16_t pa, qa;                /* P and Q */
        if (p->indexed) {
            cpu.bx = ds_w(INDEX);
            ds_set(INDEX, f_add16(ds_w(INDEX), 2));
            cpu.bx = rw(cpu.es, cpu.bx);
            pa = (uint16_t)(cpu.bx + cpu.di);
            cpu.bx = rw(cpu.es, ds_w(INDEX));
            qa = (uint16_t)(cpu.bx + cpu.di);
            work += 17;
        } else {
            pa = cpu.di;
            qa = (uint16_t)(cpu.di + 6);
            work += 13;
        }
        ds_set(P_C, rw(cpu.ds, (uint16_t)(pa + c_at)));
        ds_set(P_OTHER, rw(cpu.ds, (uint16_t)(pa + other_at)));
        ds_set(P_Z, rw(cpu.ds, (uint16_t)(pa + 4)));
        ds_set(Q_C, rw(cpu.ds, (uint16_t)(qa + c_at)));
        ds_set(Q_OTHER, rw(cpu.ds, (uint16_t)(qa + other_at)));
        cpu.ax = rw(cpu.ds, (uint16_t)(qa + 4));
        ds_set(Q_Z, cpu.ax);
        if (!p->indexed) cpu.di = f_add16(cpu.di, 6);
        if (p->negative) {
            ds_neg(P_C);
            ds_neg(Q_C);
            work += 2;
        }

        cpu.ax = ds_w(P_C);
        f_sub16(cpu.ax, ds_w(P_Z));
        work += 3;
        if (!cpu.zf && cpu.sf == cpu.of) {              /* P outside */
            cpu.ax = ds_w(Q_C);
            f_sub16(cpu.ax, ds_w(Q_Z));
            work += 3;
            if (cpu.zf || cpu.sf != cpu.of) {           /* Q inside: Q's crossing */
                if (p->negative) { ds_neg(P_C); ds_neg(Q_C); work += 2; }
                work += 2;              /* the call and the jmp after it */
                swap_ends();
                crossing(p);
            }
        } else {                                        /* P inside: kept */
            if (p->negative) ds_neg(P_C);
            uint16_t c = ds_w(P_C), other = ds_w(P_OTHER);
            cpu.ax = ds_w(P_Z);
            if (p->y) put(p, other, c, cpu.ax); else put(p, c, other, cpu.ax);
            cpu.ax = ds_w(Q_C);
            f_sub16(cpu.ax, ds_w(Q_Z));
            work += p->negative ? 12 : 11;
            if (!cpu.zf && cpu.sf == cpu.of) {          /* Q outside: the crossing */
                if (p->negative) { ds_neg(Q_C); work += 1; }
                work += 1;
                crossing(p);
            }
        }
        ds_set(p->counter, f_dec16(ds_w(p->counter)));
        work += 2;
    } while (!cpu.sf);
    ds_set(OUT, cpu.si);
    ds_set(IN, cpu.di);
    charge(work + 3);
    ret_near();
}

static const Pass right = {0, 0, 1, COUNT_A, COUNT_B, 0x70C1};
static const Pass left = {0, 1, 0, COUNT_B, COUNT_A, 0x6FB9};
static const Pass top = {1, 0, 0, COUNT_A, COUNT_B, 0x71B4};
static const Pass bottom = {1, 1, 0, COUNT_B, COUNT_A, 0x72BD};

void native_clip_right(void) { run(&right); }
void native_clip_left(void) { run(&left); }
void native_clip_top(void) { run(&top); }
void native_clip_bottom(void) { run(&bottom); }
