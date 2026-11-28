/* VGA register-level model, a port of the VGA class in tools/emu/pcemu.py. */
#include <string.h>

#include "vga.h"

Vga vga;
uint32_t vga_serial;
int (*vga_3d)(void);
uint32_t vga_last2d[VGA_PIXELS];
uint8_t vga_bg[VGA_PIXELS];
void (*vga_copied)(uint32_t dst, uint32_t src);

/* Accessors called by the recompiled code (declared in rt.h) for A000:0000..FFFF. */
uint8_t vga_mem_read(uint32_t off);
void vga_mem_write(uint32_t off, uint8_t v);

static int chain4(void) { return (vga.seq[4] & 0x08) != 0; }

/* The 256 colour palette the VGA BIOS loads on a mode set (6-bit values). */
static void default_palette(uint8_t *dac)
{
    static const uint8_t ega[16][3] = {
        {0, 0, 0}, {0, 0, 42}, {0, 42, 0}, {0, 42, 42}, {42, 0, 0}, {42, 0, 42}, {42, 21, 0}, {42, 42, 42},
        {21, 21, 21}, {21, 21, 63}, {21, 63, 21}, {21, 63, 63}, {63, 21, 21}, {63, 21, 63}, {63, 63, 21},
        {63, 63, 63}};
    static const uint8_t grey[16] = {0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63};
    static const uint8_t hue[24][3] = {
        {0, 0, 4}, {1, 0, 4}, {2, 0, 4}, {3, 0, 4}, {4, 0, 4}, {4, 0, 3}, {4, 0, 2}, {4, 0, 1},
        {4, 0, 0}, {4, 1, 0}, {4, 2, 0}, {4, 3, 0}, {4, 4, 0}, {3, 4, 0}, {2, 4, 0}, {1, 4, 0},
        {0, 4, 0}, {0, 4, 1}, {0, 4, 2}, {0, 4, 3}, {0, 4, 4}, {0, 3, 4}, {0, 2, 4}, {0, 1, 4}};
    static const uint8_t levels[9][5] = {
        {0, 16, 31, 47, 63}, {31, 39, 47, 55, 63}, {45, 49, 54, 58, 63},
        {0, 7, 14, 21, 28}, {14, 17, 21, 24, 28}, {20, 22, 24, 26, 28},
        {0, 4, 8, 12, 16}, {8, 10, 12, 14, 16}, {11, 12, 13, 15, 16}};
    uint8_t *p = dac;
    for (int i = 0; i < 16; i++, p += 3) memcpy(p, ega[i], 3);
    for (int i = 0; i < 16; i++, p += 3) p[0] = p[1] = p[2] = grey[i];
    for (int l = 0; l < 9; l++)
        for (int h = 0; h < 24; h++, p += 3)
            for (int c = 0; c < 3; c++) p[c] = levels[l][hue[h][c]];
    memset(p, 0, (size_t)(dac + 768 - p));
}

void vga_reset(void)
{
    memset(&vga, 0, sizeof vga);
    vga.seq[2] = 0x0F;
    vga.seq[4] = 0x0E;
    vga.gc[8] = 0xFF;
    vga.mode = 3;
    vga.crtc[0x13] = 40;
}

void vga_clear_records(void)
{
    for (uint32_t p = 0; p < VGA_PIXELS; p++) vga_last2d[p] = vga_serial;
    memset(vga_bg, 0, sizeof vga_bg);
}

void vga_set_mode(uint8_t mode)
{
    vga.mode = mode & 0x7F;
    memset(vga.planes, 0, sizeof vga.planes);
    vga_clear_records();
    vga.crtc[0x0C] = vga.crtc[0x0D] = 0;
    if (vga.mode == 0x13) {
        vga.seq[4] = 0x0E;
        vga.crtc[0x13] = 40;
    } else if (vga.mode == 0x0D) {
        vga.seq[4] = 0x06;
        vga.crtc[0x13] = 20;
    }
    vga.seq[2] = 0x0F;
    memset(vga.gc, 0, sizeof vga.gc);
    vga.gc[8] = 0xFF;
    if (!(mode & 0x80)) default_palette(vga.dac);
}

uint8_t vga_mem_read(uint32_t off)
{
    if (chain4()) return vga.planes[off & 3][off >> 2];
    for (int i = 0; i < 4; i++) vga.latch[i] = vga.planes[i][off];
    vga.latch_off = (uint16_t)off;
    if (vga.gc[5] & 0x08) {         /* read mode 1: colour compare */
        uint8_t cc = vga.gc[2], dc = vga.gc[7], r = 0xFF;
        for (int i = 0; i < 4; i++)
            if (dc & (1 << i)) r &= (uint8_t)~(vga.latch[i] ^ ((cc & (1 << i)) ? 0xFF : 0));
        return r;
    }
    return vga.latch[vga.gc[4] & 3];
}

/* Enhanced-mode bookkeeping after a write that is not the 3D span filler's: the
 * written pixels' colours and the polygon serial they were written at. Only pixels
 * the write changed count: the drivers OR bitmaps (the menu's logo) over the 3D view
 * a whole rectangle at a time. */
static void track_2d(uint32_t off, uint8_t planes, uint8_t bits)
{
    if (vga.mode == 0x13) {             /* pixel = byte offset * 4 + plane */
        for (int i = 0; i < 4; i++)
            if (planes & (1 << i)) {
                uint32_t p = (off * 4 + (uint32_t)i) & (VGA_PIXELS - 1);
                vga_last2d[p] = vga_serial;
                vga_bg[p] = vga.planes[i][off];
            }
        return;
    }
    if (!(planes & 0x0F)) return;       /* planar: pixel = byte offset * 8 + bit, MSB first */
    for (int b = 0; b < 8; b++) {
        if (!(bits & (0x80 >> b))) continue;
        uint32_t p = (off * 8 + (uint32_t)b) & (VGA_PIXELS - 1);
        uint8_t c = 0;
        for (int i = 0; i < 4; i++)
            if (vga.planes[i][off] & (0x80 >> b)) c |= (uint8_t)(1 << i);
        vga_last2d[p] = vga_serial;
        vga_bg[p] = c;
    }
}

/* track_2d for the pixels of byte `off` that differ from `old` (the planes before) */
static void track_changed(uint32_t off, uint8_t planes, const uint8_t *old)
{
    if (vga_3d && vga_3d()) return;
    uint8_t changed_planes = 0, changed_bits = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t d = (uint8_t)(old[i] ^ vga.planes[i][off]);
        if (d) changed_planes |= (uint8_t)(1 << i), changed_bits |= d;
    }
    if (vga.mode == 0x13) {
        if (planes & changed_planes) track_2d(off, planes & changed_planes, 0xFF);
    } else if (changed_bits) {
        track_2d(off, 0x0F, changed_bits);
    }
}

/* A latch copy to byte `off` in the 256 colour modes (write mode 1, or any mode with
 * bit mask 0, as 256.ENC copies its pages): the records go along with the pixels */
static void copy_records(uint32_t off, uint8_t mask)
{
    for (int i = 0; i < 4; i++)
        if (mask & (1 << i)) {
            uint32_t d = (off * 4 + (uint32_t)i) & (VGA_PIXELS - 1);
            uint32_t s = ((uint32_t)vga.latch_off * 4 + (uint32_t)i) & (VGA_PIXELS - 1);
            vga_last2d[d] = vga_last2d[s];
            vga_bg[d] = vga_bg[s];
            if (vga_copied) vga_copied(d, s);
        }
}

void vga_mem_write(uint32_t off, uint8_t val)
{
    if (chain4()) {
        if (vga.seq[2] & (1 << (off & 3))) {
            uint8_t old = vga.planes[off & 3][off >> 2];
            vga.planes[off & 3][off >> 2] = val;
            if (old != val && (!vga_3d || !vga_3d())) {
                vga_last2d[off] = vga_serial;
                vga_bg[off] = val;
            }
        }
        return;
    }
    uint8_t mask = vga.seq[2], old[4];
    for (int i = 0; i < 4; i++) old[i] = vga.planes[i][off];
    int wm = vga.gc[5] & 3;
    if (wm == 1) {
        for (int i = 0; i < 4; i++)
            if (mask & (1 << i)) vga.planes[i][off] = vga.latch[i];
        if (vga.mode == 0x13) copy_records(off, mask);
        else track_changed(off, mask, old);
        return;
    }
    int rot = vga.gc[3] & 7, fn = (vga.gc[3] >> 3) & 3;
    uint8_t bitmask = vga.gc[8];
    if (wm == 0 || wm == 3) {
        val = (uint8_t)((val >> rot) | (val << (8 - rot)));
        if (wm == 3) bitmask &= val;
    }
    for (int i = 0; i < 4; i++) {
        if (!(mask & (1 << i))) continue;
        uint8_t d;
        if (wm == 0)
            d = (vga.gc[1] & (1 << i)) ? ((vga.gc[0] & (1 << i)) ? 0xFF : 0) : val;
        else if (wm == 2)
            d = (val & (1 << i)) ? 0xFF : 0;
        else
            d = (vga.gc[0] & (1 << i)) ? 0xFF : 0;
        uint8_t l = vga.latch[i];
        if (fn == 1) d &= l;
        else if (fn == 2) d |= l;
        else if (fn == 3) d ^= l;
        vga.planes[i][off] = (uint8_t)((d & bitmask) | (l & ~bitmask));
    }
    if (!bitmask && vga.mode == 0x13) copy_records(off, mask);  /* the latches written back: a copy */
    else track_changed(off, mask, old);
}

void vga_frame(uint8_t *pix, uint8_t *pal)
{
    const int w = 320, h = 200;
    unsigned start = (unsigned)vga.crtc[0x0C] << 8 | vga.crtc[0x0D];
    unsigned stride = vga.crtc[0x13] * 2u;
    for (int y = 0; y < h; y++) {
        unsigned row = start + y * stride;
        uint8_t *out = pix + y * w;
        for (int x = 0; x < w; x++) {
            if (vga.mode == 0x13 && chain4()) {
                unsigned a = (unsigned)(y * w + x);
                out[x] = vga.planes[a & 3][a >> 2];
            } else if (vga.mode == 0x13) {          /* unchained 256 colour (mode X/Y) */
                out[x] = vga.planes[x & 3][(row + (x >> 2)) & 0xFFFF];
            } else {                                /* 16 colour planar */
                unsigned a = (row + (x >> 3)) & 0xFFFF;
                uint8_t bit = (uint8_t)(0x80 >> (x & 7)), c = 0;
                for (int i = 0; i < 4; i++)
                    if (vga.planes[i][a] & bit) c |= (uint8_t)(1 << i);
                out[x] = c;
            }
        }
    }
    memcpy(pal, vga.dac, 768);
}

void vga_port_out(uint16_t port, uint8_t v)
{
    switch (port) {
    case 0x3C4: vga.seq_i = v; break;
    case 0x3C5: if (vga.seq_i < 8) vga.seq[vga.seq_i] = v; break;
    case 0x3CE: vga.gc_i = v; break;
    case 0x3CF: if (vga.gc_i < 9) vga.gc[vga.gc_i] = v; break;
    case 0x3D4: case 0x3B4: vga.crtc_i = v; break;
    case 0x3D5: case 0x3B5: if (vga.crtc_i < sizeof vga.crtc) vga.crtc[vga.crtc_i] = v; break;
    case 0x3C8: vga.dac_w = v * 3u; break;
    case 0x3C7: vga.dac_r = v * 3u; break;
    case 0x3C9: vga.dac[vga.dac_w % 768] = v & 0x3F; vga.dac_w++; break;
    default: break;
    }
}

uint8_t vga_port_in(uint16_t port)
{
    switch (port) {
    case 0x3DA: vga.status ^= 0x09; return vga.status;     /* toggle retrace + display enable */
    case 0x3C9: return vga.dac[vga.dac_r++ % 768];
    case 0x3C8: return (uint8_t)(vga.dac_w / 3);   /* write index (PSYG's VGA check) */
    /* the index registers read back as on a real VGA: an interrupt handler that saves
     * and restores the index (the game's timer, during the 3D drawing) put back FFh
     * otherwise, and the interrupted drawing wrote its map or bit mask elsewhere */
    case 0x3C4: return vga.seq_i;
    case 0x3CE: return vga.gc_i;
    case 0x3D4: case 0x3B4: return vga.crtc_i;
    case 0x3C5: return vga.seq_i < 8 ? vga.seq[vga.seq_i] : 0;
    case 0x3CF: return vga.gc_i < 9 ? vga.gc[vga.gc_i] : 0;
    case 0x3D5: case 0x3B5: return vga.crtc_i < sizeof vga.crtc ? vga.crtc[vga.crtc_i] : 0;
    case 0x3CC: return 0x63;
    default: return 0xFF;
    }
}

/* ---- beam ------------------------------------------------------------------------- */
#define FRAME_CLOCKS 17025u             /* 1193182 Hz / 70.086 Hz */
#define FRAME_LINES 449u

static uint64_t beam_frame = ~0ull;
static unsigned rows_done;
static uint8_t row_dac[200][768], shown_dac[200][768];
static int have_rows;

void vga_beam(uint64_t vt)
{
    uint64_t f = vt / FRAME_CLOCKS;
    unsigned line = (unsigned)(vt % FRAME_CLOCKS * FRAME_LINES / FRAME_CLOCKS);
    unsigned row = line < 400 ? line / 2 : 200;
    if (f != beam_frame) {
        if (beam_frame != ~0ull) {
            while (rows_done < 200) memcpy(row_dac[rows_done++], vga.dac, 768);
            memcpy(shown_dac, row_dac, sizeof shown_dac);
            have_rows = 1;
        }
        beam_frame = f;
        rows_done = 0;
    }
    while (rows_done < row) memcpy(row_dac[rows_done++], vga.dac, 768);
}

uint8_t vga_status(uint64_t vt)
{
    uint64_t pos = vt % FRAME_CLOCKS * FRAME_LINES;
    unsigned line = (unsigned)(pos / FRAME_CLOCKS);
    unsigned in_line = (unsigned)(pos % FRAME_CLOCKS);
    int hblank = in_line >= FRAME_CLOCKS * 4 / 5;
    int vretrace = line >= 412 && line < 414;
    return (uint8_t)(((hblank || line >= 400) ? 0x01 : 0) | (vretrace ? 0x08 : 0));
}

const uint8_t *vga_row_dac(int y, int beam)
{
    return beam && have_rows ? shown_dac[y] : vga.dac;
}

void vga_frame_rgba(uint32_t *out, uint64_t vt, int beam)
{
    static uint8_t pix[320 * 200], pal[768];
    vga_frame(pix, pal);
    if (beam) vga_beam(vt);
    for (int y = 0; y < 200; y++) {
        const uint8_t *p = beam && have_rows ? shown_dac[y] : pal;
        for (int x = 0; x < 320; x++) {
            const uint8_t *c = p + pix[y * 320 + x] * 3;
            /* 6-bit DAC to 8 bits: replicate the top bits into the bottom */
            out[y * 320 + x] = 0xFF000000u | (uint32_t)((c[0] << 2 | c[0] >> 4) << 16 |
                                                        (c[1] << 2 | c[1] >> 4) << 8 | (c[2] << 2 | c[2] >> 4));
        }
    }
}
