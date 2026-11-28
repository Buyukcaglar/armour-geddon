/*
 * Runtime support for the recompiled blocks: the operations too large to
 * inline (multiply/divide, string instructions, BCD, flags image), interrupt
 * entry and the block dispatcher.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt.h"

Cpu cpu;
uint8_t mem[0x110000];
uint32_t rt_watch_lo, rt_watch_len;
void (*rt_watch)(uint32_t a, uint8_t old);

/* BIOS/DOS services live in F000:0000..03FF, one 4-byte IRET stub per vector,
 * so a program that chains to or far-calls a saved vector lands back here. */
#define STUB_SEG 0xF000u

volatile int rt_irq_line;
FILE *rt_trace;
static RtMissFn miss_handler;

/* ---- flags ------------------------------------------------------------------------- */
static uint16_t get_flags_of(const Cpu *c)
{
    return (uint16_t)(0x0002 | c->cf | c->pf << 2 | c->af << 4 | c->zf << 6 | c->sf << 7 |
                      c->tf << 8 | c->ifl << 9 | c->df << 10 | c->of << 11);
}

uint16_t get_flags(void)
{
    return get_flags_of(&cpu);
}

void set_flags(uint16_t f)
{
    cpu.cf = f & 1; cpu.pf = (f >> 2) & 1; cpu.af = (f >> 4) & 1; cpu.zf = (f >> 6) & 1;
    cpu.sf = (f >> 7) & 1; cpu.tf = (f >> 8) & 1; cpu.ifl = (f >> 9) & 1;
    cpu.df = (f >> 10) & 1; cpu.of = (f >> 11) & 1;
}

void pusha(void)
{
    uint16_t sp = cpu.sp;
    push16(cpu.ax); push16(cpu.cx); push16(cpu.dx); push16(cpu.bx);
    push16(sp); push16(cpu.bp); push16(cpu.si); push16(cpu.di);
}

void popa(void)
{
    cpu.di = pop16(); cpu.si = pop16(); cpu.bp = pop16(); cpu.sp += 2;
    cpu.bx = pop16(); cpu.dx = pop16(); cpu.cx = pop16(); cpu.ax = pop16();
}

/* ---- multiply / divide ----------------------------------------------------------- */
void f_mul8(uint8_t v)
{
    cpu.ax = (uint16_t)(cpu.al * v);
    cpu.cf = cpu.of = cpu.ah != 0;
}

void f_mul16(uint16_t v)
{
    uint32_t r = (uint32_t)cpu.ax * v;
    cpu.ax = (uint16_t)r; cpu.dx = (uint16_t)(r >> 16);
    cpu.cf = cpu.of = cpu.dx != 0;
}

void f_imul8(uint8_t v)
{
    int16_t r = (int16_t)((int8_t)cpu.al * (int8_t)v);
    cpu.ax = (uint16_t)r;
    cpu.cf = cpu.of = r != (int8_t)r;
}

void f_imul16(uint16_t v)
{
    int32_t r = (int32_t)(int16_t)cpu.ax * (int16_t)v;
    cpu.ax = (uint16_t)r; cpu.dx = (uint16_t)((uint32_t)r >> 16);
    cpu.cf = cpu.of = r != (int16_t)r;
}

uint16_t f_imul3(uint16_t a, uint16_t b)
{
    int32_t r = (int32_t)(int16_t)a * (int16_t)b;
    cpu.cf = cpu.of = r != (int16_t)r;
    return (uint16_t)r;
}

/* Divide error: INT 0 with IP pointing at the faulting instruction would need the
 * instruction start; the game installs no INT 0 handler, so treat it as fatal. */
static void divide_error(void)
{
    fprintf(stderr, "divide error at %04X:%04X\n", cpu.cs, cpu.ip);
    abort();
}

void f_div8(uint8_t v)
{
    if (!v) divide_error();
    uint16_t q = cpu.ax / v;
    if (q > 0xFF) divide_error();
    cpu.ah = (uint8_t)(cpu.ax % v); cpu.al = (uint8_t)q;
}

void f_div16(uint16_t v)
{
    uint32_t n = (uint32_t)cpu.dx << 16 | cpu.ax;
    if (!v) divide_error();
    uint32_t q = n / v;
    if (q > 0xFFFF) divide_error();
    cpu.dx = (uint16_t)(n % v); cpu.ax = (uint16_t)q;
}

void f_idiv8(uint8_t v)
{
    if (!v) divide_error();
    int16_t n = (int16_t)cpu.ax;
    int16_t q = (int16_t)(n / (int8_t)v);
    if (q != (int8_t)q) divide_error();
    cpu.ah = (uint8_t)(n % (int8_t)v); cpu.al = (uint8_t)q;
}

void f_idiv16(uint16_t v)
{
    if (!v) divide_error();
    int32_t n = (int32_t)((uint32_t)cpu.dx << 16 | cpu.ax);
    int32_t q = n / (int16_t)v;
    if (q != (int16_t)q) divide_error();
    cpu.dx = (uint16_t)(n % (int16_t)v); cpu.ax = (uint16_t)q;
}

/* ---- BCD ----------------------------------------------------------------------------- */
void f_aam(uint8_t base)
{
    if (!base) divide_error();
    cpu.ah = cpu.al / base; cpu.al = cpu.al % base;
    szp8(cpu.al);
}

void f_aad(uint8_t base)
{
    cpu.al = (uint8_t)(cpu.al + cpu.ah * base); cpu.ah = 0;
    szp8(cpu.al);
}

void f_daa(void)
{
    uint8_t al = cpu.al, cf = cpu.cf;
    if ((al & 0xF) > 9 || cpu.af) { cpu.al += 6; cpu.af = 1; } else cpu.af = 0;
    if (al > 0x99 || cf) { cpu.al += 0x60; cpu.cf = 1; } else cpu.cf = 0;
    szp8(cpu.al);
}

void f_das(void)
{
    uint8_t al = cpu.al, cf = cpu.cf;
    if ((al & 0xF) > 9 || cpu.af) { cpu.al -= 6; cpu.af = 1; } else cpu.af = 0;
    if (al > 0x99 || cf) { cpu.al -= 0x60; cpu.cf = 1; } else cpu.cf = 0;
    szp8(cpu.al);
}

void f_aaa(void)
{
    if ((cpu.al & 0xF) > 9 || cpu.af) { cpu.ax += 0x106; cpu.af = cpu.cf = 1; }
    else cpu.af = cpu.cf = 0;
    cpu.al &= 0xF;
}

void f_aas(void)
{
    if ((cpu.al & 0xF) > 9 || cpu.af) { cpu.ax -= 6; cpu.ah--; cpu.af = cpu.cf = 1; }
    else cpu.af = cpu.cf = 0;
    cpu.al &= 0xF;
}

void f_enter(uint16_t size, uint8_t level)
{
    level &= 31;
    push16(cpu.bp);
    uint16_t frame = cpu.sp;
    for (uint8_t i = 1; i < level; i++) { cpu.bp -= 2; push16(rw(cpu.ss, cpu.bp)); }
    if (level) push16(frame);
    cpu.bp = frame;
    cpu.sp -= size;
}

/* ---- string instructions --------------------------------------------------------- */
#define STEP(n) (cpu.df ? (uint16_t)-(n) : (uint16_t)(n))

/* REP prefix loop for instructions that don't test ZF. */
#define REP_LOOP(mode, body)                                                              \
    do {                                                                                  \
        if ((mode) == ONCE) { body; break; }                                              \
        while (cpu.cx) { body; cpu.cx--; }                                                \
    } while (0)

/* REPE/REPNE loop for CMPS/SCAS: REP (F3) repeats while equal, REPNE (F2) while not. */
#define REPZ_LOOP(mode, body)                                                             \
    do {                                                                                  \
        if ((mode) == ONCE) { body; break; }                                              \
        while (cpu.cx) { body; cpu.cx--; if (cpu.zf != ((mode) == REP)) break; }           \
    } while (0)

void str_movsb(int mode, uint16_t seg)
{
    REP_LOOP(mode, { wb(cpu.es, cpu.di, rb(seg, cpu.si)); cpu.si += STEP(1); cpu.di += STEP(1); });
}

void str_movsw(int mode, uint16_t seg)
{
    REP_LOOP(mode, { ww(cpu.es, cpu.di, rw(seg, cpu.si)); cpu.si += STEP(2); cpu.di += STEP(2); });
}

void str_stosb(int mode, uint16_t seg)
{
    (void)seg;
    REP_LOOP(mode, { wb(cpu.es, cpu.di, cpu.al); cpu.di += STEP(1); });
}

void str_stosw(int mode, uint16_t seg)
{
    (void)seg;
    REP_LOOP(mode, { ww(cpu.es, cpu.di, cpu.ax); cpu.di += STEP(2); });
}

void str_lodsb(int mode, uint16_t seg)
{
    REP_LOOP(mode, { cpu.al = rb(seg, cpu.si); cpu.si += STEP(1); });
}

void str_lodsw(int mode, uint16_t seg)
{
    REP_LOOP(mode, { cpu.ax = rw(seg, cpu.si); cpu.si += STEP(2); });
}

void str_cmpsb(int mode, uint16_t seg)
{
    REPZ_LOOP(mode, { f_sub8(rb(seg, cpu.si), rb(cpu.es, cpu.di)); cpu.si += STEP(1); cpu.di += STEP(1); });
}

void str_cmpsw(int mode, uint16_t seg)
{
    REPZ_LOOP(mode, { f_sub16(rw(seg, cpu.si), rw(cpu.es, cpu.di)); cpu.si += STEP(2); cpu.di += STEP(2); });
}

void str_scasb(int mode, uint16_t seg)
{
    (void)seg;
    REPZ_LOOP(mode, { f_sub8(cpu.al, rb(cpu.es, cpu.di)); cpu.di += STEP(1); });
}

void str_scasw(int mode, uint16_t seg)
{
    (void)seg;
    REPZ_LOOP(mode, { f_sub16(cpu.ax, rw(cpu.es, cpu.di)); cpu.di += STEP(2); });
}

/* ---- interrupts ------------------------------------------------------------------------ */
static int is_stub(uint16_t cs, uint16_t ip)
{
    return cs == STUB_SEG && ip < 0x400 && (ip & 3) == 0;
}

/* Enter interrupt vector n as the CPU would; cpu.cs:ip is the return address. */
static void enter_vector(uint8_t n)
{
    push16(get_flags());
    push16(cpu.cs);
    push16(cpu.ip);
    cpu.ifl = cpu.tf = 0;
    cpu.ip = rw(0, (uint16_t)(n * 4));
    cpu.cs = rw(0, (uint16_t)(n * 4 + 2));
}

void do_int(uint8_t n)
{
    if (rw(0, (uint16_t)(n * 4 + 2)) == STUB_SEG && rw(0, (uint16_t)(n * 4)) == n * 4) {
        bios_int(n);                    /* our own service: no stack frame needed */
        return;
    }
    enter_vector(n);
}

/* A far call/jump/chain into a BIOS stub: run the service, then IRET while keeping
 * the result flags (CF/ZF) the service produced, as INT 21h/16h callers expect. */
static void run_stub(void)
{
    uint8_t n = (uint8_t)(cpu.ip >> 2);
    bios_int(n);
    uint16_t cf = cpu.cf, zf = cpu.zf;
    cpu.ip = pop16();
    cpu.cs = pop16();
    set_flags((uint16_t)((pop16() & ~0x41u) | cf | zf << 6));
}

void do_hlt(void)
{
    /* With interrupts enabled, HLT just waits for the next IRQ; the platform's
     * timer raises one at the next dispatcher check, so nothing to do here. */
}

void rt_unsupported(int id)
{
    fprintf(stderr, "unsupported instruction #%d at %04X:%04X\n", id, cpu.cs, cpu.ip);
    abort();
}

void rt_set_miss_handler(RtMissFn fn)
{
    miss_handler = fn;
}

/* ---- dispatcher ------------------------------------------------------------------ */
static BlockFn search(const BlockEntry *t, unsigned n, uint32_t key)
{
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        uint32_t k = t[mid].key;
        if (k == key) return t[mid].fn;
        if (k < key) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

static BlockFn lookup(uint16_t cs, uint16_t ip)
{
    uint32_t key = (uint32_t)cs << 16 | ip;
    uint32_t lin = LIN(cs, ip);
    for (unsigned i = 0; i < rt_program->overlay_count; i++) {
        const Overlay *o = &rt_program->overlays[i];
        if (lin - o->base < o->size && !memcmp(mem + o->base, o->sig, sizeof o->sig))
            return search(o->blocks, o->count, key);
    }
    return search(rt_program->blocks, rt_program->count, key);
}

const Program *rt_program = &recomp_program_armour;

const Program *rt_find_program(const char *exe_path)
{
    static const Program *const all[] = {&recomp_program_armour, &recomp_program_film, &recomp_program_psyg};
    const char *base = exe_path;
    for (const char *p = exe_path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) {
        const char *a = all[i]->name, *b = base;
        while (*a && (*b & ~0x20) == *a) a++, b++;      /* case-insensitive, names are upper case */
        if (!*a && (!*b || *b == '.')) return all[i];
    }
    return NULL;
}

int rt_strict;
uint32_t rt_delay_cost;
int rt_interp_only;
uint64_t rt_interp_count;

static int interpreting;         /* the previous step was interpreted */

/* ---- coverage of interpreted code ------------------------------------------------- */
FILE *rt_coverage;
static uint16_t run_cs, run_ip, run_end;   /* the straight-line run being interpreted */
static int run_active;

/* Set of (address, code hash) already written; code loaded at run time can differ
 * at the same address (the sound drivers share one buffer). */
static int first_time(uint64_t key)
{
    enum { BITS = 18 };
    static uint64_t *set;
    static unsigned used;
    if (!set && !(set = calloc(1u << BITS, sizeof *set))) return 0;
    if (used >= (1u << BITS) / 2) return 0;    /* full: stop recording */
    key += 1;                                  /* 0 marks a free slot */
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> (64 - BITS));
    for (;; h = (h + 1) & ((1u << BITS) - 1)) {
        if (set[h] == key) return 0;
        if (!set[h]) { set[h] = key; used++; return 1; }
    }
}

static void flush_run(void)
{
    if (!run_active) return;
    run_active = 0;
    uint16_t len = (uint16_t)(run_end - run_ip);
    if (!len || len > 255) return;
    uint32_t h = 2166136261u;
    for (uint16_t i = 0; i < len; i++) h = (h ^ rb(run_cs, (uint16_t)(run_ip + i))) * 16777619u;
    if (!first_time((uint64_t)h << 32 | (uint32_t)run_cs << 16 | run_ip)) return;
    fprintf(rt_coverage, "%04X:%04X %u ", (uint16_t)(run_cs + 0x800), run_ip, len);
    for (uint16_t i = 0; i < len; i++) fprintf(rt_coverage, "%02x", rb(run_cs, (uint16_t)(run_ip + i)));
    fputc('\n', rt_coverage);
}

/* Reports the addresses where the interpreter takes over (the first 64), so
 * coverage gaps can be fed back into the lifter. */
static void note_miss(uint16_t cs, uint16_t ip)
{
    static uint32_t seen[64];
    static unsigned nseen;
    uint32_t key = (uint32_t)cs << 16 | ip;
    for (unsigned i = 0; i < nseen; i++) if (seen[i] == key) return;
    if (nseen == 64) return;
    seen[nseen++] = key;
    fprintf(stderr, "[interp] no recompiled block at %04X:%04X\n", cs, ip);
}

/* ---- profile: instructions per block ------------------------------------------------ */
FILE *rt_profile;
enum { PROFILE_BITS = 16 };
static struct { uint32_t key; uint64_t count, insns; } *profile;

static void profile_add(uint32_t key, uint64_t insns)
{
    if (!profile && !(profile = calloc(1u << PROFILE_BITS, sizeof *profile))) return;
    uint32_t h = (key * 2654435761u) >> (32 - PROFILE_BITS);
    for (unsigned n = 0; n < (1u << PROFILE_BITS); n++, h = (h + 1) & ((1u << PROFILE_BITS) - 1)) {
        if (profile[h].count && profile[h].key != key) continue;
        profile[h].key = key;
        profile[h].count++;
        profile[h].insns += insns;
        return;
    }
}

void rt_profile_write(void)
{
    if (!rt_profile || !profile) return;
    for (unsigned h = 0; h < (1u << PROFILE_BITS); h++)
        if (profile[h].count)
            fprintf(rt_profile, "%04X:%04X %llu %llu\n", (uint16_t)((profile[h].key >> 16) + 0x800),
                    (uint16_t)profile[h].key, (unsigned long long)profile[h].count,
                    (unsigned long long)profile[h].insns);
}

/* ---- hand-written replacements ----------------------------------------------------- */
int rt_natives = 1;
static uint8_t *verify_on;              /* per native: verify its calls */
static unsigned *verify_calls;
static uint8_t *skip_on;                /* per native: not used (AG_SKIP) */
static unsigned verify_limit = 1000;    /* calls checked per native (AG_VERIFY_CALLS) */

static const Native *find_native(uint16_t cs, uint16_t ip)
{
    uint32_t key = (uint32_t)cs << 16 | ip;
    for (unsigned i = 0; i < game_native_count; i++)    /* few entries: linear */
        if (game_natives[i].key == key && game_natives[i].program == rt_program && !(skip_on && skip_on[i]))
            return &game_natives[i];
    return NULL;
}

/* the natives named in a comma-separated list ("all" for every one) */
static uint8_t *name_set(const char *names)
{
    uint8_t *on = calloc(game_native_count + 1, 1);
    if (!on || !names) return on;
    for (unsigned i = 0; i < game_native_count; i++) {
        const char *n = game_natives[i].name, *p = names;
        size_t len = strlen(n);
        while (*p) {
            if (!strncmp(p, "all", 3) && (p[3] == ',' || !p[3])) on[i] = 1;
            if (!strncmp(p, n, len) && (p[len] == ',' || !p[len])) on[i] = 1;
            p = strchr(p, ',');
            if (!p) break;
            p++;
        }
    }
    return on;
}

void rt_set_verify(const char *names)
{
    verify_on = name_set(names);
    verify_calls = calloc(game_native_count + 1, sizeof *verify_calls);
    const char *limit = getenv("AG_VERIFY_CALLS");
    if (limit && atoi(limit) > 0) verify_limit = (unsigned)atoi(limit);
}

/* AG_SKIP: these natives are not used; the original runs instead (for bisecting) */
void rt_set_skip(const char *names) { skip_on = name_set(names); }

/* One step of the original code: a stub, a recompiled block or an interpreted
 * instruction; no interrupts and no natives. */
static int verifying;                   /* verify_native's buffers hold one comparison */

/* One block of the original, for a native that calls it (or is compared with it).
 * Probes run here as in rt_run: a native that draws an object calls the original
 * polygon routine, whose shapes enhanced mode must see (not inside a comparison,
 * where the original runs twice). */
static void step_original(void)
{
    if (is_stub(cpu.cs, cpu.ip)) { run_stub(); return; }
    if (game_native_count && !verifying) {
        const Native *nv = find_native(cpu.cs, cpu.ip);
        if (nv && nv->ret == RET_PROBE) nv->fn();
    }
    BlockFn fn = lookup(cpu.cs, cpu.ip);
    if (fn) fn();
    else interp_step();
}

uint64_t rt_deadline = UINT64_MAX;
void (*rt_deadline_hook)(void);

/* An interrupt that is due, as rt_run delivers it; 1 if one was */
static int deliver_irq(void)
{
    if (rt_irq_line && cpu.ifl && !cpu.irq_inhibit) {
        int v = pic_acknowledge();
        if (v >= 0) {
            do_int((uint8_t)v);
            return 1;
        }
    }
    cpu.irq_inhibit = 0;
    return 0;
}

/* The original from a native: interrupts go on as they would in the original (the
 * timer, the keyboard, the music), except inside a comparison, where both sides
 * run without them */
void rt_run_original(RetKind ret)
{
    uint16_t ret_ip = rw(cpu.ss, cpu.sp);
    uint16_t ret_cs = ret == RET_FAR ? rw(cpu.ss, (uint16_t)(cpu.sp + 2)) : cpu.cs;
    uint16_t sp0 = cpu.sp;
    step_original();                    /* leave the entry before testing for the return */
    while (!(cpu.cs == ret_cs && cpu.ip == ret_ip && (uint16_t)(cpu.sp - sp0) - 1u < 0x8000u)) {
        if (!verifying) {
            if (cpu.icount >= rt_deadline && rt_deadline_hook) rt_deadline_hook();
            if (deliver_irq()) continue;
        }
        step_original();
    }
}

static void report_regs(const char *tag, const Cpu *c)
{
    fprintf(stderr, "  %s AX=%04X BX=%04X CX=%04X DX=%04X SI=%04X DI=%04X BP=%04X SP=%04X DS=%04X ES=%04X "
            "SS=%04X CS:IP=%04X:%04X CF%d ZF%d SF%d OF%d PF%d AF%d DF%d IF%d\n", tag, c->ax, c->bx, c->cx,
            c->dx, c->si, c->di, c->bp, c->sp, c->ds, c->es, c->ss, c->cs, c->ip, c->cf, c->zf, c->sf, c->of,
            c->pf, c->af, c->df, c->ifl);
}

/* Runs the original and then the native from the same state and compares. The
 * native's result stays. Returns 0 if they agree. */
static int verify_native(const Native *nv)
{
    static uint8_t *mem0, *mem1;
    static void *pc0, *pc1;
    size_t ps = pc_state_size();
    if (!mem0) {
        mem0 = malloc(sizeof mem); mem1 = malloc(sizeof mem);
        pc0 = malloc(ps); pc1 = malloc(ps);
        if (!mem0 || !mem1 || !pc0 || !pc1) { fprintf(stderr, "verify: out of memory\n"); abort(); }
    }
    Cpu cpu0 = cpu, cpu1;
    memcpy(mem0, mem, sizeof mem);
    pc_state_save(pc0);

    uint16_t ret_ip = rw(cpu.ss, cpu.sp);
    uint16_t ret_cs = nv->ret == RET_FAR ? rw(cpu.ss, (uint16_t)(cpu.sp + 2)) : cpu.cs;
    uint16_t sp0 = cpu.sp;
    uint64_t limit = cpu.icount + 200000000u;
    cpu.ifl = 0;                        /* no interrupts inside the comparison */
    step_original();                    /* leave the entry before testing for the return */
    while (!(cpu.cs == ret_cs && cpu.ip == ret_ip && (uint16_t)(cpu.sp - sp0) - 1u < 0x8000u)) {
        if (cpu.icount > limit) {
            fprintf(stderr, "[verify] %s: the original did not return\n", nv->name);
            abort();
        }
        step_original();
    }
    cpu1 = cpu;
    cpu1.ifl = cpu0.ifl;
    memcpy(mem1, mem, sizeof mem);
    pc_state_save(pc1);

    cpu = cpu0;
    memcpy(mem, mem0, sizeof mem);
    pc_state_load(pc0);
    nv->fn();

    int bad = 0;
    const Cpu *a = &cpu1, *b = &cpu;
    if (a->ax != b->ax || a->bx != b->bx || a->cx != b->cx || a->dx != b->dx || a->si != b->si ||
        a->di != b->di || a->bp != b->bp || a->sp != b->sp || a->cs != b->cs || a->ds != b->ds ||
        a->es != b->es || a->ss != b->ss || a->ip != b->ip || get_flags_of(a) != get_flags_of(b))
        bad |= 1;
    /* the stack below SP is dead: pushes inside the original leave values there */
    uint32_t dead_hi = LIN(cpu.ss, cpu.sp), dead_lo = cpu.sp >= 0x200 ? dead_hi - 0x200 : LIN(cpu.ss, 0);
    memcpy(mem1 + dead_lo, mem + dead_lo, dead_hi - dead_lo);
    if (memcmp(mem1, mem, sizeof mem)) bad |= 2;
    pc_state_save(pc0);
    if (memcmp(pc1, pc0, ps)) bad |= 4;
    /* AG_VERIFY_TIME: also the instructions charged, which the real-time clock runs on
     * (a note, not a mismatch; the first few per call site) */
    static int time_notes;
    if (cpu1.icount != cpu.icount && getenv("AG_VERIFY_TIME") && time_notes < 40) {
        fprintf(stderr, "[verify] %s called from %04X:%04X: time original %lld, native %lld\n", nv->name,
                ret_cs, ret_ip, (long long)(cpu1.icount - cpu0.icount), (long long)(cpu.icount - cpu0.icount));
        time_notes++;
    }
    if (bad) {
        fprintf(stderr, "[verify] %s called from %04X:%04X: MISMATCH (%s%s%s)\n", nv->name, ret_cs, ret_ip,
                bad & 1 ? "registers " : "", bad & 2 ? "memory " : "", bad & 4 ? "vga/files" : "");
        if (bad & 1) { report_regs("original", &cpu1); report_regs("native  ", &cpu); }
        if (bad & 2) {
            int shown = 0;
            for (uint32_t i = 0; i < sizeof mem && shown < 8; i++)
                if (mem1[i] != mem[i]) {
                    uint32_t j = i;
                    while (j < sizeof mem && mem1[j] != mem[j]) j++;
                    fprintf(stderr, "  memory %05X-%05X: original %02X, native %02X\n", (unsigned)i,
                            (unsigned)j - 1, mem1[i], mem[i]);
                    shown++;
                    i = j;
                }
        }
    }
    return bad;
}

static void run_native(const Native *nv)
{
    unsigned i = (unsigned)(nv - game_natives);
    if (verify_on && verify_on[i] && verify_calls[i] < verify_limit && !verifying) {
        verifying = 1;
        if (!verify_native(nv) && verify_calls[i] == 0)
            fprintf(stderr, "[verify] %s matches the original\n", nv->name);
        verifying = 0;
        if (++verify_calls[i] == verify_limit)
            fprintf(stderr, "[verify] %s: %u calls checked\n", nv->name, verify_limit);
        return;
    }
    nv->fn();
}

void rt_call(RetKind ret)
{
    const Native *nv = rt_natives ? find_native(cpu.cs, cpu.ip) : NULL;
    if (nv && nv->ret != RET_PROBE) run_native(nv);
    else rt_run_original(ret);
}

/* Runs until icount reaches `until` or rt_stop() is called. */
static volatile int stop_requested;

void rt_stop(void) { stop_requested = 1; }

static void (*until_fn)(void);
static uint32_t until_key;

void rt_interpret_until(uint16_t cs, uint16_t ip, void (*fn)(void))
{
    until_fn = fn;
    until_key = (uint32_t)cs << 16 | ip;
}

int rt_run(uint64_t until)
{
    stop_requested = 0;
    rt_deadline = until;
    while (!stop_requested && cpu.icount < until) {
        if (deliver_irq()) continue;
        if (is_stub(cpu.cs, cpu.ip)) {
            run_stub();
            continue;
        }
        if (until_fn) {
            if (((uint32_t)cpu.cs << 16 | cpu.ip) == until_key) {
                void (*fn)(void) = until_fn;
                until_fn = NULL;
                fn();
            } else {
                interp_step();
            }
            continue;
        }
        if (game_native_count) {
            const Native *nv = find_native(cpu.cs, cpu.ip);
            if (nv && nv->ret == RET_PROBE) {
                nv->fn();
                if (stop_requested) break;      /* a probe that stops: before its block runs */
            }
            else if (nv && rt_natives) {
                if (rt_coverage) flush_run();
                interpreting = 0;
                run_native(nv);
                continue;
            }
        }
        BlockFn fn = lookup(cpu.cs, cpu.ip);
        if (rt_trace && fn) {   /* block starts only, also when interpreting */
            uint16_t r[14] = {cpu.cs, cpu.ip, cpu.ax, cpu.bx, cpu.cx, cpu.dx, cpu.si, cpu.di,
                              cpu.bp, cpu.sp, cpu.ds, cpu.es, cpu.ss, get_flags()};
            fwrite(r, sizeof r, 1, rt_trace);
        }
        if (rt_interp_only) fn = NULL;
        if (!fn) {
            if (miss_handler && miss_handler(cpu.cs, cpu.ip)) continue;
            if (rt_strict) {
                fprintf(stderr, "no recompiled block at %04X:%04X\n", cpu.cs, cpu.ip);
                return -1;
            }
            if (!interpreting) note_miss(cpu.cs, cpu.ip);
            interpreting = 1;
            if (rt_coverage && (!run_active || cpu.cs != run_cs || cpu.ip != run_end)) {
                flush_run();
                run_active = 1;
                run_cs = cpu.cs;
                run_ip = cpu.ip;
            }
            uint16_t cs = cpu.cs, next = interp_step();     /* one instruction, then look again */
            if (rt_coverage) {
                if (cs == run_cs) run_end = next;
                if (cpu.cs != cs || cpu.ip != next) flush_run();
            }
            rt_interp_count++;
            continue;
        }
        if (rt_coverage) flush_run();
        interpreting = 0;
        if (rt_profile) {
            uint64_t before = cpu.icount;
            uint32_t key = (uint32_t)cpu.cs << 16 | cpu.ip;
            fn();
            profile_add(key, cpu.icount - before);
            continue;
        }
        fn();
    }
    return 0;
}
