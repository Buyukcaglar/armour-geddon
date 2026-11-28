/*
 * Fallback interpreter: executes one real-mode 286 instruction at CS:IP.
 *
 * The dispatcher uses it when no recompiled block exists for an address (code that
 * neither static discovery nor emulator coverage reached), until execution enters
 * recompiled code again. It shares the flag and arithmetic helpers of rt.h, so it
 * behaves exactly like the generated code. Protected-mode and FPU instructions
 * are not needed by the game and stop the program.
 */
#include <stdio.h>
#include <stdlib.h>

#include "rt.h"

typedef struct {
    uint16_t seg;               /* effective segment (default or override) */
    int has_override;
    uint16_t override;
    int rep;                    /* 0, REP (F3), REPNE (F2) */
} Prefix;

typedef struct {
    int mod, reg, rm;
    uint16_t off, seg;          /* effective address when mod != 3 */
} ModRM;

static uint16_t ip;             /* fetch position; a jump sets it to the target */
static uint16_t fetch_end;      /* end of the bytes fetched: the fall-through address */

static uint8_t fetch8(void) { uint8_t v = rb(cpu.cs, ip++); fetch_end = ip; return v; }
static uint16_t fetch16(void) { uint16_t v = rw(cpu.cs, ip); ip += 2; fetch_end = ip; return v; }

static uint8_t *reg8(int r)
{
    static uint8_t *const regs[8] = {&cpu.al, &cpu.cl, &cpu.dl, &cpu.bl, &cpu.ah, &cpu.ch, &cpu.dh, &cpu.bh};
    return regs[r];
}

static uint16_t *reg16(int r)
{
    static uint16_t *const regs[8] = {&cpu.ax, &cpu.cx, &cpu.dx, &cpu.bx, &cpu.sp, &cpu.bp, &cpu.si, &cpu.di};
    return regs[r];
}

static uint16_t *sreg(int r)
{
    static uint16_t *const regs[4] = {&cpu.es, &cpu.cs, &cpu.ss, &cpu.ds};
    return regs[r & 3];
}

static ModRM modrm(const Prefix *p)
{
    ModRM m;
    uint8_t b = fetch8();
    m.mod = b >> 6; m.reg = (b >> 3) & 7; m.rm = b & 7;
    m.off = 0; m.seg = cpu.ds;
    if (m.mod == 3) return m;
    int ss = 0;
    switch (m.rm) {
    case 0: m.off = (uint16_t)(cpu.bx + cpu.si); break;
    case 1: m.off = (uint16_t)(cpu.bx + cpu.di); break;
    case 2: m.off = (uint16_t)(cpu.bp + cpu.si); ss = 1; break;
    case 3: m.off = (uint16_t)(cpu.bp + cpu.di); ss = 1; break;
    case 4: m.off = cpu.si; break;
    case 5: m.off = cpu.di; break;
    case 6: if (m.mod == 0) m.off = fetch16(); else { m.off = cpu.bp; ss = 1; } break;
    case 7: m.off = cpu.bx; break;
    }
    if (m.mod == 1) m.off = (uint16_t)(m.off + (int8_t)fetch8());
    else if (m.mod == 2) m.off = (uint16_t)(m.off + fetch16());
    m.seg = p->has_override ? p->override : ss ? cpu.ss : cpu.ds;
    return m;
}

static uint8_t get8(const ModRM *m) { return m->mod == 3 ? *reg8(m->rm) : rb(m->seg, m->off); }
static uint16_t get16(const ModRM *m) { return m->mod == 3 ? *reg16(m->rm) : rw(m->seg, m->off); }
static void put8(const ModRM *m, uint8_t v) { if (m->mod == 3) *reg8(m->rm) = v; else wb(m->seg, m->off, v); }
static void put16(const ModRM *m, uint16_t v) { if (m->mod == 3) *reg16(m->rm) = v; else ww(m->seg, m->off, v); }

static uint8_t alu8(int op, uint8_t a, uint8_t b)
{
    switch (op) {
    case 0: return f_add8(a, b);
    case 1: return f_or8(a, b);
    case 2: return f_adc8(a, b);
    case 3: return f_sbb8(a, b);
    case 4: return f_and8(a, b);
    case 5: return f_sub8(a, b);
    case 6: return f_xor8(a, b);
    default: f_sub8(a, b); return a;    /* CMP */
    }
}

static uint16_t alu16(int op, uint16_t a, uint16_t b)
{
    switch (op) {
    case 0: return f_add16(a, b);
    case 1: return f_or16(a, b);
    case 2: return f_adc16(a, b);
    case 3: return f_sbb16(a, b);
    case 4: return f_and16(a, b);
    case 5: return f_sub16(a, b);
    case 6: return f_xor16(a, b);
    default: f_sub16(a, b); return a;
    }
}

static uint8_t shift8(int op, uint8_t v, uint8_t n)
{
    switch (op) {
    case 0: return f_rol8(v, n);
    case 1: return f_ror8(v, n);
    case 2: return f_rcl8(v, n);
    case 3: return f_rcr8(v, n);
    case 4: case 6: return f_shl8(v, n);
    case 5: return f_shr8(v, n);
    default: return f_sar8(v, n);
    }
}

static uint16_t shift16(int op, uint16_t v, uint8_t n)
{
    switch (op) {
    case 0: return f_rol16(v, n);
    case 1: return f_ror16(v, n);
    case 2: return f_rcl16(v, n);
    case 3: return f_rcr16(v, n);
    case 4: case 6: return f_shl16(v, n);
    case 5: return f_shr16(v, n);
    default: return f_sar16(v, n);
    }
}

static int cond(int c)
{
    int r;
    switch (c >> 1) {
    case 0: r = cpu.of; break;
    case 1: r = cpu.cf; break;
    case 2: r = cpu.zf; break;
    case 3: r = cpu.cf || cpu.zf; break;
    case 4: r = cpu.sf; break;
    case 5: r = cpu.pf; break;
    case 6: r = cpu.sf != cpu.of; break;
    default: r = cpu.zf || cpu.sf != cpu.of; break;
    }
    return (c & 1) ? !r : r;
}

static void unsupported(uint8_t op)
{
    fprintf(stderr, "interpreter: unsupported opcode %02X at %04X:%04X\n", op, cpu.cs, cpu.ip);
    abort();
}

uint16_t interp_step(void)
{
    Prefix p = {0, 0, 0, 0};
    ip = cpu.ip;
    uint8_t op;
    for (;;) {                  /* prefixes */
        op = fetch8();
        if (op == 0x26) { p.has_override = 1; p.override = cpu.es; }
        else if (op == 0x2E) { p.has_override = 1; p.override = cpu.cs; }
        else if (op == 0x36) { p.has_override = 1; p.override = cpu.ss; }
        else if (op == 0x3E) { p.has_override = 1; p.override = cpu.ds; }
        else if (op == 0xF3) p.rep = REP;
        else if (op == 0xF2) p.rep = REPNE;
        else if (op != 0xF0) break;
    }
    uint16_t ds = p.has_override ? p.override : cpu.ds;
    cpu.icount++;
    ModRM m;
    if (op < 0x40 && (op & 7) < 6) {    /* ALU ops 00-3D */
        int alu = op >> 3;
        switch (op & 7) {
        case 0: m = modrm(&p); { uint8_t r = alu8(alu, get8(&m), *reg8(m.reg)); if (alu != 7) put8(&m, r); } break;
        case 1: m = modrm(&p); { uint16_t r = alu16(alu, get16(&m), *reg16(m.reg)); if (alu != 7) put16(&m, r); } break;
        case 2: m = modrm(&p); { uint8_t r = alu8(alu, *reg8(m.reg), get8(&m)); if (alu != 7) *reg8(m.reg) = r; } break;
        case 3: m = modrm(&p); { uint16_t r = alu16(alu, *reg16(m.reg), get16(&m)); if (alu != 7) *reg16(m.reg) = r; } break;
        case 4: { uint8_t r = alu8(alu, cpu.al, fetch8()); if (alu != 7) cpu.al = r; } break;
        case 5: { uint16_t r = alu16(alu, cpu.ax, fetch16()); if (alu != 7) cpu.ax = r; } break;
        }
        cpu.ip = ip;
        return fetch_end;
    }
    switch (op) {
    case 0x06: push16(cpu.es); break;
    case 0x07: cpu.es = pop16(); break;
    case 0x0E: push16(cpu.cs); break;
    case 0x16: push16(cpu.ss); break;
    case 0x17: cpu.ss = pop16(); cpu.irq_inhibit = 1; break;
    case 0x1E: push16(cpu.ds); break;
    case 0x1F: cpu.ds = pop16(); break;
    case 0x27: f_daa(); break;
    case 0x2F: f_das(); break;
    case 0x37: f_aaa(); break;
    case 0x3F: f_aas(); break;
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
        *reg16(op & 7) = f_inc16(*reg16(op & 7)); break;
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
        *reg16(op & 7) = f_dec16(*reg16(op & 7)); break;
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57:
        push16(*reg16(op & 7)); break;
    case 0x54: push16((uint16_t)(cpu.sp - 2)); break;     /* 286 pushes the new SP */
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
        *reg16(op & 7) = pop16(); break;
    case 0x60: pusha(); break;
    case 0x61: popa(); break;
    case 0x68: push16(fetch16()); break;
    case 0x69: m = modrm(&p); *reg16(m.reg) = f_imul3(get16(&m), fetch16()); break;
    case 0x6A: push16((uint16_t)(int8_t)fetch8()); break;
    case 0x6B: m = modrm(&p); { uint16_t v = get16(&m); *reg16(m.reg) = f_imul3(v, (uint16_t)(int8_t)fetch8()); } break;
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
        int8_t d = (int8_t)fetch8();
        if (cond(op & 15)) ip = (uint16_t)(ip + d);
        break;
    }
    case 0x80: case 0x82: m = modrm(&p); { uint8_t r = alu8(m.reg, get8(&m), fetch8()); if (m.reg != 7) put8(&m, r); } break;
    case 0x81: m = modrm(&p); { uint16_t r = alu16(m.reg, get16(&m), fetch16()); if (m.reg != 7) put16(&m, r); } break;
    case 0x83: m = modrm(&p); { uint16_t r = alu16(m.reg, get16(&m), (uint16_t)(int8_t)fetch8()); if (m.reg != 7) put16(&m, r); } break;
    case 0x84: m = modrm(&p); f_and8(get8(&m), *reg8(m.reg)); break;
    case 0x85: m = modrm(&p); f_and16(get16(&m), *reg16(m.reg)); break;
    case 0x86: m = modrm(&p); { uint8_t t = get8(&m); put8(&m, *reg8(m.reg)); *reg8(m.reg) = t; } break;
    case 0x87: m = modrm(&p); { uint16_t t = get16(&m); put16(&m, *reg16(m.reg)); *reg16(m.reg) = t; } break;
    case 0x88: m = modrm(&p); put8(&m, *reg8(m.reg)); break;
    case 0x89: m = modrm(&p); put16(&m, *reg16(m.reg)); break;
    case 0x8A: m = modrm(&p); *reg8(m.reg) = get8(&m); break;
    case 0x8B: m = modrm(&p); *reg16(m.reg) = get16(&m); break;
    case 0x8C: m = modrm(&p); put16(&m, *sreg(m.reg)); break;
    case 0x8D: m = modrm(&p); *reg16(m.reg) = m.off; break;
    case 0x8E: m = modrm(&p); *sreg(m.reg) = get16(&m); if ((m.reg & 3) == 2) cpu.irq_inhibit = 1; break;
    case 0x8F: m = modrm(&p); put16(&m, pop16()); break;
    case 0x90: break;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
        uint16_t t = cpu.ax; cpu.ax = *reg16(op & 7); *reg16(op & 7) = t; break;
    }
    case 0x98: cpu.ax = (uint16_t)(int16_t)(int8_t)cpu.al; break;
    case 0x99: cpu.dx = (cpu.ax & 0x8000) ? 0xFFFF : 0; break;
    case 0x9A: {
        uint16_t o = fetch16(), s = fetch16();
        push16(cpu.cs); push16(ip);
        cpu.cs = s; ip = o;
        break;
    }
    case 0x9B: break;
    case 0x9C: push16(get_flags()); break;
    case 0x9D: set_flags(pop16()); break;
    case 0x9E: set_flags((uint16_t)((get_flags() & 0xFF00) | cpu.ah)); break;
    case 0x9F: cpu.ah = (uint8_t)get_flags(); break;
    case 0xA0: cpu.al = rb(ds, fetch16()); break;
    case 0xA1: cpu.ax = rw(ds, fetch16()); break;
    case 0xA2: wb(ds, fetch16(), cpu.al); break;
    case 0xA3: ww(ds, fetch16(), cpu.ax); break;
    case 0xA4: str_movsb(p.rep ? REP : ONCE, ds); break;
    case 0xA5: str_movsw(p.rep ? REP : ONCE, ds); break;
    case 0xA6: str_cmpsb(p.rep ? p.rep : ONCE, ds); break;
    case 0xA7: str_cmpsw(p.rep ? p.rep : ONCE, ds); break;
    case 0xA8: f_and8(cpu.al, fetch8()); break;
    case 0xA9: f_and16(cpu.ax, fetch16()); break;
    case 0xAA: str_stosb(p.rep ? REP : ONCE, ds); break;
    case 0xAB: str_stosw(p.rep ? REP : ONCE, ds); break;
    case 0xAC: str_lodsb(p.rep ? REP : ONCE, ds); break;
    case 0xAD: str_lodsw(p.rep ? REP : ONCE, ds); break;
    case 0xAE: str_scasb(p.rep ? p.rep : ONCE, ds); break;
    case 0xAF: str_scasw(p.rep ? p.rep : ONCE, ds); break;
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        *reg8(op & 7) = fetch8(); break;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
        *reg16(op & 7) = fetch16(); break;
    case 0xC0: m = modrm(&p); { uint8_t v = get8(&m); put8(&m, shift8(m.reg, v, fetch8())); } break;
    case 0xC1: m = modrm(&p); { uint16_t v = get16(&m); put16(&m, shift16(m.reg, v, fetch8())); } break;
    case 0xC2: { uint16_t n = fetch16(); ip = pop16(); cpu.sp += n; break; }
    case 0xC3: ip = pop16(); break;
    case 0xC4: case 0xC5: {
        m = modrm(&p);
        *reg16(m.reg) = rw(m.seg, m.off);
        *(op == 0xC4 ? &cpu.es : &cpu.ds) = rw(m.seg, (uint16_t)(m.off + 2));
        break;
    }
    case 0xC6: m = modrm(&p); put8(&m, fetch8()); break;
    case 0xC7: m = modrm(&p); put16(&m, fetch16()); break;
    case 0xC8: { uint16_t n = fetch16(); f_enter(n, fetch8()); break; }
    case 0xC9: cpu.sp = cpu.bp; cpu.bp = pop16(); break;
    case 0xCA: { uint16_t n = fetch16(); ip = pop16(); cpu.cs = pop16(); cpu.sp += n; break; }
    case 0xCB: ip = pop16(); cpu.cs = pop16(); break;
    case 0xCC: cpu.ip = ip; do_int(3); return fetch_end;
    case 0xCD: { uint8_t n = fetch8(); cpu.ip = ip; do_int(n); return fetch_end; }
    case 0xCE: cpu.ip = ip; if (cpu.of) do_int(4); return fetch_end;
    case 0xCF: ip = pop16(); cpu.cs = pop16(); set_flags(pop16()); break;
    case 0xD0: m = modrm(&p); put8(&m, shift8(m.reg, get8(&m), 1)); break;
    case 0xD1: m = modrm(&p); put16(&m, shift16(m.reg, get16(&m), 1)); break;
    case 0xD2: m = modrm(&p); put8(&m, shift8(m.reg, get8(&m), cpu.cl)); break;
    case 0xD3: m = modrm(&p); put16(&m, shift16(m.reg, get16(&m), cpu.cl)); break;
    case 0xD4: f_aam(fetch8()); break;
    case 0xD5: f_aad(fetch8()); break;
    case 0xD6: cpu.al = cpu.cf ? 0xFF : 0; break;
    case 0xD7: cpu.al = rb(ds, (uint16_t)(cpu.bx + cpu.al)); break;
    case 0xE0: case 0xE1: case 0xE2: {
        int8_t d = (int8_t)fetch8();
        cpu.cx--;
        if ((uint16_t)(ip + d) == cpu.ip) cpu.icount += rt_delay_cost;    /* `loop $` */
        int take = cpu.cx != 0 && (op == 0xE2 || (op == 0xE1 ? cpu.zf : !cpu.zf));
        if (take) ip = (uint16_t)(ip + d);
        break;
    }
    case 0xE3: { int8_t d = (int8_t)fetch8(); if (!cpu.cx) ip = (uint16_t)(ip + d); break; }
    case 0xE4: cpu.al = port_in8(fetch8()); break;
    case 0xE5: cpu.ax = port_in16(fetch8()); break;
    case 0xE6: port_out8(fetch8(), cpu.al); break;
    case 0xE7: port_out16(fetch8(), cpu.ax); break;
    case 0xE8: { uint16_t d = fetch16(); push16(ip); ip = (uint16_t)(ip + d); break; }
    case 0xE9: { uint16_t d = fetch16(); ip = (uint16_t)(ip + d); break; }
    case 0xEA: { uint16_t o = fetch16(), s = fetch16(); cpu.cs = s; ip = o; break; }
    case 0xEB: { int8_t d = (int8_t)fetch8(); ip = (uint16_t)(ip + d); break; }
    case 0xEC: cpu.al = port_in8(cpu.dx); break;
    case 0xED: cpu.ax = port_in16(cpu.dx); break;
    case 0xEE: port_out8(cpu.dx, cpu.al); break;
    case 0xEF: port_out16(cpu.dx, cpu.ax); break;
    case 0xF4: cpu.ip = ip; do_hlt(); return fetch_end;
    case 0xF5: cpu.cf ^= 1; break;
    case 0xF6: m = modrm(&p); {
        uint8_t v = get8(&m);
        switch (m.reg) {
        case 0: case 1: f_and8(v, fetch8()); break;
        case 2: put8(&m, f_not8(v)); break;
        case 3: put8(&m, f_neg8(v)); break;
        case 4: f_mul8(v); break;
        case 5: f_imul8(v); break;
        case 6: f_div8(v); break;
        default: f_idiv8(v); break;
        }
        break;
    }
    case 0xF7: m = modrm(&p); {
        uint16_t v = get16(&m);
        switch (m.reg) {
        case 0: case 1: f_and16(v, fetch16()); break;
        case 2: put16(&m, f_not16(v)); break;
        case 3: put16(&m, f_neg16(v)); break;
        case 4: f_mul16(v); break;
        case 5: f_imul16(v); break;
        case 6: f_div16(v); break;
        default: f_idiv16(v); break;
        }
        break;
    }
    case 0xF8: cpu.cf = 0; break;
    case 0xF9: cpu.cf = 1; break;
    case 0xFA: cpu.ifl = 0; break;
    case 0xFB: cpu.ifl = 1; cpu.irq_inhibit = 1; break;
    case 0xFC: cpu.df = 0; break;
    case 0xFD: cpu.df = 1; break;
    case 0xFE: m = modrm(&p);
        if (m.reg == 0) put8(&m, f_inc8(get8(&m)));
        else if (m.reg == 1) put8(&m, f_dec8(get8(&m)));
        else unsupported(op);
        break;
    case 0xFF: m = modrm(&p);
        switch (m.reg) {
        case 0: put16(&m, f_inc16(get16(&m))); break;
        case 1: put16(&m, f_dec16(get16(&m))); break;
        case 2: { uint16_t t = get16(&m); push16(ip); ip = t; break; }
        case 3: {
            uint16_t o = rw(m.seg, m.off), s = rw(m.seg, (uint16_t)(m.off + 2));
            push16(cpu.cs); push16(ip);
            cpu.cs = s; ip = o;
            break;
        }
        case 4: ip = get16(&m); break;
        case 5: ip = rw(m.seg, m.off); cpu.cs = rw(m.seg, (uint16_t)(m.off + 2)); break;
        case 6: push16(get16(&m)); break;
        default: unsupported(op);
        }
        break;
    default:
        unsupported(op);
    }
    cpu.ip = ip;
    return fetch_end;
}
