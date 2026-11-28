/*
 * Enhanced mode: the 3D view drawn at the display's resolution (docs/RENDERER.md).
 *
 * Every filled polygon of ARMOUR's 3D view goes through one rasterizer (the
 * polygon routines 1000:73C9 and 1000:65B1 share it). After the back-face test it
 * loads the colour of the visible side into AL (1000:752A front, 1000:77E4 back)
 * with the projected vertices at DS:5018 (x, y words, [22CC] + 1 of them), builds
 * a span list, and jumps to the span dispatch 1000:7AE2, which calls the filler of
 * the video mode ([CS:130C]: 0 VGA, 1 EGA) in 1000:7B08..7D35. Lines all pass
 * 1000:833A and are drawn by 1000:83A0..8500; 3D ones (1000:827A) are clipped and
 * projected from DS:5090 at 1000:830F. Dots pass 1000:86E1 and are drawn by
 * 1000:8703..8787.
 *
 * Probes at those addresses (registered in natives.c) record each polygon and line
 * and draw it again into a high resolution buffer kept for its video page, tagged
 * with a serial number. The fillers' and line drawers' writes count as 3D; for
 * every other write the VGA model (and the EGA buffer watch here) keeps, per
 * 320x200 pixel, the colour 2D drawing left there and the serial at that write. An
 * output pixel shows the high resolution colour if its shape came after the last
 * 2D write to the pixel under it and after its page was last on screen; otherwise
 * the 2D colour, so the sky, cockpit, HUD and sprites stay as they were.
 *
 * The original fills the pixels from the leftmost to the rightmost edge pixel
 * inclusive, so a polygon covers the squares of its vertex pixels and everything
 * between them. Redrawn, it is the convex hull of those squares, which keeps one
 * pixel wide polygons and lines one pixel wide.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "enhanced.h"
#include "native.h"
#include "platform/vga.h"

#define MAX_VERTS 64
#define MAX_PAGES 4
#define SERIAL_MAX 0x7FFFFFu            /* serials share a word with the colour */
#define EGA_SOLID 0x100                 /* EGA colour: solid (lines), not a dither number */

typedef struct Page {
    uint32_t base;                      /* first pixel (see vga.h), ~0 if unused */
    uint32_t shown_until;               /* serial when it last stopped being shown */
    uint32_t *px;                       /* serial << 9 | colour (9 bits), w x h */
} Page;

static int enabled;
static int bw = 1280, bh = 800;         /* buffer size */
static Page pages[MAX_PAGES];
static uint32_t shown_base = ~0u;       /* page on screen at the last check */
static int redrawn;                     /* the shape being drawn was drawn again here */
static void copied(uint32_t dst, uint32_t src);

/* Points are in 320x200 pixel units, pixel i spanning [i, i + 1). */
typedef struct { float x, y; } Pt;

static struct {
    int n;                              /* vertices, 0: none pending */
    uint8_t colour;
    Pt v[MAX_VERTS];
} poly;

static struct {                         /* clipped 3D points of the next shape, projected exactly */
    int n;                              /* 0: none (shapes from projected vertices)*/
    Pt v[MAX_VERTS];
} exact;

/* EGA: the game draws into a buffer in RAM (four planes of 40 x 200 bytes, 0x1F40
 * apart), and 1000:0705 has the video driver copy rows DI..DI+CX of it to the screen
 * (all of the 3D view, or only a band of it) on the page being drawn. That page is
 * shown after a later flip, or copied to the page on screen. Writes to the buffer are
 * watched like the VGA's; when rows are copied, their records and their high
 * resolution shapes are kept, with the serial of the previous copy of the same columns
 * as the start of the frame. A row can be copied in parts (the cockpit copies some
 * instruments on their own) and to either page: the last two copies of each part are
 * kept, and each output pixel uses the copy that covers it and best matches what the
 * screen row shows. */
#define EGA_PLANE 0x1F40u
#define EGA_PIXELS 64000
static struct {
    uint32_t lin;                       /* the buffer's address, 0: none seen yet */
    uint32_t *px;                       /* shapes being drawn */
    uint32_t last2d[EGA_PIXELS];        /* as vga_last2d, for the buffer */
    uint8_t bg[EGA_PIXELS];
    uint32_t writes;                    /* count of writes to the buffer */
} ega;

#define KEPT 4                          /* copies kept per row */
static struct EgaShown {                /* a copy of rows */
    uint32_t *px;                       /* the shapes */
    int valid[200];                     /* the row's records are valid */
    uint32_t since[200];                /* the row's frame start */
    uint32_t serial[200];               /* serial at the row's copy */
    uint32_t writes[200];               /* ega.writes at the row's copy */
    uint32_t at[200];                   /* the row's copy (count of copies) */
    int16_t x0[200], x1[200];           /* the row's columns copied */
    uint32_t last2d[EGA_PIXELS];
    uint8_t bg[EGA_PIXELS], final[EGA_PIXELS];  /* final: the buffer pixel copied */
} ega_shown[KEPT];
static uint32_t ega_copies;

static void forget_shown(void)
{
    for (int i = 0; i < KEPT; i++) memset(ega_shown[i].valid, 0, sizeof ega_shown[i].valid);
}

/* The kept copies of row ly the screen row shows, best first, into `out`: those nine
 * in ten of whose copied pixels match (the pointer and 2D drawing cover some), by the
 * share that matches, newer first. Returns how many. */
static int shown_row(int ly, const uint8_t *screen, struct EgaShown **out)
{
    int score[KEPT], n = 0;
    for (int i = 0; i < KEPT; i++) {
        struct EgaShown *e = &ega_shown[i];
        if (!e->valid[ly] || !e->px) continue;
        const uint8_t *f = e->final + ly * 320;
        int m = 0, x0 = e->x0[ly], x1 = e->x1[ly];
        for (int x = x0; x < x1; x++) m += f[x] == screen[x];
        if (m * 10 < (x1 - x0) * 9) continue;
        int sc = m * 1000 / (x1 - x0), k = n++;
        for (; k > 0 && (score[k - 1] < sc || (score[k - 1] == sc && out[k - 1]->at[ly] < e->at[ly])); k--) {
            score[k] = score[k - 1];
            out[k] = out[k - 1];
        }
        score[k] = sc;
        out[k] = e;
    }
    return n;
}

/* vga_3d: is the write being made part of a shape drawn again here? */
static int writing_3d(void)
{
    if (!redrawn || cpu.cs != SEG_MAIN) return 0;
    return (cpu.ip >= 0x7B08 && cpu.ip < 0x7D36) || (cpu.ip >= 0x83A0 && cpu.ip < 0x8501) ||
           (cpu.ip >= 0x86E1 && cpu.ip < 0x878A);
}

static uint32_t display_base(void)
{
    uint32_t start = (uint32_t)vga.crtc[0x0C] << 8 | vga.crtc[0x0D];
    return (start * (vga.mode == 0x13 ? 4u : 8u)) & (VGA_PIXELS - 1);
}

static void clear_pages(void)
{
    for (int i = 0; i < MAX_PAGES; i++) {
        free(pages[i].px);
        pages[i].px = NULL;
        pages[i].base = ~0u;
        pages[i].shown_until = 0;
    }
    free(ega.px);
    ega.px = NULL;
    for (int i = 0; i < KEPT; i++) {
        free(ega_shown[i].px);
        ega_shown[i].px = NULL;
    }
    forget_shown();
}

static Page *page_at(uint32_t base, int create)
{
    for (int i = 0; i < MAX_PAGES; i++)
        if (pages[i].base == base) return &pages[i];
    if (!create) return NULL;
    for (int i = 0; i < MAX_PAGES; i++)
        if (pages[i].base == ~0u) {
            pages[i].px = calloc((size_t)bw * (size_t)bh, sizeof *pages[i].px);
            if (!pages[i].px) return NULL;
            pages[i].base = base;
            pages[i].shown_until = vga_serial;
            return &pages[i];
        }
    return NULL;
}

/* ---- EGA buffer -------------------------------------------------------------------- */
static uint8_t ega_pixel(uint32_t byte, int bit)     /* bit 7 = leftmost */
{
    uint8_t c = 0;
    for (int i = 0; i < 4; i++)
        if (mem[ega.lin + i * EGA_PLANE + byte] & (1 << bit)) c |= (uint8_t)(1 << i);
    return c;
}

/* rt_watch: a write to the buffer; outside the 3D drawing, the pixels it changed
 * are 2D */
static void ega_write(uint32_t a, uint8_t old)
{
    uint32_t off = a - ega.lin, byte = off % EGA_PLANE;
    uint8_t changed = old ^ mem[a];
    if (off >= 4 * EGA_PLANE || !changed) return;
    ega.writes++;
    if (writing_3d()) return;
    for (int b = 0; b < 8; b++)
        if (changed & (0x80 >> b)) {
            uint32_t q = byte * 8 + (uint32_t)b;
            ega.last2d[q] = vga_serial;
            ega.bg[q] = ega_pixel(byte, 7 - b);
        }
}

static void ega_watch(uint32_t lin)
{
    if (ega.lin == lin) return;
    ega.lin = lin;
    forget_shown();
    for (uint32_t q = 0; q < EGA_PIXELS; q++) {
        ega.last2d[q] = vga_serial;
        ega.bg[q] = ega_pixel(q / 8, 7 - (int)(q % 8));
    }
    rt_watch = ega_write;
    rt_watch_lo = lin;
    rt_watch_len = 4 * EGA_PLANE;
}

/* 1000:0705: rows DI..DI+CX of the buffer at [CS:1300] are about to be copied to the
 * page being drawn */
void enhanced_probe_copy(void)
{
    if (!enabled || !ega.lin || rw(SEG_MAIN, 0x130C) != 1 || ((uint32_t)rw(SEG_MAIN, 0x1300) << 4) != ega.lin)
        return;
    for (int i = 0; i < KEPT; i++)
        if (!ega_shown[i].px) ega_shown[i].px = calloc((size_t)bw * (size_t)bh, sizeof *ega_shown[i].px);
    int r0 = cpu.di, r1 = cpu.di + cpu.cx;
    if (r1 > 199) r1 = 199;
    int x0 = cpu.ax < 320 ? cpu.ax : 0, x1 = x0 + cpu.dx * 8;  /* AX = x, DX = bytes */
    if (x1 > 320 || x1 <= x0) x1 = 320;
    ega_copies++;
    for (int r = r0; r <= r1; r++) {
        /* the last copy of these columns, and where this one goes: over the older of two
         * of them, else a free place, else the oldest copy */
        struct EgaShown *prev = NULL, *older = NULL, *e = NULL;
        int same = 0;
        for (int i = 0; i < KEPT; i++) {
            struct EgaShown *k = &ega_shown[i];
            if (!k->valid[r]) {
                if (!e) e = k;
                continue;
            }
            if (k->x0[r] == x0 && k->x1[r] == x1) {
                same++;
                if (!prev || k->at[r] > prev->at[r]) prev = k;
                if (!older || k->at[r] < older->at[r]) older = k;
            }
        }
        if (same >= 2) e = older;
        if (!e)
            for (int i = 0; i < KEPT; i++)
                if (!e || ega_shown[i].at[r] < e->at[r]) e = &ega_shown[i];
        /* a new frame if anything was drawn since; else the same frame copied again */
        uint32_t since = !prev ? 0 : ega.writes != prev->writes[r] ? prev->serial[r] : prev->since[r];
        uint32_t q0 = (uint32_t)r * 320;
        memcpy(e->last2d + q0, ega.last2d + q0, 320 * sizeof *ega.last2d);
        memcpy(e->bg + q0, ega.bg + q0, 320);
        for (uint32_t q = q0; q < q0 + 320; q++) e->final[q] = ega_pixel(q / 8, 7 - (int)(q % 8));
        e->since[r] = since;
        e->serial[r] = vga_serial;
        e->writes[r] = ega.writes;
        e->at[r] = ega_copies;
        e->x0[r] = (int16_t)x0;
        e->x1[r] = (int16_t)x1;
        e->valid[r] = 1;
        int y0 = r * bh / 200, y1 = (r + 1) * bh / 200;
        if (e->px && ega.px)
            memcpy(e->px + (size_t)y0 * (size_t)bw, ega.px + (size_t)y0 * (size_t)bw,
                   (size_t)(y1 - y0) * (size_t)bw * sizeof *ega.px);
    }
}

/* The colour EGA colour number c gives at pixel (x, y): solid for lines, else dithered
 * from the plane bytes at DS:5D2A + c * 4, rotated right by one on odd rows (7BD2). */
static uint8_t ega_colour(uint16_t c, int x, int y)
{
    if (c & EGA_SOLID) return (uint8_t)(c & 0x0F);
    int bit = 7 - ((x - (y & 1)) & 7);
    uint8_t r = 0;
    for (int i = 0; i < 4; i++)
        if (rb(SEG_DATA, (uint16_t)(0x5D2A + c * 4 + i)) & (1 << bit)) r |= (uint8_t)(1 << i);
    return r;
}

void enhanced_enable(int on)
{
    enabled = on;
    clear_pages();
    poly.n = 0;
    exact.n = 0;
    redrawn = 0;
    ega.lin = 0;
    rt_watch_len = 0;
    vga_3d = on ? writing_3d : NULL;
    vga_copied = on ? copied : NULL;
}

int enhanced_enabled(void) { return enabled; }

void enhanced_new_screen(void)
{
    forget_shown();
    for (int i = 0; i < MAX_PAGES; i++)
        if (pages[i].base != ~0u) pages[i].shown_until = vga_serial;
}

/* ---- shapes ------------------------------------------------------------------------ */
static float cross(Pt o, Pt a, Pt b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

static int pt_cmp(const void *a, const void *b)
{
    const Pt *p = a, *q = b;
    if (p->x != q->x) return p->x < q->x ? -1 : 1;
    return p->y < q->y ? -1 : p->y > q->y;
}

/* Convex hull (Andrew's monotone chain) of n points, sorting them; returns its size. */
static int hull(Pt *p, int n, Pt *out)
{
    qsort(p, (size_t)n, sizeof *p, pt_cmp);
    int k = 0;
    for (int i = 0; i < n; i++) {
        while (k >= 2 && cross(out[k - 2], out[k - 1], p[i]) <= 0) k--;
        out[k++] = p[i];
    }
    for (int i = n - 2, lo = k + 1; i >= 0; i--) {
        while (k >= lo && cross(out[k - 2], out[k - 1], p[i]) <= 0) k--;
        out[k++] = p[i];
    }
    return k > 1 ? k - 1 : k;
}

/* Fills the convex polygon h (buffer coordinates) with pixel centres inside. */
static void fill(uint32_t *px, const Pt *h, int n, uint32_t value)
{
    float ymin = h[0].y, ymax = h[0].y;
    for (int i = 1; i < n; i++) {
        if (h[i].y < ymin) ymin = h[i].y;
        if (h[i].y > ymax) ymax = h[i].y;
    }
    int y0 = (int)ceilf(ymin - 0.5f), y1 = (int)ceilf(ymax - 0.5f);
    if (y0 < 0) y0 = 0;
    if (y1 > bh) y1 = bh;
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f, xl = 1e9f, xr = -1e9f;
        for (int i = 0; i < n; i++) {
            Pt a = h[i], b = h[(i + 1) % n];
            if ((a.y <= yc && yc < b.y) || (b.y <= yc && yc < a.y)) {
                float x = a.x + (yc - a.y) * (b.x - a.x) / (b.y - a.y);
                if (x < xl) xl = x;
                if (x > xr) xr = x;
            }
        }
        int x0 = (int)ceilf(xl - 0.5f), x1 = (int)ceilf(xr - 0.5f);
        if (x0 < 0) x0 = 0;
        if (x1 > bw) x1 = bw;
        uint32_t *row = px + (size_t)y * (size_t)bw;
        for (int x = x0; x < x1; x++) row[x] = value;
    }
}

/* A new serial; at the end of the range, all records start over. */
static uint32_t next_serial(void)
{
    if (vga_serial >= SERIAL_MAX) {
        vga_serial = 0;
        memset(vga_last2d, 0, sizeof vga_last2d);
        memset(ega.last2d, 0, sizeof ega.last2d);
        forget_shown();
        for (int i = 0; i < MAX_PAGES; i++) {
            pages[i].shown_until = 0;
            if (pages[i].px) memset(pages[i].px, 0, (size_t)bw * (size_t)bh * sizeof *pages[i].px);
        }
    }
    return ++vga_serial;
}

/* VGA: the first pixel of the page being drawn on (see vga.h) */
static uint32_t draw_page_base(void)
{
    uint16_t seg = rw(SEG_MAIN, 0x1308), table = rw(SEG_MAIN, 0x130A);
    return (((uint32_t)(seg - 0xA000) << 4) + rw(SEG_DATA, table)) * 4 & (VGA_PIXELS - 1);
}

/* A shape starts: it gets a serial, and if its points (n of them, none to leave it
 * as it is drawn) are given, it is drawn again into the buffer of the page the game
 * draws on, as the hull of the pixel squares around the points. */
static void draw_shape(const Pt *v, int n, uint16_t colour)
{
    uint32_t serial = next_serial();
    redrawn = 0;
    if (!enabled) return;
    uint32_t shown = display_base();    /* a flip: the page that was shown is drawn on now */
    if (shown != shown_base) {
        Page *old = page_at(shown_base, 0);
        if (old) old->shown_until = serial - 1;
        shown_base = shown;
    }
    uint16_t seg = rw(SEG_MAIN, 0x1308), table = rw(SEG_MAIN, 0x130A);
    uint32_t *buf;
    if (rw(SEG_MAIN, 0x130C) == 1) {    /* EGA: the RAM buffer */
        ega_watch(((uint32_t)seg << 4) + rw(SEG_DATA, table));
        if (!n) return;
        if (!ega.px) ega.px = calloc((size_t)bw * (size_t)bh, sizeof *buf);
        buf = ega.px;
    } else {
        if (!n) return;
        Page *pg = page_at(draw_page_base(), 1);
        buf = pg ? pg->px : NULL;
    }
    if (!buf) return;
    Pt pts[MAX_VERTS * 4], h[MAX_VERTS * 4 + 1];
    float sx = (float)bw / 320.0f, sy = (float)bh / 200.0f;
    for (int i = 0; i < n; i++)
        for (int c = 0; c < 4; c++) {
            pts[i * 4 + c].x = (v[i].x + (c & 1 ? 0.5f : -0.5f)) * sx;
            pts[i * 4 + c].y = (v[i].y + (c & 2 ? 0.5f : -0.5f)) * sy;
        }
    int k = hull(pts, n * 4, h);
    if (k < 3) return;
    fill(buf, h, k, serial << 9 | colour);
    redrawn = 1;
}

/* One coordinate as 732F projects it, v * scale / z + centre clamped to lo..hi, but
 * without rounding (pixel centres for the clamped cases). */
static float project(int16_t v, int16_t z, uint16_t scale, uint16_t centre, uint16_t lo, uint16_t hi)
{
    float l = (float)(int16_t)rw(SEG_DATA, lo) + 0.5f, h = (float)(int16_t)rw(SEG_DATA, hi) + 0.5f;
    if (v >= z) return h;
    if (v <= -z) return l;
    float p = (float)v * (float)(int16_t)rw(SEG_DATA, scale) / (float)z + (float)(int16_t)rw(SEG_DATA, centre);
    return p < l ? l : p > h ? h : p;
}

/* Projects n clipped points (x, y, z words) at DS:a; 0 if one is not in front. */
static int project_points(uint16_t a, int n, Pt *out)
{
    for (int i = 0; i < n; i++, a = (uint16_t)(a + 6)) {
        int16_t x = (int16_t)rw(SEG_DATA, a), y = (int16_t)rw(SEG_DATA, (uint16_t)(a + 2));
        int16_t z = (int16_t)rw(SEG_DATA, (uint16_t)(a + 4));
        if (z <= 0) return 0;
        out[i].x = project(x, z, 0x1B44, 0x1B34, 0x1B3C, 0x1B3E);
        out[i].y = project(y, z, 0x1B46, 0x1B36, 0x1B38, 0x1B3A);
    }
    return 1;
}

/* Do the exactly projected points a and the pixels b the game drew span the same
 * box, to the pixel? (They do unless DS:5090 held something else.) */
static int same_extent(const Pt *a, int na, const Pt *b, int nb)
{
    Pt lo[2] = {a[0], b[0]}, hi[2] = {a[0], b[0]};
    for (int k = 0; k < 2; k++) {
        const Pt *p = k ? b : a;
        for (int i = 1; i < (k ? nb : na); i++) {
            if (p[i].x < lo[k].x) lo[k].x = p[i].x;
            if (p[i].y < lo[k].y) lo[k].y = p[i].y;
            if (p[i].x > hi[k].x) hi[k].x = p[i].x;
            if (p[i].y > hi[k].y) hi[k].y = p[i].y;
        }
    }
    return fabsf(lo[0].x - lo[1].x) <= 1.5f && fabsf(lo[0].y - lo[1].y) <= 1.5f &&
           fabsf(hi[0].x - hi[1].x) <= 1.5f && fabsf(hi[0].y - hi[1].y) <= 1.5f;
}

/* 1000:0661, 07BB, 07D8, 07E0, 07EC: the video driver is about to fill the whole page
 * being drawn (its draw segment, 256.ENC CS:006E) with a picture, a full-screen buffer
 * or black. Nothing drawn on it before stays, also where the new pixel has the old
 * colour (2D writes count only where they change a pixel). EGA needs nothing: its
 * screen rows show shapes only while they match a copy of the buffer. */
void enhanced_probe_page_fill(void)
{
    if (!enabled || rw(SEG_MAIN, 0x130C) == 1) return;
    uint16_t seg = rw(rw(SEG_MAIN, 0x04B6), 0x006E);
    Page *pg = page_at(((uint32_t)(uint16_t)(seg - 0xA000) << 6) & (VGA_PIXELS - 1), 0);
    if (pg) pg->shown_until = vga_serial;
}

static Page *page_holding(uint32_t p)
{
    for (int i = 0; i < MAX_PAGES; i++)
        if (pages[i].base != ~0u && ((p - pages[i].base) & (VGA_PIXELS - 1)) < 64000) return &pages[i];
    return NULL;
}

/* vga_copied: a latch copy moved pixel src to dst (the driver copies the draw page to
 * the one on screen, and the pointer's background): its shapes go along, so the copy
 * shows them, and none of the destination's old ones stay where the pixel did not
 * change (the HQ grid under the intelligence map). */
static void copied(uint32_t dst, uint32_t src)
{
    Page *from = page_holding(src), *to = page_holding(dst);
    uint32_t rs = from ? (src - from->base) & (VGA_PIXELS - 1) : 0;
    if (!to && from) to = page_at((dst - rs) & (VGA_PIXELS - 1), 1);
    if (!to || !to->px) return;
    uint32_t rd = (dst - to->base) & (VGA_PIXELS - 1);
    int xd = (int)(rd % 320), yd = (int)(rd / 320), xs = (int)(rs % 320), ys = (int)(rs / 320);
    int w = (xd + 1) * bw / 320 - xd * bw / 320, h = (yd + 1) * bh / 200 - yd * bh / 200;
    int ws = (xs + 1) * bw / 320 - xs * bw / 320, hs = (ys + 1) * bh / 200 - ys * bh / 200;
    for (int y = 0; y < h; y++) {
        uint32_t *o = to->px + (size_t)(yd * bh / 200 + y) * (size_t)bw + xd * bw / 320;
        if (!from || !from->px) {
            memset(o, 0, (size_t)w * sizeof *o);
            continue;
        }
        const uint32_t *i = from->px + (size_t)(ys * bh / 200 + (y < hs ? y : hs - 1)) * (size_t)bw + xs * bw / 320;
        /* only the shapes the source page shows */
        for (int x = 0; x < w; x++) {
            uint32_t e = i[x < ws ? x : ws - 1];
            o[x] = (e >> 9) > from->shown_until ? e : 0;
        }
    }
}

/* 1000:73C9 / 1000:65B1: a polygon starts */
void enhanced_probe_polygon_start(void) { exact.n = 0; }

/* 1000:748C: the clipped polygon, AX + 1 points at DS:5090, is about to be projected */
void enhanced_probe_project(void)
{
    int n = (int16_t)cpu.ax + 1;
    exact.n = 0;
    if (enabled && n >= 3 && n <= MAX_VERTS && project_points(0x5090, n, exact.v)) exact.n = n;
}

/* 1000:752A / 1000:77E4: the visible side's colour is in AL */
void enhanced_probe_polygon(void)
{
    int n = (int16_t)rw(SEG_DATA, 0x22CC) + 1;
    poly.n = 0;
    if (!enabled || n < 1 || n > MAX_VERTS) return;
    for (int i = 0; i < n; i++) {
        poly.v[i].x = (float)(int16_t)rw(SEG_DATA, (uint16_t)(0x5018 + i * 4)) + 0.5f;
        poly.v[i].y = (float)(int16_t)rw(SEG_DATA, (uint16_t)(0x501A + i * 4)) + 0.5f;
    }
    if (exact.n >= 3 && same_extent(exact.v, exact.n, poly.v, n)) {
        n = exact.n;
        memcpy(poly.v, exact.v, sizeof poly.v);
    }
    exact.n = 0;
    poly.colour = (uint8_t)cpu.ax;
    poly.n = n;
}

/* 1000:7AE2: the spans are about to be filled */
void enhanced_probe_fill_start(void)
{
    int n = poly.n;
    poly.n = 0;
    draw_shape(poly.v, n, poly.colour);
}

/* 1000:830F: a 3D line (1000:827A), clipped to the two points at DS:5090, is about
 * to be projected */
void enhanced_probe_line_3d(void)
{
    exact.n = 0;
    if (enabled && project_points(0x5090, 2, exact.v)) exact.n = 2;
}

/* x * scale / z + centre without rounding, for points 23AA:5E0C projects itself */
static float project_free(uint16_t v, uint16_t z, uint16_t scale, uint16_t centre)
{
    int16_t d = (int16_t)rw(SEG_DATA, z);
    if (!d) return -1e9f;
    return (float)(int16_t)rw(SEG_DATA, v) * (float)(int16_t)rw(SEG_DATA, scale) / (float)d +
           (float)(int16_t)rw(SEG_DATA, centre);
}

/* 23AA:5E36: a point object, drawn as a dot (1000:86E1) */
void enhanced_probe_dot_3d(void)
{
    exact.n = 0;
    if (!enabled) return;
    exact.v[0].x = project_free(0x22CC, 0x22D4, 0x1B44, 0x1B34);
    exact.v[0].y = project_free(0x22E0, 0x22E4, 0x1B46, 0x1B36);
    exact.n = 1;
}

/* 23AA:5E74: a post, drawn as a vertical line (1000:833A) */
void enhanced_probe_post_3d(void)
{
    exact.n = 0;
    if (!enabled) return;
    exact.v[0].x = exact.v[1].x = project_free(0x22CC, 0x22D4, 0x1B44, 0x1B34);
    exact.v[0].y = project_free(0x22D0, 0x22D4, 0x1B46, 0x1B36);
    exact.v[1].y = project_free(0x22E0, 0x22E4, 0x1B46, 0x1B36);
    exact.n = 2;
}

/* EGA colour of a line or dot: colour [22E4] through the table at [3C94] (8423, 8728) */
static uint16_t solid_colour(void)
{
    uint16_t c = rb(SEG_DATA, 0x22E4);
    if (rw(SEG_MAIN, 0x130C) == 1)
        c = (uint16_t)(EGA_SOLID | (rb(SEG_DATA, (uint16_t)(rw(SEG_DATA, 0x3C94) + ((c ^ 0x0F) & 0x0F))) & 0x0F));
    return c;
}

/* 1000:86E1: a dot at ([22D4], [22D0]) in colour [22E4]: points of shapes (8073) and
 * point objects (23AA:5E36) */
void enhanced_probe_dot(void)
{
    Pt v = {(float)(int16_t)rw(SEG_DATA, 0x22D4) + 0.5f, (float)(int16_t)rw(SEG_DATA, 0x22D0) + 0.5f};
    if (exact.n == 1 && same_extent(exact.v, 1, &v, 1)) v = exact.v[0];
    exact.n = 0;
    draw_shape(&v, 1, solid_colour());
}

/* 1000:833A: a line is drawn from ([22D4], [22D0]) to ([22D8], [22E8]) in colour
 * [22E4]; EGA translates it through the table at [3C94] (8423). 3D lines (830F),
 * lines between projected vertices (8046), posts (23AA:5E74) and 2D ones (CCDF) all
 * come here. */
void enhanced_probe_line(void)
{
    Pt v[2];
    v[0].x = (float)(int16_t)rw(SEG_DATA, 0x22D4) + 0.5f;
    v[0].y = (float)(int16_t)rw(SEG_DATA, 0x22D0) + 0.5f;
    v[1].x = (float)(int16_t)rw(SEG_DATA, 0x22D8) + 0.5f;
    v[1].y = (float)(int16_t)rw(SEG_DATA, 0x22E8) + 0.5f;
    if (exact.n == 2 && same_extent(exact.v, 2, v, 2)) memcpy(v, exact.v, sizeof v);
    exact.n = 0;
    draw_shape(v, 2, solid_colour());
}

/* ---- output ------------------------------------------------------------------------ */
static uint32_t rgb(const uint8_t *dac, uint8_t c)
{
    const uint8_t *p = dac + c * 3;
    return 0xFF000000u | (uint32_t)((p[0] << 2 | p[0] >> 4) << 16 | (p[1] << 2 | p[1] >> 4) << 8 |
                                    (p[2] << 2 | p[2] >> 4));
}

void enhanced_frame(uint32_t *out, int w, int h, uint64_t vt, int beam)
{
    static uint8_t pix[320 * 200], pal[768];
    if (w != bw || h != bh) {           /* new size: start over */
        clear_pages();
        bw = w;
        bh = h;
    }
    vga_frame(pix, pal);
    if (beam) vga_beam(vt);
    uint32_t base = display_base();
    Page *pg = enabled && vga.mode == 0x13 ? page_at(base, 0) : NULL;
    int ega_on = enabled && vga.mode != 0x13;
    struct EgaShown *es[KEPT];
    int nes = 0, es_ly = -1;
    uint32_t stride = vga.crtc[0x13] * 2u * 4u;
    static int *col;                    /* output column -> 320 column */
    static int col_w;
    if (col_w != w) {
        free(col);
        col = malloc((size_t)w * sizeof *col);
        if (!col) { col_w = 0; return; }
        for (int x = 0; x < w; x++) col[x] = x * 320 / w;
        col_w = w;
    }
    for (int y = 0; y < h; y++) {
        int ly = y * 200 / h;
        const uint8_t *dac = vga_row_dac(ly, beam);
        const uint8_t *lrow = pix + ly * 320;
        uint32_t *o = out + (size_t)y * (size_t)w;
        if (ega_on && ly != es_ly) {
            nes = shown_row(ly, lrow, es);
            es_ly = ly;
        }
        if (ega_on && nes) {            /* EGA: the copies of the buffer shown, unless changed on screen */
            for (int x = 0; x < w; x++) {
                int lx = col[x];
                uint8_t c = lrow[lx];
                const struct EgaShown *k = NULL;
                for (int i = 0; i < nes && !k; i++)
                    if (lx >= es[i]->x0[ly] && lx < es[i]->x1[ly]) k = es[i];
                uint32_t q = (uint32_t)(ly * 320 + lx);
                if (k && c == k->final[q]) {
                    uint32_t e = k->px[(size_t)y * (size_t)w + (size_t)x], s = e >> 9;
                    c = s > k->last2d[q] && s > k->since[ly] ? ega_colour((uint16_t)(e & 0x1FF), lx, ly) : k->bg[q];
                }
                o[x] = rgb(dac, c);
            }
            continue;
        }
        if (!pg) {
            for (int x = 0; x < w; x++) o[x] = rgb(dac, lrow[col[x]]);
            continue;
        }
        const uint32_t *hrow = pg->px + (size_t)y * (size_t)w;
        uint32_t lbase = base + (uint32_t)ly * stride;
        for (int x = 0; x < w; x++) {
            uint32_t p = (lbase + (uint32_t)col[x]) & (VGA_PIXELS - 1), e = hrow[x], s = e >> 9;
            uint8_t c = s > vga_last2d[p] && s > pg->shown_until ? (uint8_t)e : vga_bg[p];
            o[x] = rgb(dac, c);
        }
    }
}
