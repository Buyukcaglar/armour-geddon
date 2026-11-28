/*
 * DOS and BIOS services for the recompiled program, a port of tools/emu/pcemu.py.
 * Only what Armour-Geddon uses is implemented; anything else is logged once.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#else
#include <dirent.h>
#endif

#include "../recomp/rt.h"
#include "gamefiles.h"
#include "mt32.h"
#include "opl.h"
#include "sb.h"
#include "pc.h"
#include "vga.h"

#define STUB_SEG 0xF000u
#define MAX_FILES 32
#define MAX_BLOCKS 1024
#define EMS_FRAME 0xE000u
#define EMS_PAGES 256u                  /* 4 MB */
#define EMS_HANDLES 32

typedef struct { uint8_t scan, ascii; } Key;

static char root_dir[512];
static VFile *files[MAX_FILES];         /* on disk or built in (gamefiles.h) */
static int file_is_ems[MAX_FILES];
static char file_path[MAX_FILES][800];  /* the host file of each handle, kept after closing */
static int file_read_only[MAX_FILES];
typedef struct { uint16_t seg, paras, reserve; } Block;
static Block blocks[MAX_BLOCKS];   /* reserve: see below */
static int nblocks;
/* Allocation plan (pc_set_alloc_plan): the n-th block allocated keeps at least plan[n]
 * paragraphs for itself even when shrunk, so the blocks after it land at the same
 * segments whatever their contents' sizes. */
static const uint16_t *alloc_plan;
static int alloc_plan_n, alloc_count, alloc_log;

void pc_set_alloc_plan(const uint16_t *paras, int n)
{
    alloc_plan = paras;
    alloc_plan_n = n;
}

static PcEntry entry;                   /* the unpacked program's start, when known */
static int have_entry;

void pc_set_entry(const PcEntry *e)
{
    have_entry = e != NULL;
    if (e) entry = *e;
}

static uint16_t block_span(int i)
{
    return blocks[i].paras > blocks[i].reserve ? blocks[i].paras : blocks[i].reserve;
}
static uint16_t dta_seg, dta_off;
static uint8_t key_queue[256];
static unsigned kq_head, kq_tail;
static Key bios_keys[64];
static unsigned bk_head, bk_tail;
static uint8_t port60;
static uint64_t ticks;
static int exit_code = -1;
static int in_stub;
static char exe_path[600];              /* the program pc_exec started */

typedef struct { int handle; unsigned page; } EmsMap;     /* what a physical page shows */
typedef struct {
    uint8_t **pages;
    unsigned count;
    int used, saved;
    EmsMap map[4];                      /* page map saved by function 47h */
} EmsHandle;
static EmsHandle ems[EMS_HANDLES];
static EmsMap ems_map[4] = {{-1, 0}, {-1, 0}, {-1, 0}, {-1, 0}};

static void note(const char *what, unsigned a, unsigned b)
{
    static char seen[64][32];
    static int n;
    char key[32];
    snprintf(key, sizeof key, "%s %02x %02x", what, a, b);
    for (int i = 0; i < n; i++)
        if (!strcmp(seen[i], key)) return;
    if (n < 64) strcpy(seen[n++], key);
    fprintf(stderr, "[pc] unhandled %s at %04X:%04X\n", key, cpu.cs, cpu.ip);
}

/* ---- scancodes -------------------------------------------------------------------- */
static uint8_t scan_ascii(uint8_t sc)
{
    static const char *rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
    static const uint8_t first[] = {0x10, 0x1E, 0x2C};
    switch (sc) {
    case 0x01: return 0x1B;
    case 0x0E: return 0x08;
    case 0x1C: return 0x0D;
    case 0x39: return ' ';
    case 0x0B: return '0';
    default: break;
    }
    if (sc >= 0x02 && sc <= 0x0A) return (uint8_t)('1' + sc - 0x02);
    for (int r = 0; r < 3; r++)
        if (sc >= first[r] && sc < first[r] + strlen(rows[r])) return (uint8_t)rows[r][sc - first[r]];
    return 0;
}

static void bios_key_in(uint8_t sc)
{
    if (sc & 0x80) return;
    Key k = {sc, scan_ascii(sc)};
    bios_keys[bk_tail++ % 64] = k;
}

void pc_key(uint8_t sc) { key_queue[kq_tail++ % 256] = sc; }
void pc_press(uint8_t sc) { pc_key(sc); pc_key((uint8_t)(sc | 0x80)); }
int pc_exited(void) { return exit_code; }

/* ---- mouse (INT 33h) -----------------------------------------------------------------
 * A two-button Microsoft mouse driver, present only once pc_mouse_enable(1) was called
 * (the emulator in tools/emu has none). Motion is counted in mickeys, 2 per 320x200
 * pixel (the game halves them); a press shows in the button status at least once even
 * if released before the program looks. */
typedef struct {
    int on;
    int mx, my;                         /* motion counters (INT 33h AX=0Bh) */
    int x, y;                           /* position, 0..639 x 0..199 */
    uint8_t held, latched;              /* bit 0 left, bit 1 right, bit 2 middle */
    uint16_t presses[3], releases[3];
} Mouse;
static Mouse mouse;

void pc_mouse_enable(int on) { mouse.on = on; }

void pc_mouse_move(int dx, int dy)
{
    mouse.mx += dx;
    mouse.my += dy;
    mouse.x += dx;
    mouse.y += dy / 2;
    mouse.x = mouse.x < 0 ? 0 : mouse.x > 639 ? 639 : mouse.x;
    mouse.y = mouse.y < 0 ? 0 : mouse.y > 199 ? 199 : mouse.y;
}

int pc_mouse_idle(void) { return !mouse.mx && !mouse.my; }

void pc_mouse_buttons(int buttons)
{
    for (int b = 0; b < 3; b++) {
        int was = mouse.held >> b & 1, now = buttons >> b & 1;
        if (now && !was) mouse.presses[b]++, mouse.latched |= (uint8_t)(1 << b);
        if (!now && was) mouse.releases[b]++;
    }
    mouse.held = (uint8_t)(buttons & 7);
}

static void int33(void)
{
    if (!mouse.on) {
        cpu.ax = 0;                     /* reset: no driver */
        return;
    }
    uint16_t b = cpu.bx < 3 ? cpu.bx : 0;
    switch (cpu.ax) {
    case 0x00:                          /* reset: installed, two buttons */
        mouse.mx = mouse.my = 0;
        mouse.latched = 0;
        cpu.ax = 0xFFFF;
        cpu.bx = 2;
        break;
    case 0x03:                          /* position and buttons */
        cpu.bx = (uint16_t)(mouse.held | mouse.latched);
        mouse.latched = 0;
        cpu.cx = (uint16_t)mouse.x;
        cpu.dx = (uint16_t)mouse.y;
        break;
    case 0x04: mouse.x = (int16_t)cpu.cx; mouse.y = (int16_t)cpu.dx; break;
    case 0x05: case 0x06:               /* press / release data of button BX */
        cpu.bx = cpu.ax == 5 ? mouse.presses[b] : mouse.releases[b];
        if (cpu.ax == 5) mouse.presses[b] = 0;
        else mouse.releases[b] = 0;
        cpu.ax = (uint16_t)(mouse.held | mouse.latched);
        mouse.latched = 0;
        cpu.cx = (uint16_t)mouse.x;
        cpu.dx = (uint16_t)mouse.y;
        break;
    case 0x0B:                          /* motion since the last call */
        cpu.cx = (uint16_t)mouse.mx;
        cpu.dx = (uint16_t)mouse.my;
        mouse.mx = mouse.my = 0;
        break;
    default: break;                     /* show, hide, ranges, sensitivity: nothing to do */
    }
}

/* ---- timing: PIC, PIT and the virtual clock ---------------------------------------
 * Slice mode (the default) reproduces tools/emu/pcemu.py: an interrupt after every
 * fixed slice of instructions, no PIC state. Real-time mode derives time from the
 * instruction count (cpu.icount / ips seconds): PIT channel 0 fires IRQ 0 at the
 * programmed rate, the PIC tracks request/in-service/mask, and the VGA beam
 * position follows the same clock (the game's timer is a raster interrupt). */
static int realtime;
static uint64_t ips = 20000000;         /* emulated instructions per second */
static uint8_t pic_irr, pic_isr, pic_imr;
static uint32_t pit_reload = 0x10000;   /* channel 0 count, 0 means 65536 */
static uint64_t pit_loaded;             /* virtual time the count was loaded */
static uint64_t pit_next;               /* virtual time of the next IRQ 0 */
static uint8_t pit_mode_access, pit_lo, pit_wflip, pit_rflip;
static uint16_t pit_latched;
static int pit_has_latch;
static uint64_t key_next;               /* earliest virtual time for the next scancode */
static struct {                         /* PIT channel 2 (speaker / delay loops), real time */
    uint16_t reload, latched;
    uint64_t loaded;
    uint8_t access, lo, wflip, rflip, has_latch;
} pit2 = {0xFFFF};
static uint32_t io_cost;                /* instructions per port access (ISA bus, ~1 us) */

uint64_t pc_vtime(void)
{
    return cpu.icount / ips * PIT_HZ + cpu.icount % ips * PIT_HZ / ips;
}

static uint64_t vtime_to_icount(uint64_t vt)
{
    return vt / PIT_HZ * ips + (vt % PIT_HZ * ips + PIT_HZ - 1) / PIT_HZ;
}

void pc_set_realtime(uint64_t instructions_per_second)
{
    realtime = 1;
    ips = instructions_per_second;
    opl_reset();
    sb_reset();
    rt_delay_cost = 15;                 /* a LOOP takes ~11-17 clocks on a 286/386 */
    io_cost = (uint32_t)(ips / 1000000);
    pit_loaded = pc_vtime();
    pit_next = pit_loaded + pit_reload;
}

static void pic_raise(int irq)
{
    pic_irr |= (uint8_t)(1 << irq);
    rt_irq_line = 1;
}

static void pic_eoi(void)
{
    for (int i = 0; i < 8; i++)
        if (pic_isr & (1 << i)) { pic_isr &= (uint8_t)~(1 << i); break; }
    if (pic_irr) rt_irq_line = 1;
}

int pic_acknowledge(void)
{
    uint8_t req = realtime ? (uint8_t)(pic_irr & ~pic_imr) : pic_irr;
    for (int i = 0; i < 8; i++) {
        if (realtime && (pic_isr & ((2 << i) - 1))) break;     /* same or higher priority in service */
        if (req & (1 << i)) {
            pic_irr &= (uint8_t)~(1 << i);
            if (realtime) pic_isr |= (uint8_t)(1 << i);
            rt_irq_line = pic_irr != 0;
            return 8 + i;
        }
    }
    rt_irq_line = 0;
    return -1;
}

void pc_tick(void)
{
    if (kq_head != kq_tail) {
        port60 = key_queue[kq_head++ % 256];
        pic_raise(1);
    } else {
        pic_raise(0);
    }
}

static int break_requested;

void pc_break(void)
{
    break_requested = 1;
    rt_stop();
}

/* Raises the timer, Sound Blaster and keyboard interrupts due now; returns the
 * virtual time of the next one, at most `vt` */
static uint64_t raise_due(uint64_t vt)
{
    uint64_t now = pc_vtime();
    if (now >= pit_next) {
        pic_raise(0);
        pit_next += pit_reload;
        if (pit_next <= now) pit_next = now + pit_reload;   /* fell behind: drop ticks */
    }
    if (now >= sb_irq_due()) {
        sb_irq_raised();
        pic_raise(SB_IRQ);
    }
    if (kq_head != kq_tail && now >= key_next && !(pic_irr & 2) && !(pic_isr & 2)) {
        port60 = key_queue[kq_head++ % 256];
        pic_raise(1);
        key_next = now + PIT_HZ / 500;
    }
    uint64_t until = vt < pit_next ? vt : pit_next;
    if (kq_head != kq_tail && key_next > now && key_next < until) until = key_next;
    if (sb_irq_due() < until) until = sb_irq_due();
    return until > now ? until : now + 1;
}

/* rt_deadline_hook while a native runs the original past the end of an rt_run */
static void realtime_deadline(void)
{
    rt_deadline = vtime_to_icount(raise_due(UINT64_MAX));
}

/* Runs the program up to virtual time `vt`, raising timer and keyboard interrupts
 * when they are due. Returns -1 if the program cannot continue, 1 if pc_break
 * stopped it early. */
int pc_run_until(uint64_t vt)
{
    rt_deadline_hook = realtime_deadline;
    while (pc_vtime() < vt && exit_code < 0) {
        if (rt_run(vtime_to_icount(raise_due(vt))) < 0) return -1;
        if (break_requested) {
            break_requested = 0;
            return 1;
        }
    }
    return exit_code < 0 ? 0 : -1;
}

/* ---- state for verification runs (rt.c) -------------------------------------------- */
typedef struct {
    Vga vga;
    long pos[MAX_FILES];                /* -1: not open */
    int is_ems[MAX_FILES];
    char path[MAX_FILES][800];          /* to reopen a file closed in between */
    int read_only[MAX_FILES];
    EmsMap ems_map[4];
    int ems_used[EMS_HANDLES];
    unsigned ems_count[EMS_HANDLES];
    Mouse mouse;                        /* press counts are cleared when read */
    Block blocks[MAX_BLOCKS];           /* DOS memory */
    int nblocks, alloc_count;
} PcState;

size_t pc_state_size(void)
{
    return sizeof(PcState);
}

void pc_state_save(void *buf)
{
    PcState *s = buf;
    s->vga = vga;
    memset(s->path, 0, sizeof s->path);     /* the state is compared byte for byte */
    for (int h = 0; h < MAX_FILES; h++) {
        s->pos[h] = files[h] ? vf_tell(files[h]) : -1;
        s->is_ems[h] = file_is_ems[h];
        s->read_only[h] = files[h] ? file_read_only[h] : 0;
        if (files[h]) snprintf(s->path[h], sizeof s->path[h], "%s", file_path[h]);
    }
    memcpy(s->ems_map, ems_map, sizeof ems_map);
    for (int h = 0; h < EMS_HANDLES; h++) {
        s->ems_used[h] = ems[h].used;
        s->ems_count[h] = ems[h].used ? ems[h].count : 0;
    }
    s->mouse = mouse;
    memcpy(s->blocks, blocks, sizeof blocks);
    s->nblocks = nblocks;
    s->alloc_count = alloc_count;
}

/* Restores what pc_state_save saw, the open files included: one opened in between
 * is closed again, one closed in between is reopened at its position (what was
 * written to files stays written), and EMS handles allocated in between are freed,
 * those freed in between allocated again (with their pages blank). EMS pages changed
 * while mapped out are not restored. */
void pc_state_load(const void *buf)
{
    const PcState *s = buf;
    vga = s->vga;
    for (int h = 0; h < MAX_FILES; h++) {
        if (files[h] && s->pos[h] < 0) { vf_close(files[h]); files[h] = NULL; }
        if (!files[h] && s->pos[h] >= 0) {
            files[h] = vf_open(s->path[h], s->read_only[h] ? "rb" : "r+b");
            if (!files[h]) { fprintf(stderr, "pc_state_load: cannot reopen %s\n", s->path[h]); abort(); }
            snprintf(file_path[h], sizeof file_path[h], "%s", s->path[h]);
            file_read_only[h] = s->read_only[h];
        }
        if (files[h]) vf_seek(files[h], s->pos[h], SEEK_SET);
        file_is_ems[h] = s->is_ems[h];
    }
    memcpy(ems_map, s->ems_map, sizeof ems_map);
    mouse = s->mouse;
    memcpy(blocks, s->blocks, sizeof blocks);
    nblocks = s->nblocks;
    alloc_count = s->alloc_count;
    for (int h = 0; h < EMS_HANDLES; h++) {
        if (ems[h].used && !s->ems_used[h]) {       /* allocated in between: freed again */
            for (unsigned i = 0; i < ems[h].count; i++) free(ems[h].pages[i]);
            free(ems[h].pages);
            memset(&ems[h], 0, sizeof ems[h]);
        }
        if (!ems[h].used && s->ems_used[h]) {       /* freed in between: back, but blank */
            unsigned n = s->ems_count[h];
            ems[h].used = 1;
            ems[h].count = n;
            ems[h].pages = calloc(n ? n : 1, sizeof(uint8_t *));
            for (unsigned i = 0; i < n; i++) ems[h].pages[i] = calloc(1, 0x4000);
        }
    }
}

size_t pc_audio_take(int16_t *out, size_t max)
{
    uint64_t first;
    size_t n = opl_take(pc_vtime(), out, max, &first);
    sb_mix(first, out, n);
    mt32_mix(first, out, n);
    return n;
}

static uint8_t pit_read(void)
{
    if (!realtime) {                    /* slice mode: the emulator's falling counter */
        static uint16_t fake;
        fake -= 37;
        return (uint8_t)fake;
    }
    if (!pit_has_latch) {
        uint64_t elapsed = pc_vtime() - pit_loaded;
        pit_latched = (uint16_t)(pit_reload - elapsed % pit_reload);
        pit_has_latch = 1;
        pit_rflip = 0;
    }
    uint8_t v = pit_rflip ? (uint8_t)(pit_latched >> 8) : (uint8_t)pit_latched;
    if ((pit_mode_access & 3) != 3 || (pit_rflip ^= 1) == 0) pit_has_latch = 0;
    return v;
}

/* Channel 2 counts down from its reload value (by 1 per clock, any mode) */
static uint16_t pit2_count(void)
{
    uint64_t n = pit2.reload ? pit2.reload : 0x10000;
    return (uint16_t)(n - (pc_vtime() - pit2.loaded) % n);
}

static uint8_t pit2_read(void)
{
    if (!pit2.has_latch) {
        pit2.latched = pit2_count();
        pit2.has_latch = 1;
        pit2.rflip = 0;
    }
    uint8_t v = pit2.rflip ? (uint8_t)(pit2.latched >> 8) : (uint8_t)pit2.latched;
    if ((pit2.access & 3) != 3 || (pit2.rflip ^= 1) == 0) pit2.has_latch = 0;
    return v;
}

static void pit2_write(uint8_t v)
{
    if (pit2.access == 3 && !pit2.wflip) { pit2.lo = v; pit2.wflip = 1; return; }
    pit2.reload = pit2.access == 3 ? (uint16_t)(pit2.lo | v << 8) : pit2.access == 2 ? (uint16_t)(v << 8) : v;
    pit2.wflip = 0;
    pit2.loaded = pc_vtime();
}

static void pit_control(uint8_t v)
{
    if ((v >> 6) == 2) {
        if (((v >> 4) & 3) == 0) {
            pit2.latched = pit2_count();
            pit2.has_latch = 1;
            pit2.rflip = 0;
        } else {
            pit2.access = (uint8_t)((v >> 4) & 3);
            pit2.wflip = 0;
        }
        return;
    }
    if (v >> 6) return;                 /* channel 1 (DRAM refresh) is not used */
    if (((v >> 4) & 3) == 0) {          /* counter latch command */
        uint64_t elapsed = pc_vtime() - pit_loaded;
        pit_latched = (uint16_t)(pit_reload - elapsed % pit_reload);
        pit_has_latch = 1;
        pit_rflip = 0;
        return;
    }
    pit_mode_access = (uint8_t)((v >> 4) & 3);
    pit_wflip = 0;
}

static void pit_write(uint8_t v)
{
    if (pit_mode_access == 3 && !pit_wflip) { pit_lo = v; pit_wflip = 1; return; }
    uint16_t count = pit_mode_access == 3 ? (uint16_t)(pit_lo | v << 8)
                   : pit_mode_access == 2 ? (uint16_t)(v << 8) : v;
    pit_wflip = 0;
    pit_reload = count ? count : 0x10000;
    pit_loaded = pc_vtime();
    pit_next = pit_loaded + pit_reload;
    /* pc_run_until chose how far to run from the old count: let it look again (the
     * EGA cockpit's palette split reprograms the timer from its own interrupt) */
    if (realtime) rt_stop();
}

/* ---- serial ports ------------------------------------------------------------------ */
/* COM1 (3F8h) and COM2 (2F8h) with nothing plugged in: no byte ever arrives, the
 * transmitter is always empty, no modem lines are up and no interrupt is pending. The
 * link play code (MISC screen, "STAND-BY") then sees a silent line instead of the FFh
 * an absent port returns, which it would take for received packets. Written registers
 * read back where a real 8250/16450 keeps them (IER, LCR, MCR, scratch). */
static uint8_t uart_reg[2][8];

static int uart_port(uint16_t port) { return (port & 0xFFF8) == 0x3F8 ? 0 : (port & 0xFFF8) == 0x2F8 ? 1 : -1; }

static uint8_t uart_in(int u, unsigned r)
{
    switch (r) {
    case 0: return (uart_reg[u][3] & 0x80) ? uart_reg[u][0] : 0;   /* divisor or no data */
    case 1: return uart_reg[u][1];
    case 2: return 0x01;                /* no interrupt pending */
    case 5: return 0x60;                /* transmitter empty, nothing received */
    case 6: return 0x00;                /* no CTS, DSR, RI or DCD */
    default: return uart_reg[u][r];
    }
}

/* ---- ports ------------------------------------------------------------------------- */
uint8_t port_in8(uint16_t port)
{
    static uint8_t port61;
    cpu.icount += io_cost;
    if (port >= 0x3B0 && port <= 0x3DF)
        return port == 0x3DA && realtime ? vga_status(pc_vtime()) : vga_port_in(port);
    switch (port) {
    case 0x60: return port60;
    case 0x61: return port61 ^= 0x20;          /* refresh bit toggles on every read */
    case 0x64: return 0x14;
    case 0x40: return pit_read();
    case 0x42: return realtime ? pit2_read() : pit_read();
    case 0x21: return realtime ? pic_imr : 0;
    case 0x3F8: case 0x3F9: case 0x3FA: case 0x3FB: case 0x3FC: case 0x3FD: case 0x3FE: case 0x3FF:
    case 0x2F8: case 0x2F9: case 0x2FA: case 0x2FB: case 0x2FC: case 0x2FD: case 0x2FE: case 0x2FF:
        return uart_in(uart_port(port), port & 7);
    case 0x330: case 0x331:             /* MPU-401 (Roland) */
        if (realtime) return mt32_read(port, pc_vtime());
        note("in", port >> 8, port & 0xFF);
        return 0xFF;
    case 0x388: case 0x389:
    case SB_BASE: case SB_BASE + 1: case SB_BASE + 2: case SB_BASE + 3:
    case SB_BASE + 8: case SB_BASE + 9:
        if (realtime) return opl_read(port, pc_vtime());
        note("in", port >> 8, port & 0xFF);
        return 0xFF;
    default:
        if (realtime && port >= SB_BASE + 4 && port <= SB_BASE + 0xF) return sb_in(port, pc_vtime());
        if (realtime && (port < 0x10 || (port >= 0x81 && port <= 0x87))) return dma_in(port);
        note("in", port >> 8, port & 0xFF);
        return 0xFF;
    }
}

void port_out8(uint16_t port, uint8_t v)
{
    cpu.icount += io_cost;
    if (port >= 0x3B0 && port <= 0x3DF) {
        if (realtime && (port == 0x3C9 || port == 0x3C8)) vga_beam(pc_vtime());
        vga_port_out(port, v);
        return;
    }
    switch (port) {
    case 0x20: if (realtime && v == 0x20) pic_eoi(); return;
    case 0x21: if (realtime) pic_imr = v; return;
    case 0x43: if (realtime) pit_control(v); return;
    case 0x40: if (realtime) pit_write(v); return;
    case 0x42: if (realtime) pit2_write(v); return;
    case 0x41: case 0x61: return;
    case 0x3F8: case 0x3F9: case 0x3FA: case 0x3FB: case 0x3FC: case 0x3FD: case 0x3FE: case 0x3FF:
    case 0x2F8: case 0x2F9: case 0x2FA: case 0x2FB: case 0x2FC: case 0x2FD: case 0x2FE: case 0x2FF:
        uart_reg[uart_port(port)][port & 7] = v;    /* sent bytes go nowhere */
        return;
    case 0x330: case 0x331:
        if (realtime) { mt32_write(port, v, pc_vtime()); return; }
        note("out", port >> 8, port & 0xFF);
        return;
    case 0x388: case 0x389:
    case SB_BASE: case SB_BASE + 1: case SB_BASE + 2: case SB_BASE + 3:
    case SB_BASE + 8: case SB_BASE + 9:
        if (realtime) { opl_write(port, v, pc_vtime()); return; }
        note("out", port >> 8, port & 0xFF);
        return;
    default:
        if (realtime && port >= SB_BASE + 4 && port <= SB_BASE + 0xF) {
            if (sb_out(port, v, pc_vtime())) pic_raise(SB_IRQ);
            return;
        }
        if (realtime && (port < 0x10 || (port >= 0x81 && port <= 0x87))) { dma_out(port, v); return; }
        note("out", port >> 8, port & 0xFF);
    }
}

/* ---- helpers ---------------------------------------------------------------------- */
static void ok(void) { cpu.cf = 0; }
static void ok_ax(uint16_t ax) { cpu.ax = ax; cpu.cf = 0; }
static void err(uint16_t code) { cpu.ax = code; cpu.cf = 1; }

static void asciiz(uint16_t seg, uint16_t off, char *out, size_t n)
{
    size_t i = 0;
    for (; i + 1 < n; i++) {
        char c = (char)rb(seg, (uint16_t)(off + i));
        if (!c) break;
        out[i] = c;
    }
    out[i] = 0;
}

/* DOS name -> host path; tries the name as given, upper case and lower case so the
 * lookup also works on case-sensitive file systems. Opened for reading, a file not in
 * the folder is the built-in one of that name, if there is one (gamefiles.h). */
static VFile *host_open(const char *dosname, const char *how, char *found, size_t found_size)
{
    const char *p = strrchr(dosname, ':');
    p = p ? p + 1 : dosname;
    while (*p == '\\' || *p == '/') p++;
    char name[256], path[800];
    snprintf(name, sizeof name, "%s", p);
    for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
    for (int variant = 0; variant < 3; variant++) {
        for (char *c = name; *c; c++)
            if (variant == 1) *c = (char)toupper((unsigned char)*c);
            else if (variant == 2) *c = (char)tolower((unsigned char)*c);
        snprintf(path, sizeof path, "%s/%s", root_dir, name);
        VFile *f = vf_open_host(path, how);
        if (f) { if (found) snprintf(found, found_size, "%s", path); return f; }
    }
    const GameFile *g = strcmp(how, "rb") ? NULL : game_file_find(name);
    if (!g) return NULL;
    snprintf(path, sizeof path, "%s/%s", root_dir, g->name);   /* where it goes if written to */
    if (found) snprintf(found, found_size, "%s", path);
    return vf_open_builtin(g, path);
}

/* ---- directory search (INT 21h AH=4Eh/4Fh) -------------------------------------------
 * As DOS does, find-first writes the search into the DTA's reserved bytes (+01 the
 * 11-character template, +0C the attributes, +0D the number of matches returned) and
 * find-next continues from there, so no state is kept outside the program's memory.
 * The game folder is read sorted by name; only regular files with 8.3 names are seen,
 * in upper case. */
typedef struct { char name[13]; uint32_t size; time_t mtime; } DirEntry;

static int entry_cmp(const void *a, const void *b)
{
    return strcmp(((const DirEntry *)a)->name, ((const DirEntry *)b)->name);
}

/* "name.ext" -> the 11-character DOS form, 0 if it is not a valid 8.3 name */
static int dos_name11(const char *name, char out[11])
{
    memset(out, ' ', 11);
    const char *dot = strchr(name, '.');
    size_t base = dot ? (size_t)(dot - name) : strlen(name);
    size_t ext = dot ? strlen(dot + 1) : 0;
    if (base == 0 || base > 8 || ext > 3 || (dot && strchr(dot + 1, '.'))) return 0;
    for (size_t i = 0; i < base; i++) out[i] = (char)toupper((unsigned char)name[i]);
    for (size_t i = 0; i < ext; i++) out[8 + i] = (char)toupper((unsigned char)dot[1 + i]);
    return 1;
}

/* A DOS pattern ("*.SAV", "A:\\GAME??.*") -> its template: * fills the field with ? */
static void dos_template(const char *pattern, char t[11])
{
    const char *p = pattern;
    for (const char *c = pattern; *c; c++) if (*c == '\\' || *c == '/' || *c == ':') p = c + 1;
    memset(t, ' ', 11);
    int field = 0, n = 0;
    for (; *p; p++) {
        if (*p == '.') { field = 8; n = 0; continue; }
        int width = field ? 3 : 8;
        if (*p == '*') { while (n < width) t[field + n++] = '?'; continue; }
        if (n < width) t[field + n++] = (char)toupper((unsigned char)*p);
    }
}

static int template_match(const char *t, const char *n11)
{
    for (int i = 0; i < 11; i++)
        if (t[i] != '?' && t[i] != n11[i]) return 0;
    return 1;
}

static int list_dir(DirEntry *out, int max)
{
    int n = 0;
#ifdef _WIN32
    char pattern[800];
    snprintf(pattern, sizeof pattern, "%s/*", root_dir);
    struct _finddata_t fd;
    intptr_t h = _findfirst(pattern, &fd);
    if (h == -1) return 0;
    do {
        char n11[11];
        if (fd.attrib & _A_SUBDIR || !dos_name11(fd.name, n11) || n >= max) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", fd.name);
        out[n].size = (uint32_t)fd.size;
        out[n].mtime = fd.time_write;
        n++;
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
#else
    DIR *d = opendir(root_dir);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        char n11[11], path[800];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", root_dir, e->d_name);
        if (!dos_name11(e->d_name, n11) || stat(path, &st) || !S_ISREG(st.st_mode) || n >= max) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        out[n].size = (uint32_t)st.st_size;
        out[n].mtime = st.st_mtime;
        n++;
    }
    closedir(d);
#endif
    for (int i = 0; i < n; i++)
        for (char *c = out[i].name; *c; c++) *c = (char)toupper((unsigned char)*c);
    int on_disk = n;
    for (const GameFile *g = game_files; g->name && n < max; g++) {      /* the built-in ones */
        int found = 0;
        for (int i = 0; i < on_disk && !found; i++) found = !strcmp(out[i].name, g->name);
        if (found) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", g->name);
        out[n].size = (uint32_t)g->size;
        out[n].mtime = 717897600;       /* 1 October 1992 */
        n++;
    }
    qsort(out, (size_t)n, sizeof *out, entry_cmp);
    return n;
}

/* Fills the DTA with the next match of the search it holds; CF and AX=12h at the end */
static void find_next(void)
{
    static DirEntry entries[512];
    char t[11];
    for (int i = 0; i < 11; i++) t[i] = (char)rb(dta_seg, (uint16_t)(dta_off + 1 + i));
    uint16_t skip = rw(dta_seg, (uint16_t)(dta_off + 0x0D));
    int n = list_dir(entries, 512);
    for (int i = 0, seen = 0; i < n; i++) {
        char n11[11];
        dos_name11(entries[i].name, n11);
        if (!template_match(t, n11) || seen++ < skip) continue;
        ww(dta_seg, (uint16_t)(dta_off + 0x0D), (uint16_t)(skip + 1));
        struct tm *tm = localtime(&entries[i].mtime);
        uint16_t time = tm ? (uint16_t)(tm->tm_hour << 11 | tm->tm_min << 5 | tm->tm_sec / 2) : 0;
        uint16_t date = tm ? (uint16_t)((tm->tm_year - 80) << 9 | (tm->tm_mon + 1) << 5 | tm->tm_mday) : 0;
        wb(dta_seg, (uint16_t)(dta_off + 0x15), 0x20);          /* archive */
        ww(dta_seg, (uint16_t)(dta_off + 0x16), time);
        ww(dta_seg, (uint16_t)(dta_off + 0x18), date);
        ww(dta_seg, (uint16_t)(dta_off + 0x1A), (uint16_t)entries[i].size);
        ww(dta_seg, (uint16_t)(dta_off + 0x1C), (uint16_t)(entries[i].size >> 16));
        for (int k = 0; k < 13; k++)
            wb(dta_seg, (uint16_t)(dta_off + 0x1E + k), (uint8_t)entries[i].name[k]);
        ok_ax(0);
        return;
    }
    err(0x12);                          /* no more files */
}

static void find_first(void)
{
    char pattern[128], t[11];
    asciiz(cpu.ds, cpu.dx, pattern, sizeof pattern);
    dos_template(pattern, t);
    wb(dta_seg, dta_off, 3);            /* drive C: */
    for (int i = 0; i < 11; i++) wb(dta_seg, (uint16_t)(dta_off + 1 + i), (uint8_t)t[i]);
    wb(dta_seg, (uint16_t)(dta_off + 0x0C), cpu.cl);
    ww(dta_seg, (uint16_t)(dta_off + 0x0D), 0);
    find_next();
}

static int new_handle(void)
{
    for (int h = 5; h < MAX_FILES; h++)
        if (!files[h] && !file_is_ems[h]) return h;
    return -1;
}

/* ---- memory allocation ------------------------------------------------------------- */
static int block_cmp(const void *a, const void *b)
{
    return (int)((const uint16_t *)a)[0] - (int)((const uint16_t *)b)[0];
}

static void mem_alloc(uint16_t paras)
{
    qsort(blocks, (size_t)nblocks, sizeof blocks[0], block_cmp);
    long cur = PSP_SEG;                 /* first fit after the program, 1 paragraph per MCB */
    for (int i = 0; i < nblocks; i++) {
        if ((long)blocks[i].seg - cur >= (long)paras + 1 && cur > (long)PSP_SEG) break;
        long end = (long)blocks[i].seg + block_span(i) + 1;
        if (end > cur) cur = end;
    }
    if ((long)MEM_TOP - cur >= (long)paras && nblocks < MAX_BLOCKS) {
        blocks[nblocks].seg = (uint16_t)cur;
        blocks[nblocks].reserve = alloc_count < alloc_plan_n ? alloc_plan[alloc_count] : 0;
        blocks[nblocks++].paras = paras;
        alloc_count++;
        ok_ax((uint16_t)cur);
        return;
    }
    cpu.bx = (uint16_t)(MEM_TOP > cur ? MEM_TOP - cur : 0);
    err(8);
}

static int find_block(uint16_t seg)
{
    for (int i = 0; i < nblocks; i++)
        if (blocks[i].seg == seg) return i;
    return -1;
}

/* ---- INT 21h ------------------------------------------------------------------------ */
static int wait_key(Key *k)
{
    if (bk_head != bk_tail) { *k = bios_keys[bk_head++ % 64]; return 1; }
    if (in_stub) { k->scan = k->ascii = 0; return 1; }    /* can't block in a far-called stub */
    cpu.ip -= 2;                                            /* re-execute the INT */
    return 0;
}

static void int21(void)
{
    uint8_t ah = cpu.ah;
    char name[256];
    Key k;
    switch (ah) {
    case 0x09: {
        char s[2048];
        size_t i = 0;
        while (i < sizeof s - 1) {
            char c = (char)rb(cpu.ds, (uint16_t)(cpu.dx + i));
            if (c == '$') break;
            s[i++] = c;
        }
        s[i] = 0;
        fprintf(stderr, "[dos] %s\n", s);
        break;
    }
    case 0x02: break;
    case 0x01: case 0x07: case 0x08:
        if (wait_key(&k)) cpu.ax = (uint16_t)(ah << 8 | k.ascii);
        break;
    case 0x0B: cpu.ax = (uint16_t)(ah << 8); break;
    case 0x06: cpu.zf = 1; cpu.ax = (uint16_t)(ah << 8); break;
    case 0x0E: cpu.ax = (uint16_t)(ah << 8 | 3); break;
    case 0x19: cpu.ax = (uint16_t)(ah << 8 | 2); break;
    case 0x1A: dta_seg = cpu.ds; dta_off = cpu.dx; break;
    case 0x2F: cpu.es = dta_seg; cpu.bx = dta_off; break;
    case 0x25: ww(0, (uint16_t)(cpu.al * 4), cpu.dx); ww(0, (uint16_t)(cpu.al * 4 + 2), cpu.ds); break;
    case 0x35: cpu.bx = rw(0, (uint16_t)(cpu.al * 4)); cpu.es = rw(0, (uint16_t)(cpu.al * 4 + 2)); break;
    case 0x30: cpu.ax = 0x0005; cpu.bx = 0; cpu.cx = 0; break;
    case 0x2A: cpu.cx = 1993; cpu.dx = 0x0101; break;
    case 0x2C:
        cpu.cx = (uint16_t)(((ticks / 65520) % 24) << 8 | (ticks / 1092) % 60);
        cpu.dx = (uint16_t)(((ticks / 18) % 60) << 8 | (ticks * 5) % 100);
        break;
    case 0x3C: case 0x3D: {
        asciiz(cpu.ds, cpu.dx, name, sizeof name);
        int h = new_handle();
        if (h < 0) { err(4); break; }
        if (!strcmp(name, "EMMXXXX0")) { file_is_ems[h] = 1; ok_ax((uint16_t)h); break; }
        char *path = file_path[h];
        VFile *f = ah == 0x3C ? host_open(name, "w+b", path, sizeof file_path[h])
                              : host_open(name, "r+b", path, sizeof file_path[h]);
        file_read_only[h] = 0;
        if (!f && ah == 0x3D) { f = host_open(name, "rb", path, sizeof file_path[h]); file_read_only[h] = 1; }
        if (!f) { fprintf(stderr, "[dos] open failed: %s\n", name); err(2); break; }
        files[h] = f;
        fprintf(stderr, "[dos] open %s -> %d\n", name, h);
        ok_ax((uint16_t)h);
        break;
    }
    case 0x3E:
        if (cpu.bx < MAX_FILES) {
            vf_close(files[cpu.bx]);
            files[cpu.bx] = NULL;
            file_is_ems[cpu.bx] = 0;
        }
        ok();
        break;
    case 0x3F: {
        if (cpu.bx == 0) { ok_ax(0); break; }
        VFile *f = cpu.bx < MAX_FILES ? files[cpu.bx] : NULL;
        if (!f) { err(6); break; }
        uint8_t buf[0x10000];
        size_t n = vf_read(buf, cpu.cx, f);
        for (size_t i = 0; i < n; i++) wb(cpu.ds, (uint16_t)(cpu.dx + i), buf[i]);
        ok_ax((uint16_t)n);
        break;
    }
    case 0x40: {
        uint16_t n = cpu.cx;
        if (cpu.bx == 1 || cpu.bx == 2) {
            for (uint16_t i = 0; i < n; i++) fputc(rb(cpu.ds, (uint16_t)(cpu.dx + i)), stderr);
        } else if (cpu.bx < MAX_FILES && files[cpu.bx]) {
            static uint8_t out[0x10000];
            for (uint16_t i = 0; i < n; i++) out[i] = rb(cpu.ds, (uint16_t)(cpu.dx + i));
            vf_write(out, n, files[cpu.bx]);
        }
        ok_ax(n);
        break;
    }
    case 0x42: {
        VFile *f = cpu.bx < MAX_FILES ? files[cpu.bx] : NULL;
        if (!f) { err(6); break; }
        long pos = (long)(int32_t)((uint32_t)cpu.cx << 16 | cpu.dx);
        static const int whence[] = {SEEK_SET, SEEK_CUR, SEEK_END};
        vf_seek(f, pos, whence[cpu.al % 3]);
        long p = vf_tell(f);
        cpu.dx = (uint16_t)(p >> 16);
        ok_ax((uint16_t)p);
        break;
    }
    case 0x43: {
        asciiz(cpu.ds, cpu.dx, name, sizeof name);
        VFile *f = host_open(name, "rb", NULL, 0);
        if (f) { vf_close(f); cpu.cx = 0x20; ok(); } else err(2);
        break;
    }
    case 0x44: {
        int device = cpu.bx < 5 || (cpu.bx < MAX_FILES && file_is_ems[cpu.bx]);
        if (cpu.al == 0) { cpu.dx = device ? 0x80 : 0; ok(); }
        else if (cpu.al == 7) ok_ax(0x44FF);
        else err(1);
        break;
    }
    case 0x48: {
        uint16_t want = cpu.bx;
        mem_alloc(cpu.bx);
        if (alloc_log) fprintf(stderr, "ALLOC %04X -> %04X cf=%d at %04X:%04X\n", want, cpu.ax, cpu.cf, cpu.cs, cpu.ip);
        break;
    }
    case 0x58:                          /* allocation strategy: always first fit */
        if (cpu.al == 0) ok_ax(0); else ok();
        break;
    case 0x49: {
        int i = find_block(cpu.es);
        if (alloc_log) fprintf(stderr, "FREE %04X\n", cpu.es);
        if (i >= 0) blocks[i] = blocks[--nblocks];
        ok();
        break;
    }
    case 0x4A: {
        unsigned limit = MEM_TOP;
        for (int i = 0; i < nblocks; i++)
            if (blocks[i].seg > cpu.es && blocks[i].seg < limit) limit = blocks[i].seg;
        limit -= cpu.es;
        if (cpu.bx <= limit) {
            int i = find_block(cpu.es);
            if (i >= 0) blocks[i].paras = cpu.bx;
            if (alloc_log) fprintf(stderr, "RESIZE %04X -> %04X\n", cpu.es, cpu.bx);
            ok();
        } else {
            cpu.bx = (uint16_t)limit;
            err(8);
        }
        break;
    }
    case 0x4C: exit_code = cpu.al; rt_stop(); break;
    case 0x4E: find_first(); break;
    case 0x4F: find_next(); break;
    default: note("int 21", ah, 0); cpu.cf = 1; break;
    }
}

/* ---- BIOS --------------------------------------------------------------------------- */
void pc_set_video_mode(uint8_t mode)
{
    vga_set_mode(mode);
    wb(0, 0x449, mode & 0x7F);
}

static void int10(void)
{
    switch (cpu.ah) {
    case 0x00:
        pc_set_video_mode(cpu.al);
        fprintf(stderr, "[bios] video mode %02X\n", cpu.al);
        break;
    case 0x0F: cpu.ax = (uint16_t)(0x2800 | vga.mode); cpu.bx = 0; break;
    case 0x10:
        if (realtime) vga_beam(pc_vtime());
        if (cpu.al == 0x12)
            for (unsigned i = 0; i < cpu.cx * 3u && cpu.bx * 3u + i < 768; i++)
                vga.dac[cpu.bx * 3 + i] = rb(cpu.es, (uint16_t)(cpu.dx + i));
        break;
    case 0x1A: cpu.ax = 0x001A; cpu.bx = 0x0008; break;
    case 0x12: cpu.bx = 0x0003; cpu.cx = 0x0009; break;
    case 0x01: case 0x02: case 0x05: case 0x06: case 0x09: case 0x0B: case 0x0E: case 0x11: break;
    default: note("int 10", cpu.ah, 0); break;
    }
}

static void int16(void)
{
    Key k;
    switch (cpu.ah) {
    case 0x01: case 0x11:
        if (bk_head != bk_tail) {
            k = bios_keys[bk_head % 64];
            cpu.ax = (uint16_t)(k.scan << 8 | k.ascii);
        }
        cpu.zf = bk_head == bk_tail;
        break;
    case 0x00: case 0x10:
        if (wait_key(&k)) cpu.ax = (uint16_t)(k.scan << 8 | k.ascii);
        break;
    case 0x02: cpu.ax = 0; break;
    default: break;
    }
}

static void int1a(void)
{
    if (cpu.ah == 0) {
        uint32_t t = (uint32_t)rw(0x40, 0x6C) | (uint32_t)rw(0x40, 0x6E) << 16;
        cpu.cx = (uint16_t)(t >> 16);
        cpu.dx = (uint16_t)t;
        cpu.ax = 0;
    }
}

/* ---- EMS (LIM 3.2 subset), page frame at E000 -------------------------------------- */
static unsigned ems_used(void)
{
    unsigned n = 0;
    for (int h = 0; h < EMS_HANDLES; h++) if (ems[h].used) n += ems[h].count;
    return n;
}

static void ems_map_page(unsigned phys, int handle, unsigned page)
{
    uint8_t *frame = mem + (EMS_FRAME << 4) + phys * 0x4000;
    if (ems_map[phys].handle >= 0 && ems[ems_map[phys].handle].used)
        memcpy(ems[ems_map[phys].handle].pages[ems_map[phys].page], frame, 0x4000);
    if (handle >= 0) memcpy(frame, ems[handle].pages[page], 0x4000);
    ems_map[phys].handle = handle;
    ems_map[phys].page = page;
}

/* Writes conventional memory (1 MB) and then every EMS handle's pages, each handle as
 * a 32-bit handle number, a 32-bit page count and the pages, for offline analysis. The
 * page frame is flushed to its pages first. */
void pc_dump(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (unsigned p = 0; p < 4; p++) ems_map_page(p, ems_map[p].handle, ems_map[p].page);
    fwrite(mem, 1, 0x100000, f);
    for (uint32_t h = 0; h < EMS_HANDLES; h++) {
        if (!ems[h].used) continue;
        uint32_t hdr[2] = {h, ems[h].count};
        fwrite(hdr, sizeof hdr, 1, f);
        for (unsigned i = 0; i < ems[h].count; i++) fwrite(ems[h].pages[i], 1, 0x4000, f);
    }
    fclose(f);
}

static void int67(void)
{
    uint8_t status = 0;
    switch (cpu.ah) {
    case 0x40: break;
    case 0x41: cpu.bx = EMS_FRAME; break;
    case 0x42: cpu.bx = (uint16_t)(EMS_PAGES - ems_used()); cpu.dx = EMS_PAGES; break;
    case 0x43: {
        unsigned n = cpu.bx;
        int h = 1;
        while (h < EMS_HANDLES && ems[h].used) h++;
        if (n > EMS_PAGES - ems_used() || h == EMS_HANDLES) { status = 0x88; break; }
        ems[h].used = 1;
        ems[h].count = n;
        ems[h].pages = calloc(n ? n : 1, sizeof(uint8_t *));
        for (unsigned i = 0; i < n; i++) ems[h].pages[i] = calloc(1, 0x4000);
        cpu.dx = (uint16_t)h;
        break;
    }
    case 0x44: {
        unsigned phys = cpu.al, page = cpu.bx, h = cpu.dx;
        if (phys > 3 || h >= EMS_HANDLES || !ems[h].used || (page != 0xFFFF && page >= ems[h].count))
            status = 0x8A;
        else
            ems_map_page(phys, page == 0xFFFF ? -1 : (int)h, page);
        break;
    }
    case 0x45: {
        unsigned h = cpu.dx;
        if (h >= EMS_HANDLES || !ems[h].used) break;
        for (unsigned p = 0; p < 4; p++)
            if (ems_map[p].handle == (int)h) ems_map_page(p, -1, 0);
        for (unsigned i = 0; i < ems[h].count; i++) free(ems[h].pages[i]);
        free(ems[h].pages);
        memset(&ems[h], 0, sizeof ems[h]);
        break;
    }
    case 0x46: cpu.ax = 0x0032; return;
    case 0x47: {                        /* save the page map in handle DX's context */
        unsigned h = cpu.dx;
        if (h >= EMS_HANDLES || !ems[h].used) { status = 0x83; break; }
        if (ems[h].saved) { status = 0x8D; break; }
        memcpy(ems[h].map, ems_map, sizeof ems_map);
        ems[h].saved = 1;
        break;
    }
    case 0x48: {                        /* restore it */
        unsigned h = cpu.dx;
        if (h >= EMS_HANDLES || !ems[h].used) { status = 0x83; break; }
        if (!ems[h].saved) { status = 0x8E; break; }
        for (unsigned p = 0; p < 4; p++) {
            int mh = ems[h].map[p].handle;
            ems_map_page(p, mh >= 0 && ems[mh].used ? mh : -1, ems[h].map[p].page);
        }
        ems[h].saved = 0;
        break;
    }
    case 0x4B: {
        unsigned n = 0;
        for (int h = 0; h < EMS_HANDLES; h++) n += ems[h].used;
        cpu.bx = (uint16_t)n;
        break;
    }
    case 0x4C: cpu.bx = cpu.dx < EMS_HANDLES ? (uint16_t)ems[cpu.dx].count : 0; break;
    default: note("int 67", cpu.ah, 0); status = 0x84; break;
    }
    cpu.ah = status;
}

void bios_int(uint8_t n)
{
    static int trace = -1;
    if (trace < 0) trace = getenv("AG_TRACE_INT") != NULL;
    if (trace && n != 8 && n != 9)
        fprintf(stderr, "INT %02X AX=%04X BX=%04X CX=%04X DX=%04X ES=%04X at %04X:%04X\n",
                n, cpu.ax, cpu.bx, cpu.cx, cpu.dx, cpu.es, cpu.cs, cpu.ip);
    in_stub = cpu.cs == STUB_SEG;
    switch (n) {
    case 0x08: {
        uint32_t t = ((uint32_t)rw(0x40, 0x6C) | (uint32_t)rw(0x40, 0x6E) << 16) + 1;
        ww(0x40, 0x6C, (uint16_t)t);
        ww(0x40, 0x6E, (uint16_t)(t >> 16));
        ticks++;
        if (realtime) pic_eoi();        /* the BIOS handlers acknowledge the PIC */
        break;
    }
    case 0x09: bios_key_in(port60); if (realtime) pic_eoi(); break;
    case 0x10: int10(); break;
    case 0x16: int16(); break;
    case 0x1A: int1a(); break;
    case 0x21: int21(); break;
    case 0x33: int33(); break;
    case 0x67: int67(); break;
    case 0x15: cpu.cf = 1; break;
    case 0x11: cpu.ax = 0x0221; break;  /* equipment: one floppy, 80x25 colour, one COM port */
    case 0x2F: break;
    default: note("int", n, cpu.ah); break;
    }
    in_stub = 0;
}

/* ---- loading ------------------------------------------------------------------------ */
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int pc_init(const char *root, const char *exe, const char *tail)
{
    snprintf(root_dir, sizeof root_dir, "%s", root);
    memset(mem, 0, sizeof mem);
    memset(&cpu, 0, sizeof cpu);
    vga_reset();
    ww(0, 0x410, 0x0021);               /* equipment: colour */
    wb(0, 0x449, 0x03);
    ww(0, 0x44A, 80);                   /* columns */
    ww(0, 0x463, 0x3D4);                /* CRTC base port */
    wb(0, 0x484, 0x18);                 /* rows - 1 */
    wb(0, 0x487, 0x60);                 /* EGA/VGA info */
    wb(0, 0x489, 0x11);                 /* VGA mode set options */
    return pc_exec(exe, tail, strlen(tail));
}

static void start(uint16_t ss, uint16_t sp, uint16_t cs, uint16_t ip);
static void unpacked(void);

int pc_exec(const char *exe, const char *tail, size_t n)
{
    snprintf(exe_path, sizeof exe_path, "%s", exe);
    /* what the previous program leaves behind: open files, EMS, its memory */
    for (int h = 5; h < MAX_FILES; h++)
        if (files[h]) { vf_close(files[h]); files[h] = NULL; file_is_ems[h] = 0; }
    for (unsigned p = 0; p < 4; p++) ems_map[p].handle = -1;
    for (int h = 0; h < EMS_HANDLES; h++)
        if (ems[h].used) {
            for (unsigned i = 0; i < ems[h].count; i++) free(ems[h].pages[i]);
            free(ems[h].pages);
            memset(&ems[h], 0, sizeof ems[h]);
        }
    memset(mem + 0x500, 0, (MEM_TOP << 4) - 0x500);
    memset(mem + (EMS_FRAME << 4), 0, 0x10000);
    uint64_t icount = cpu.icount;       /* the clock runs on */
    memset(&cpu, 0, sizeof cpu);
    cpu.icount = icount;
    for (unsigned i = 0; i < 256; i++) {
        ww(0, (uint16_t)(i * 4), (uint16_t)(i * 4));
        ww(0, (uint16_t)(i * 4 + 2), STUB_SEG);
        memcpy(mem + (STUB_SEG << 4) + i * 4, "\xCF\x90\x90\x90", 4);
    }

    long fsize;
    uint8_t *d = vf_load(exe, &fsize);  /* the file, else the built-in program of its name */
    if (!d) { fprintf(stderr, "cannot open %s\n", exe); return -1; }
    uint16_t last = u16(d + 2), pages = u16(d + 4), nrel = u16(d + 6), hdr = u16(d + 8);
    uint16_t ss = u16(d + 0x0E), sp = u16(d + 0x10), ip = u16(d + 0x14), cs = u16(d + 0x16);
    uint16_t reloff = u16(d + 0x18);
    long size = pages * 512L - (last ? 512 - last : 0);
    uint16_t load = PSP_SEG + 0x10;
    memcpy(mem + (load << 4), d + hdr * 16, (size_t)(size - hdr * 16));
    for (unsigned i = 0; i < nrel; i++) {
        uint32_t p = ((uint32_t)load << 4) + u16(d + reloff + 4 * i + 2) * 16u + u16(d + reloff + 4 * i);
        uint16_t v = (uint16_t)(mem[p] | mem[p + 1] << 8);
        v = (uint16_t)(v + load);
        mem[p] = (uint8_t)v;
        mem[p + 1] = (uint8_t)(v >> 8);
    }
    free(d);
    int packed = have_entry && (cs != entry.cs || ip != entry.ip);      /* an original as shipped */
    rt_interpret_until((uint16_t)(load + entry.cs), entry.ip, packed ? unpacked : NULL);

    uint8_t *psp = mem + (PSP_SEG << 4);
    psp[0] = 0xCD; psp[1] = 0x20;
    psp[2] = (uint8_t)MEM_TOP; psp[3] = (uint8_t)(MEM_TOP >> 8);
    if (n > 126) n = 126;
    psp[0x80] = (uint8_t)n;
    memcpy(psp + 0x81, tail, n);
    psp[0x81 + n] = '\r';
    start((uint16_t)(ss + load), sp, (uint16_t)(cs + load), ip);
    return 0;
}

/* DOS's state at a program's start, after its PSP */
static void start(uint16_t ss, uint16_t sp, uint16_t cs, uint16_t ip)
{
    nblocks = 1;
    blocks[0].seg = PSP_SEG;
    blocks[0].paras = MEM_TOP - PSP_SEG;
    blocks[0].reserve = 0;
    alloc_count = 0;
    alloc_log = getenv("AG_ALLOCLOG") != NULL;  /* DOS memory calls on stderr (tools/alloc_plan.py) */
    dta_seg = PSP_SEG; dta_off = 0x80;
    cpu.ds = cpu.es = PSP_SEG;
    cpu.ss = ss;
    cpu.sp = sp;
    cpu.cs = cs;
    cpu.ip = ip;
    cpu.ifl = 1;                        /* DOS starts a program with interrupts enabled */
    exit_code = -1;
}

/* The unpacking code of a packed original (PKLITE, LZEXE, EXEPACK) has reached the
 * program's entry: the image is now the unpacked program's. The machine is set up
 * as pc_exec sets it up for the unpacked file: nothing after the image, the
 * registers DOS sets, no memory calls counted. */
static void unpacked(void)
{
    uint16_t load = PSP_SEG + 0x10;
    uint32_t end = ((uint32_t)load << 4) + entry.image;
    memset(mem + end, 0, (MEM_TOP << 4) - end);
    uint64_t icount = cpu.icount;
    memset(&cpu, 0, sizeof cpu);
    cpu.icount = icount;
    start((uint16_t)(load + entry.ss), entry.sp, (uint16_t)(load + entry.cs), entry.ip);
}

const char *pc_exe(void)
{
    return exe_path;
}

const char *pc_root(void)
{
    return root_dir;
}

/* ---- parked machines ----------------------------------------------------------------- */
#define PC_STATE(X) X(files) X(file_is_ems) X(file_path) X(file_read_only) X(blocks) X(nblocks) X(alloc_count) X(dta_seg) X(dta_off)          X(key_queue) X(kq_head) X(kq_tail) X(bios_keys) X(bk_head) X(bk_tail) X(port60) X(ticks)              X(exit_code) X(in_stub) X(exe_path) X(mouse) X(realtime) X(ips) X(pic_irr) X(pic_isr) X(pic_imr)       X(pit_reload) X(pit_loaded) X(pit_next) X(pit_mode_access) X(pit_lo) X(pit_wflip) X(pit_rflip)         X(pit_latched) X(pit_has_latch) X(key_next) X(pit2) X(io_cost) X(cpu) X(vga) X(rt_program)            X(rt_delay_cost)
#define PC_SIZE(v) + sizeof(v)
#define PC_SAVE(v) { memcpy(p, &(v), sizeof(v)); p += sizeof(v); }
#define PC_LOAD(v) { memcpy(&(v), p, sizeof(v)); p += sizeof(v); }

struct PcMachine {
    uint8_t mem[sizeof mem];
    EmsHandle ems[EMS_HANDLES];
    EmsMap ems_map[4];
    uint8_t state[0 PC_STATE(PC_SIZE)];
};

/* Closes the machine's files and frees its EMS */
static void release(void)
{
    for (int h = 0; h < MAX_FILES; h++)
        if (files[h]) { vf_close(files[h]); files[h] = NULL; }
    for (int h = 0; h < EMS_HANDLES; h++)
        if (ems[h].used) {
            for (unsigned i = 0; i < ems[h].count; i++) free(ems[h].pages[i]);
            free(ems[h].pages);
        }
    memset(ems, 0, sizeof ems);
}

PcMachine *pc_machine_park(void)
{
    PcMachine *m = malloc(sizeof *m);
    if (!m) return NULL;
    memcpy(m->mem, mem, sizeof mem);
    memcpy(m->ems, ems, sizeof ems);
    memcpy(m->ems_map, ems_map, sizeof ems_map);
    uint8_t *p = m->state;
    PC_STATE(PC_SAVE)
    /* switched off: what the variables hold before pc_init */
    memset(files, 0, sizeof files);
    memset(ems, 0, sizeof ems);
    for (unsigned i = 0; i < 4; i++) ems_map[i].handle = -1;
    memset(mem, 0, sizeof mem);
    memset(&cpu, 0, sizeof cpu);
    nblocks = alloc_count = 0;
    kq_head = kq_tail = bk_head = bk_tail = 0;
    port60 = 0;
    ticks = 0;
    exit_code = -1;
    in_stub = 0;
    mouse.mx = mouse.my = mouse.x = mouse.y = 0;
    mouse.held = mouse.latched = 0;
    memset(mouse.presses, 0, sizeof mouse.presses);
    memset(mouse.releases, 0, sizeof mouse.releases);
    pic_irr = pic_isr = pic_imr = 0;
    pit_reload = 0x10000;
    pit_has_latch = 0;
    pit_wflip = pit_rflip = 0;
    key_next = 0;
    memset(&pit2, 0, sizeof pit2);
    pit2.reload = 0xFFFF;
    rt_irq_line = 0;
    vga_reset();
    if (realtime) pc_set_realtime(ips);
    return m;
}

void pc_machine_unpark(PcMachine *m)
{
    release();
    memcpy(mem, m->mem, sizeof mem);
    memcpy(ems, m->ems, sizeof ems);
    memcpy(ems_map, m->ems_map, sizeof ems_map);
    const uint8_t *p = m->state;
    PC_STATE(PC_LOAD)
    rt_irq_line = 1;                    /* look at the PIC again */
    free(m);
}

void pc_machine_free(PcMachine *m)
{
    if (!m) return;
    const uint8_t *p = m->state;
    VFile *f[MAX_FILES];
    memcpy(f, p, sizeof f);             /* files come first in PC_STATE */
    for (int h = 0; h < MAX_FILES; h++)
        if (f[h]) vf_close(f[h]);
    for (int h = 0; h < EMS_HANDLES; h++)
        if (m->ems[h].used) {
            for (unsigned i = 0; i < m->ems[h].count; i++) free(m->ems[h].pages[i]);
            free(m->ems[h].pages);
        }
    free(m);
}

const uint8_t *pc_machine_memory(const PcMachine *m)
{
    return m->mem;
}

const Vga *pc_machine_vga(const PcMachine *m)
{
    const uint8_t *p = m->state;
#define PC_FIND(v) if ((const void *)&(v) == (const void *)&vga) return (const Vga *)p; p += sizeof(v);
    PC_STATE(PC_FIND)
    return NULL;
}

void pc_copy_ems(const PcMachine *from)
{
    for (int h = 0; h < EMS_HANDLES; h++)
        if (ems[h].used) {
            for (unsigned i = 0; i < ems[h].count; i++) free(ems[h].pages[i]);
            free(ems[h].pages);
        }
    memcpy(ems, from->ems, sizeof ems);
    for (int h = 0; h < EMS_HANDLES; h++) {
        if (!ems[h].used) continue;
        ems[h].pages = calloc(ems[h].count ? ems[h].count : 1, sizeof(uint8_t *));
        for (unsigned i = 0; i < ems[h].count; i++) {
            ems[h].pages[i] = malloc(0x4000);
            memcpy(ems[h].pages[i], from->ems[h].pages[i], 0x4000);
        }
    }
    memcpy(ems_map, from->ems_map, sizeof ems_map);
    memcpy(mem + (EMS_FRAME << 4), from->mem + (EMS_FRAME << 4), 0x10000);    /* what the frame shows */
}
