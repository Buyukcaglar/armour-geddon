/*
 * The vector maths of the 3D code (original: 1000:62A1..6357, DE4E..DEA8,
 * DF02..DFD9; run time 0800:..).
 *
 * The working vector is three 32-bit values at DS:22CC, 22D0 and 22D4 (low word
 * first); 22D8..22E2 are scratch. A matrix is nine words of 1.14 fixed point, row
 * by row, at [22EC].
 *
 *   62A1 matrix_apply     v = M v with 32-bit sums (the low words of v are the
 *                         input); [22EC] moves past the matrix
 *   DE4E matrix_apply_fix 62A1, then each sum scaled back by 2^14
 *   DF02 matrix_apply_t   v = M^T v, scaled back by 2^14; [22EC] stays
 *   DEA9 z_axis           v = z times the matrix's third row (DI = [22EC]),
 *                         scaled back
 *   DFDA yaw_matrix       the matrix of the vehicle [22FC] (its +40h, which [22EC]
 *                         then points at) for the heading [22D0]: cos, 0, sin /
 *                         0, 1, 0 / -sin, 0, cos, from the tables at DS:6352 (cos)
 *                         and 6152 (sin), 1024 steps a turn
 *   1B19 angles_matrix    the matrix at [22EC] for the three angles [22CC], [22D0]
 *                         and [22D4] (which it overwrites)
 *   193D pitch_matrix     the matrix at [22EC] turned by the angle [22D0] about its
 *                         first axis: rows 0 and 2 mixed (cos, sin), row 1 kept;
 *                         to DS:48B6, and times [1B48] (scaled) to DS:48C8
 *   D61C div32            DX:AX / CX, signed, with a 32-bit quotient in DX:AX
 *                         (two unsigned divides of the magnitude); BP = the high word
 *   6998 apply_yz         v = y, z times the matrix's rows 1 and 2 (x taken as 0),
 *                         scaled back
 *   6A33 apply_y          v = y times row 1, scaled back (not switched on: no test
 *                         reaches it)
 *   72D7 clip_lerp        t = [22D0] * 2^14 / [22DC] (to [22D0], remainder [22D2]);
 *                         then [22E4] = [22D8] + ([22E4] - [22D8]) * t / 2^14 and
 *                         [22E0] = [22D4] + ([22E0] - [22D4]) * t / 2^14 (the low
 *                         words of the products to [22E6], [22E2])
 *   5F3F normalise        scales v so the largest |component| has its top bit in
 *                         a fixed place: the OR of the three |components| is kept
 *                         at [4DA4] (32 bits), and its highest nonzero byte picks
 *                         the shift from the tables at DS:4C24 (left) and 4CA4
 *                         (right). Byte 3: a rotation through the swapped words;
 *                         byte 2: arithmetic right; byte 1: left, or right by one
 *                         if its top bit is set; byte 0: a right shift of the
 *                         swapped words
 *   67A5 normalise_apply  5F3F, 62A1, then each result's two words swapped
 *   6134 reduce           v and w (DS:22E4, 32 bits) shifted right together until
 *                         |x| | |y| | |z| | w is below 4000h; the count is at [22E8]
 *   6241 shift_apply      v / 16 (arithmetic), then runs on into 62A1
 *   732F project        the next point (x, y, z words) of the list at [22F8], which
 *                         moves on by 6, to the screen: AX = x * [1B44] / z + [1B34],
 *                         BX = y * [1B46] / z + [1B36]. A coordinate at or past +-z
 *                         is set to the edge (x [1B3C]..[1B3E], y [1B38]..[1B3A]);
 *                         z = 0 gives the edge on the coordinate's side, or the
 *                         centre for 0. BP = -z
 *   A185 turn_towards     the angle BX (800h a turn) turned towards AX & 7FFh by an
 *                         eighth of the shorter way round, or set to it when that
 *                         is no further: CX = -(distance / 8), DX = distance / 8,
 *                         BP = AX & 7FFh
 *   D23C limit_ease       AX limited to BX (a positive AX compared unsigned) or to
 *                         -BX (BX is left negated), then moved CX towards 0 and
 *                         stopped at 0: the rates at a vehicle's +B2..+B6 settling
 *
 * Scaling back is the original's "xchg dx,ax" and two 32-bit rotations left, so
 * the top bits of the result wrap around as they do there. AG_VERIFY=<name>
 * compares each with the original.
 */
#include "native.h"

#define VX              0x22CC
#define VY              0x22D0
#define VZ              0x22D4
#define T0              0x22D8
#define T1              0x22DC
#define T2              0x22E0
#define MATRIX          0x22EC
#define POINTS          0x22F8
#define CENTRE_X        0x1B34          /* the 3D view on the screen */
#define CENTRE_Y        0x1B36
#define TOP             0x1B38
#define BOTTOM          0x1B3A
#define LEFT            0x1B3C
#define RIGHT           0x1B3E
#define SCALE_X         0x1B44
#define SCALE_Y         0x1B46

static uint64_t work;

static uint16_t ds_w(uint16_t off) { return rw(cpu.ds, off); }
static void ds_set(uint16_t off, uint16_t v) { ww(cpu.ds, off, v); }
static uint16_t hi(uint16_t off) { return (uint16_t)(off + 2); }

/* DX:AX = AX * the word at off (imul) */
static void imul(uint16_t off) { f_imul16(rw(cpu.ds, off)); work += 1; }

/* add [lo], ax; adc [hi], dx */
static void add_to(uint16_t lo)
{
    ds_set(lo, f_add16(ds_w(lo), cpu.ax));
    ds_set(hi(lo), f_adc16(ds_w(hi(lo)), cpu.dx));
    work += 2;
}

/* add ax, [lo]; adc dx, [hi] */
static void add_from(uint16_t lo)
{
    cpu.ax = f_add16(cpu.ax, ds_w(lo));
    cpu.dx = f_adc16(cpu.dx, ds_w(hi(lo)));
    work += 2;
}

static void store(uint16_t lo) { ds_set(hi(lo), cpu.dx); ds_set(lo, cpu.ax); work += 2; }

/* xchg dx, ax; then twice: shl ax,1; rcl dx,1; adc ax,0 */
static void scale_back(void)
{
    uint16_t t = cpu.ax;
    cpu.ax = cpu.dx;
    cpu.dx = t;
    for (int i = 0; i < 2; i++) {
        cpu.ax = f_shl16(cpu.ax, 1);
        cpu.dx = f_rcl16(cpu.dx, 1);
        cpu.ax = f_adc16(cpu.ax, 0);
    }
    work += 7;
}

/* imul word [si]; add si, 2 */
static void imul_next(void)
{
    f_imul16(rw(cpu.ds, cpu.si));
    cpu.si = f_add16(cpu.si, 2);
    work += 2;
}

/* 62A1 */
static void matrix_apply(void)
{
    cpu.si = ds_w(MATRIX);
    cpu.ax = ds_w(VX);
    ds_set(T0, cpu.ax);
    cpu.ax = ds_w(VY);
    ds_set(T1, cpu.ax);
    work += 5;
    /* x */
    cpu.ax = ds_w(VX);
    imul_next();
    store(VX);
    cpu.ax = ds_w(T1);
    imul_next();
    add_to(VX);
    cpu.ax = ds_w(VZ);
    imul_next();
    add_to(VX);
    /* y */
    cpu.ax = ds_w(T0);
    imul_next();
    store(T2);
    cpu.ax = ds_w(VY);
    imul_next();
    add_from(T2);
    store(VY);
    cpu.ax = ds_w(VZ);
    imul_next();
    add_to(VY);
    /* z */
    cpu.ax = ds_w(T0);
    imul_next();
    store(T0);
    cpu.ax = ds_w(T1);
    imul_next();
    store(T1);
    cpu.ax = ds_w(VZ);
    imul_next();
    add_from(T0);
    add_from(T1);
    store(VZ);
    ds_set(MATRIX, cpu.si);
    work += 15;
}

void native_matrix_apply(void) { work = 0; matrix_apply(); charge(work + 1); ret_near(); }

/* DE4E */
void native_matrix_apply_fix(void)
{
    work = 0;
    push16(0xDE51);
    matrix_apply();
    pop16();
    static const uint16_t parts[3] = {VX, VY, VZ};
    for (int i = 0; i < 3; i++) {
        cpu.ax = ds_w(parts[i]);
        cpu.dx = ds_w(hi(parts[i]));
        scale_back();
        ds_set(parts[i], cpu.ax);
        ds_set(hi(parts[i]), cpu.dx);
        work += 4;
    }
    charge(work + 2);
    ret_near();
}

/* DF02 */
void native_matrix_apply_t(void)
{
    work = 0;
    uint16_t m = cpu.si = ds_w(MATRIX);
    /* x: column 0 */
    cpu.ax = ds_w(VX);
    ds_set(T0, cpu.ax);
    ds_set(T2, cpu.ax);
    imul(m);
    store(VX);
    cpu.ax = ds_w(VY);
    imul((uint16_t)(m + 6));
    add_to(VX);
    cpu.ax = ds_w(VZ);
    imul((uint16_t)(m + 12));
    add_from(VX);
    scale_back();
    store(VX);
    /* y: column 1 */
    cpu.ax = ds_w(T0);
    imul((uint16_t)(m + 2));
    store(T0);
    cpu.ax = ds_w(VY);
    ds_set(T1, cpu.ax);
    imul((uint16_t)(m + 8));
    add_from(T0);
    store(VY);
    cpu.ax = ds_w(VZ);
    imul((uint16_t)(m + 14));
    add_from(VY);
    scale_back();
    store(VY);
    /* z: column 2 */
    cpu.ax = ds_w(T2);
    imul((uint16_t)(m + 4));
    store(T2);
    cpu.ax = ds_w(T1);
    imul((uint16_t)(m + 10));
    store(T1);
    cpu.ax = ds_w(VZ);
    imul((uint16_t)(m + 16));
    add_from(T2);
    add_from(T1);
    scale_back();
    store(VZ);
    work += 20;
    charge(work + 1);
    ret_near();
}

#define OR_ALL          0x4DA4          /* 32 bits */
#define LEFT_SHIFTS     0x4C24          /* u8 per value of a byte */
#define RIGHT_SHIFTS    0x4CA4

/* |v.c| into the 32 bits at t: mov; mov; or ax,ax; jns; neg hi; neg lo; sbb hi,0 */
static void magnitude(uint16_t c, uint16_t t)
{
    cpu.ax = ds_w(c);
    ds_set(t, cpu.ax);
    cpu.ax = ds_w(hi(c));
    ds_set(hi(t), cpu.ax);
    cpu.ax = f_or16(cpu.ax, cpu.ax);
    work += 5;
    if (cpu.sf) {
        ds_set(hi(t), f_neg16(ds_w(hi(t))));
        ds_set(t, f_neg16(ds_w(t)));
        ds_set(hi(t), f_sbb16(ds_w(hi(t)), 0));
        work += 3;
    }
}

/* or [22D8],[t]; or [22DA],[t+2]; mov ax,[22D8]; or ax,[22DA] */
static void or_into_t0(uint16_t t)
{
    cpu.ax = ds_w(t);
    ds_set(T0, f_or16(ds_w(T0), cpu.ax));
    cpu.ax = ds_w(hi(t));
    ds_set(hi(T0), f_or16(ds_w(hi(T0)), cpu.ax));
    cpu.ax = ds_w(T0);
    cpu.ax = f_or16(cpu.ax, ds_w(hi(T0)));
    work += 6;
}

static const uint16_t parts[3] = {VX, VY, VZ};

/* 5FE4..603B: each part as (lo:hi) rotated left [22D8] times */
static void rotate_swapped(void)
{
    for (int i = 0; i < 3; i++) {
        uint16_t c = parts[i];
        cpu.ax = ds_w(hi(c));
        cpu.dx = ds_w(c);
        cpu.cx = ds_w(T0);
        work += 4;
        if (cpu.cx) {
            do {
                cpu.ax = f_shl16(cpu.ax, 1);
                cpu.dx = f_rcl16(cpu.dx, 1);
                cpu.ax = f_adc16(cpu.ax, 0);
                work += 4;
            } while (--cpu.cx);
        }
        ds_set(hi(c), cpu.dx);
        ds_set(c, cpu.ax);
        work += 2;
    }
}

/* 604C..607B: sar hi; rcr lo, [22D8] times */
static void shift_right_arith(void)
{
    for (int i = 0; i < 3; i++) {
        uint16_t c = parts[i];
        cpu.cx = ds_w(T0);
        work += 2;
        if (cpu.cx) {
            do {
                ds_set(hi(c), f_sar16(ds_w(hi(c)), 1));
                ds_set(c, f_rcr16(ds_w(c), 1));
                work += 3;
            } while (--cpu.cx);
        }
    }
}

/* 608F..60BE: shl lo; rcl hi, [22D8] times */
static void shift_left(void)
{
    for (int i = 0; i < 3; i++) {
        uint16_t c = parts[i];
        cpu.cx = ds_w(T0);
        work += 2;
        if (cpu.cx) {
            do {
                ds_set(c, f_shl16(ds_w(c), 1));
                ds_set(hi(c), f_rcl16(ds_w(hi(c)), 1));
                work += 3;
            } while (--cpu.cx);
        }
    }
}

/* 60E5..6132: each part as (lo:hi) shifted right [22D8] times */
static void shift_swapped_right(void)
{
    for (int i = 0; i < 3; i++) {
        uint16_t c = parts[i];
        cpu.ax = ds_w(hi(c));
        cpu.dx = ds_w(c);
        cpu.cx = ds_w(T0);
        work += 4;
        if (cpu.cx) {
            do {
                cpu.dx = f_shr16(cpu.dx, 1);
                cpu.ax = f_rcr16(cpu.ax, 1);
                work += 3;
            } while (--cpu.cx);
        }
        ds_set(hi(c), cpu.dx);
        ds_set(c, cpu.ax);
        work += 2;
    }
}

/* 5F3F */
static void normalise(void)
{
    magnitude(VX, T0);
    magnitude(VY, T1);
    or_into_t0(T1);
    magnitude(VZ, T1);
    or_into_t0(T1);
    cpu.ax = ds_w(T0);
    ds_set(OR_ALL, cpu.ax);
    cpu.ax = ds_w(hi(T0));
    ds_set(hi(OR_ALL), cpu.ax);
    ds_set(T0, 0);
    cpu.bh = f_xor8(cpu.bh, cpu.bh);
    cpu.bl = rb(cpu.ds, OR_ALL + 3);
    cpu.bl = f_or8(cpu.bl, cpu.bl);
    work += 8;
    if (!cpu.zf) {
        cpu.bl = rb(cpu.ds, (uint16_t)(cpu.bx + LEFT_SHIFTS));
        wb(cpu.ds, T0, cpu.bl);
        work += 2;
        rotate_swapped();
        return;
    }
    cpu.bl = rb(cpu.ds, OR_ALL + 2);
    cpu.bl = f_or8(cpu.bl, cpu.bl);
    work += 2;
    if (!cpu.zf) {
        cpu.bl = rb(cpu.ds, (uint16_t)(cpu.bx + RIGHT_SHIFTS));
        wb(cpu.ds, T0, cpu.bl);
        work += 2;
        shift_right_arith();
        return;
    }
    cpu.bl = rb(cpu.ds, OR_ALL + 1);
    cpu.bl = f_or8(cpu.bl, cpu.bl);
    work += 2;
    if (cpu.sf) {                       /* right by one */
        for (int i = 0; i < 3; i++) {
            ds_set(hi(parts[i]), f_shr16(ds_w(hi(parts[i])), 1));
            ds_set(parts[i], f_rcr16(ds_w(parts[i]), 1));
        }
        work += 6;
        return;
    }
    if (!cpu.zf) {
        cpu.bl = rb(cpu.ds, (uint16_t)(cpu.bx + LEFT_SHIFTS));
        wb(cpu.ds, T0, cpu.bl);
        work += 2;
        shift_left();
        return;
    }
    cpu.bl = rb(cpu.ds, OR_ALL);
    cpu.bl = rb(cpu.ds, (uint16_t)(cpu.bx + RIGHT_SHIFTS));
    ds_set(T0, cpu.bx);
    work += 3;
    shift_swapped_right();
}

void native_normalise(void) { work = 0; normalise(); charge(work + 1); ret_near(); }

/* 67A5 */
void native_normalise_apply(void)
{
    work = 0;
    push16(0x67A8);
    normalise();
    pop16();
    push16(0x67AB);
    matrix_apply();
    pop16();
    for (int i = 0; i < 3; i++) {       /* mov ax,[lo]; xchg [hi],ax; mov [lo],ax */
        cpu.ax = ds_w(parts[i]);
        uint16_t t = ds_w(hi(parts[i]));
        ds_set(hi(parts[i]), cpu.ax);
        cpu.ax = t;
        ds_set(parts[i], cpu.ax);
        work += 3;
    }
    charge(work + 3);
    ret_near();
}

#define W               0x22E4
#define COUNT           0x22E8

/* 6134 */
void native_reduce(void)
{
    work = 0;
    magnitude(VX, T0);
    magnitude(VY, COUNT);
    or_into_t0(COUNT);
    magnitude(VZ, COUNT);
    or_into_t0(COUNT);
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    ds_set(COUNT, cpu.ax);
    ds_set(hi(COUNT), cpu.ax);
    work += 3;
    or_into_t0(W);
    work += 1;
    if (cpu.zf) { charge(work + 1); ret_near(); return; }
    f_sub16(ds_w(hi(T0)), 0);
    work += 2;
    if (cpu.zf) {
        f_sub16(ds_w(T0), 0x4000);
        work += 2;
        if (cpu.cf) { charge(work + 1); ret_near(); return; }
    }
    int again;
    do {
        ds_set(COUNT, f_inc16(ds_w(COUNT)));
        ds_set(hi(T0), f_shr16(ds_w(hi(T0)), 1));
        ds_set(T0, f_rcr16(ds_w(T0), 1));
        f_sub16(ds_w(hi(T0)), 0);
        work += 5;
        again = !cpu.zf;                /* jne */
        if (!again) {
            f_sub16(ds_w(T0), 0x4000);
            work += 2;
            again = !cpu.cf;            /* jae */
        }
    } while (again);
    static const uint16_t all[4] = {VX, VY, VZ, W};
    for (int i = 0; i < 4; i++) {
        cpu.cx = ds_w(COUNT);
        work += 2;
        if (cpu.cx) {
            do {
                ds_set(hi(all[i]), f_sar16(ds_w(hi(all[i])), 1));
                ds_set(all[i], f_rcr16(ds_w(all[i]), 1));
                work += 3;
            } while (--cpu.cx);
        }
    }
    charge(work + 1);
    ret_near();
}

/* 6241 */
void native_shift_apply(void)
{
    work = 0;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 4; k++) {
            ds_set(hi(parts[i]), f_sar16(ds_w(hi(parts[i])), 1));
            ds_set(parts[i], f_rcr16(ds_w(parts[i]), 1));
            work += 2;
        }
    matrix_apply();
    charge(work + 1);
    ret_near();
}

/* DEA9 */
void native_z_axis(void)
{
    work = 0;
    cpu.di = ds_w(MATRIX);
    static const uint16_t to[3] = {VX, VY, VZ};
    for (int i = 0; i < 3; i++) {
        cpu.ax = ds_w(VZ);
        f_imul16(rw(cpu.ds, (uint16_t)(cpu.di + 12 + 2 * i)));
        scale_back();
        store(to[i]);
        work += 2;
    }
    charge(work + 2);
    ret_near();
}

#define SINES           0x6152
#define COSINES         0x6352

/* DFDA */
void native_yaw_matrix(void)
{
    cpu.si = ds_w(0x22FC);
    cpu.ax = (uint16_t)(cpu.si + 0x40);
    ds_set(MATRIX, cpu.ax);
    cpu.bp = ds_w(MATRIX);
    cpu.bx = ds_w(VY);
    cpu.bx = f_and16(cpu.bx, 0x7FE);
    cpu.dx = rw(cpu.ds, (uint16_t)(cpu.bx + COSINES));
    cpu.bx = rw(cpu.ds, (uint16_t)(cpu.bx + SINES));
    cpu.cx = cpu.bx;
    cpu.cx = f_neg16(cpu.cx);
    cpu.es = rw(SEG_MAIN, 0x12FC);
    cpu.di = ds_w(MATRIX);
    const uint16_t row[9] = {cpu.dx, 0, cpu.bx, 0, 0x4000, 0, cpu.cx, 0, cpu.dx};
    for (int i = 0; i < 9; i++) {
        if (i & 1) cpu.ax = f_xor16(cpu.ax, cpu.ax);   /* the zeros: xor ax, ax */
        cpu.ax = row[i];
        ww(cpu.es, cpu.di, cpu.ax);
        cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
    }
    charge(30);
    ret_near();
}

/* ax = [a] (negated if neg) times [b], scaled back */
static uint16_t prod(uint16_t a, int neg, uint16_t b)
{
    cpu.ax = ds_w(a);
    if (neg) cpu.ax = f_neg16(cpu.ax);
    f_imul16(ds_w(b));
    scale_back();
    work += 3;
    return cpu.ax;
}

static void to_matrix(uint16_t off) { ww(cpu.ds, (uint16_t)(cpu.di + off), cpu.ax); work += 1; }

/* 1B19 */
void native_angles_matrix(void)
{
    work = 0;
    cpu.bx = f_and16(ds_w(VY), 0x7FE);
    cpu.di = f_and16(ds_w(VZ), 0x7FE);
    ds_set(T0, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + COSINES)));
    ds_set(T1, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.di + SINES)));
    ds_set(T2, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.di + COSINES)));
    ds_set(VZ, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + SINES)));
    cpu.bx = f_and16(ds_w(VX), 0x7FE);
    ds_set(VY, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + COSINES)));
    ds_set(VX, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + SINES)));
    cpu.di = ds_w(MATRIX);
    work += 19;
    prod(VY, 1, T1);  to_matrix(2);
    prod(VY, 0, T2);  to_matrix(8);
    prod(VZ, 1, VY);  to_matrix(12);
    cpu.ax = ds_w(VX); to_matrix(14);
    prod(T0, 0, VY);  to_matrix(16);
    prod(T0, 0, T2);  ds_set(VY, cpu.ax);
    prod(T0, 0, T1);  ds_set(T0, cpu.ax);
    prod(T2, 0, VZ);  ds_set(T2, cpu.ax);
    prod(VZ, 0, T1);  ds_set(VZ, cpu.ax);
    prod(T0, 0, VX);  cpu.ax = f_add16(cpu.ax, ds_w(T2)); to_matrix(4);
    prod(T2, 0, VX);  cpu.ax = f_add16(cpu.ax, ds_w(T0)); to_matrix(6);
    prod(VY, 0, VX);  ds_set(T2, cpu.ax);
    prod(VX, 0, VZ);  ds_set(VX, cpu.ax);
    cpu.ax = f_sub16(ds_w(VZ), ds_w(T2)); to_matrix(10);
    cpu.ax = f_sub16(ds_w(VY), ds_w(VX)); to_matrix(0);
    work += 16;
    charge(work + 1);
    ret_near();
}

/* 193D: one element of the turned matrix, to [si] and, times BP, to ES:DI */
static void pitch_element(uint16_t a, uint16_t ka, uint16_t b, uint16_t kb)
{
    cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + a));
    f_imul16(ds_w(ka));
    store(T1);
    cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + b));
    f_imul16(ds_w(kb));
    add_from(T1);
    scale_back();
    ww(cpu.ds, cpu.si, cpu.ax);
    cpu.si = f_add16(cpu.si, 2);
    f_imul16(cpu.bp);
    scale_back();
    ww(cpu.es, cpu.di, cpu.ax);
    cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
    work += 9;
}

void native_pitch_matrix(void)
{
    work = 0;
    cpu.bx = f_and16(ds_w(VY), 0x7FE);
    ds_set(VX, cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + COSINES)));
    cpu.bx = rw(cpu.ds, (uint16_t)(cpu.bx + SINES));
    ds_set(VY, cpu.bx);
    cpu.bx = f_neg16(cpu.bx);
    ds_set(VZ, cpu.bx);
    cpu.si = 0x48B6;
    cpu.di = 0x48C8;
    cpu.es = rw(SEG_MAIN, 0x12FC);
    cpu.bp = ds_w(0x1B48);
    cpu.bx = ds_w(MATRIX);
    work += 14;
    for (int j = 0; j < 3; j++) pitch_element((uint16_t)(2 * j), VX, (uint16_t)(12 + 2 * j), VY);
    for (int j = 0; j < 3; j++) {       /* row 1 as it is */
        cpu.ax = rw(cpu.ds, (uint16_t)(cpu.bx + 6 + 2 * j));
        ww(cpu.ds, cpu.si, cpu.ax);
        cpu.si = f_add16(cpu.si, 2);
        ww(cpu.es, cpu.di, cpu.ax);
        cpu.di = (uint16_t)(cpu.di + (cpu.df ? -2 : 2));
        work += 4;
    }
    for (int j = 0; j < 3; j++) pitch_element((uint16_t)(2 * j), VZ, (uint16_t)(12 + 2 * j), VX);
    charge(work + 1);
    ret_near();
}

/* D61C */
void native_div32(void)
{
    work = 0;
    cpu.dx = f_or16(cpu.dx, cpu.dx);
    work += 2;
    int negative = cpu.sf;
    if (negative) {
        cpu.dx = f_neg16(cpu.dx);
        cpu.ax = f_neg16(cpu.ax);
        cpu.dx = f_sbb16(cpu.dx, 0);
        work += 3;
    }
    f_div16(cpu.cx);
    cpu.bp = cpu.ax;
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    f_div16(cpu.cx);
    cpu.dx = cpu.bp;
    work += 5;
    if (negative) {
        cpu.dx = f_neg16(cpu.dx);
        cpu.ax = f_neg16(cpu.ax);
        cpu.dx = f_sbb16(cpu.dx, 0);
        work += 3;
    }
    charge(work + 1);
    ret_near();
}

/* 6998 */
void native_apply_yz(void)
{
    work = 0;
    uint16_t m = cpu.di = ds_w(MATRIX);
    cpu.ax = ds_w(VY);
    imul((uint16_t)(m + 6));
    store(T1);
    cpu.ax = ds_w(VZ);
    imul((uint16_t)(m + 12));
    add_from(T1);
    scale_back();
    store(VX);
    cpu.ax = ds_w(VY);
    ds_set(T1, cpu.ax);
    imul((uint16_t)(m + 8));
    store(VY);
    cpu.ax = ds_w(VZ);
    imul((uint16_t)(m + 14));
    add_from(VY);
    scale_back();
    store(VY);
    cpu.ax = ds_w(T1);
    imul((uint16_t)(m + 10));
    store(T1);
    cpu.ax = ds_w(VZ);
    imul((uint16_t)(m + 16));
    add_from(T1);
    scale_back();
    store(VZ);
    charge(work + 12);
    ret_near();
}

/* 6A33 */
void native_apply_y(void)
{
    work = 0;
    uint16_t m = cpu.di = ds_w(MATRIX);
    static const struct { uint16_t col, to; } order[3] = {{6, VX}, {10, VZ}, {8, VY}};
    for (int i = 0; i < 3; i++) {
        cpu.ax = ds_w(VY);
        imul((uint16_t)(m + order[i].col));
        scale_back();
        store(order[i].to);
    }
    charge(work + 6);
    ret_near();
}

/* 72D7: one coordinate of the cut */
static void lerp(uint16_t a, uint16_t b)
{
    cpu.ax = f_sub16(ds_w(a), ds_w(b));
    f_imul16(ds_w(VY));
    for (int i = 0; i < 2; i++) {
        cpu.ax = f_shl16(cpu.ax, 1);
        cpu.dx = f_rcl16(cpu.dx, 1);
    }
    uint16_t t = cpu.ax;
    cpu.ax = cpu.dx;
    cpu.dx = t;
    cpu.ax = f_add16(cpu.ax, ds_w(b));
    ds_set(hi(a), cpu.dx);
    ds_set(a, cpu.ax);
    work += 11;
}

void native_clip_lerp(void)
{
    work = 0;
    cpu.dx = ds_w(VY);
    cpu.ax = f_xor16(cpu.ax, cpu.ax);
    for (int i = 0; i < 2; i++) {
        cpu.dx = f_sar16(cpu.dx, 1);
        cpu.ax = f_rcr16(cpu.ax, 1);
    }
    f_idiv16(ds_w(T1));
    store(VY);
    work += 7;
    lerp(W, T0);
    lerp(T2, VZ);
    charge(work + 1);
    ret_near();
}

/* D23C */
void native_limit_ease(void)
{
    int past_zero;
    cpu.ax = f_or16(cpu.ax, cpu.ax);
    if (!cpu.sf) {
        f_sub16(cpu.ax, cpu.bx);                        /* cmp ax,bx; jbe */
        if (!cpu.cf && !cpu.zf) { cpu.ax = cpu.bx; charge(1); }
        cpu.ax = f_sub16(cpu.ax, cpu.cx);
        past_zero = cpu.sf;
        charge(6);
    } else {
        cpu.bx = f_neg16(cpu.bx);
        f_sub16(cpu.ax, cpu.bx);                        /* cmp ax,bx; jge */
        if (cpu.sf != cpu.of) { cpu.ax = cpu.bx; charge(1); }
        cpu.ax = f_add16(cpu.ax, cpu.cx);
        past_zero = !cpu.sf;
        charge(7);
    }
    if (past_zero) { cpu.ax = f_xor16(cpu.ax, cpu.ax); charge(1); }
    charge(1);
    ret_near();
}

/* 7379..738E: BX = y on the screen, for z = CX and BP = -z */
static void project_y(void)
{
    f_sub16(cpu.bx, cpu.cx);
    work += 2;
    if (cpu.sf == cpu.of) { cpu.bx = ds_w(BOTTOM); work += 1; return; }
    f_sub16(cpu.bx, cpu.bp);
    work += 2;
    if (cpu.zf || cpu.sf != cpu.of) { cpu.bx = ds_w(TOP); work += 1; return; }
    uint16_t x = cpu.bx; cpu.bx = cpu.ax; cpu.ax = x;
    imul(SCALE_Y);
    f_idiv16(cpu.cx);
    x = cpu.bx; cpu.bx = cpu.ax; cpu.ax = x;
    cpu.bx = f_add16(cpu.bx, ds_w(CENTRE_Y));
    work += 4;
}

/* 738F..73C8: z = 0, an edge (or the centre) by the sign of each */
static uint16_t edge(uint16_t v, uint16_t below, uint16_t zero, uint16_t above)
{
    f_or16(v, v);
    work += 4;
    if (cpu.sf) { work -= 1; return ds_w(below); }
    return ds_w(cpu.zf ? zero : above);
}

/* 732F */
void native_project(void)
{
    work = 0;
    cpu.di = ds_w(POINTS);
    cpu.ax = rw(cpu.ds, cpu.di);
    cpu.bx = rw(cpu.ds, (uint16_t)(cpu.di + 2));
    cpu.cx = rw(cpu.ds, (uint16_t)(cpu.di + 4));
    ds_set(POINTS, f_add16(ds_w(POINTS), 6));
    work += 6;
    if (cpu.cx == 0) {
        cpu.ax = edge(cpu.ax, LEFT, CENTRE_X, RIGHT);
        cpu.bx = edge(cpu.bx, TOP, CENTRE_Y, BOTTOM);
        work += 1;                      /* the ret; edge() counted the movs */
        charge(work);
        ret_near();
        return;
    }
    cpu.bp = f_neg16(cpu.cx);
    f_sub16(cpu.ax, cpu.cx);
    work += 4;
    if (cpu.sf == cpu.of) {
        cpu.ax = ds_w(RIGHT);
        work += 1;
    } else {
        f_sub16(cpu.ax, cpu.bp);
        work += 2;
        if (cpu.zf || cpu.sf != cpu.of) {
            cpu.ax = ds_w(LEFT);
            work += 1;
        } else {
            imul(SCALE_X);
            f_idiv16(cpu.cx);
            cpu.ax = f_add16(cpu.ax, ds_w(CENTRE_X));
            work += 2;
        }
    }
    project_y();
    charge(work + 1);
    ret_near();
}

/* A185 */
void native_turn_towards(void)
{
    work = 0;
    cpu.ax = f_and16(cpu.ax, 0x7FF);
    cpu.cx = cpu.ax;
    cpu.cx = f_sub16(cpu.cx, cpu.bx);
    work += 4;
    if (!cpu.sf) {                      /* CX = -distance */
        f_sub16(cpu.cx, 0x400);
        work += 2;
        if (!cpu.zf && cpu.sf == cpu.of) {
            cpu.cx = f_neg16(cpu.cx);
            cpu.cx = f_and16(cpu.cx, 0x7FF);
            work += 2;
        }
        cpu.cx = f_neg16(cpu.cx);
        work += 2;
    } else {
        f_sub16(cpu.cx, 0xFC00);
        work += 2;
        if (cpu.sf != cpu.of) {
            cpu.cx = f_and16(cpu.cx, 0x7FF);
            cpu.cx = f_neg16(cpu.cx);
            work += 2;
        }
    }
    cpu.cx = f_sar16(cpu.cx, 3);
    cpu.dx = cpu.cx;
    cpu.dx = f_neg16(cpu.dx);
    cpu.ax = f_and16(cpu.ax, 0x7FF);
    cpu.bp = cpu.ax;
    cpu.ax = f_sub16(cpu.ax, cpu.bx);
    work += 7;
    if (cpu.zf) { charge(work + 1); ret_near(); return; }
    int back;                           /* the other way: BX - DX */
    work += 1;
    if (cpu.sf) {
        f_sub16(cpu.ax, 0xFC00);
        back = !cpu.zf && cpu.sf == cpu.of;
        work += 2 + !back;              /* jg, or jg and jmp */
    } else {
        f_sub16(cpu.ax, 0x400);
        back = !cpu.cf && !cpu.zf;
        work += 2;
    }
    f_sub16(cpu.ax, cpu.cx);
    work += 2;
    int step = cpu.sf != cpu.of;
    if (!step) {
        f_sub16(cpu.ax, cpu.dx);
        work += 2;
        step = !cpu.zf && cpu.sf == cpu.of;
    }
    if (step) {
        cpu.bx = back ? f_sub16(cpu.bx, cpu.dx) : f_add16(cpu.bx, cpu.dx);
        cpu.bx = f_and16(cpu.bx, 0x7FF);
        work += 2;
    } else {
        cpu.bx = cpu.bp;
        work += 1;
    }
    charge(work + 1);
    ret_near();
}
