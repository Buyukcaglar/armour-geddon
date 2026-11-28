/* The "CRT scanlines" filter (crt.h), after Civ64's present/crt.c. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "crt.h"

#define CRT_T 0.65                  /* ScanlineThinness: 0.5 + 0.05 x "Normal gaps" (3) */
#define CRT_PI2 6.28318530717958
#define LEVELS 256

static int luts_made;
static uint16_t dec[256];           /* sRGB byte -> linear, 0..65535 */
static uint8_t enc[65536];          /* linear -> sRGB byte */
static uint32_t fac[LEVELS][256];   /* 16.16: w f(p) / p for the brightest channel's byte */

static void luts(void)
{
    if (luts_made) return;
    double mid_out = 0.18 / (1.5 - CRT_T), mid_in = 0.18;
    double ty = (mid_out - mid_in) / ((1.0 - mid_in) * mid_out);
    double tz = (mid_in - mid_in * mid_out) / (mid_out - mid_in * mid_out);
    for (int i = 0; i < 256; i++)
        dec[i] = (uint16_t)floor(pow((i / 255.0 + 0.055) / 1.055, 2.4) * 65535.0 + 0.5);
    for (int i = 0; i < 65536; i++) {
        double v = floor((1.055 * pow(i / 65535.0, 1.0 / 2.4) - 0.055) * 255.0 + 0.5);
        enc[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    for (int i = 0; i < LEVELS; i++) {
        double w = i / (double)(LEVELS - 1);
        for (int m = 0; m < 256; m++) {
            double p = w * dec[m] / 65535.0;
            if (p < 1.0 / (256.0 * 65536.0)) p = 1.0 / (256.0 * 65536.0);
            fac[i][m] = (uint32_t)floor(w / (p * ty + tz) * 65536.0 + 0.5);
        }
    }
    luts_made = 1;
}

static double scan(double x)
{
    return cos((x < 0.5 ? x : 0.5) * CRT_PI2) * 0.5 + 0.5;
}

static uint8_t level(double a)       /* a: 0 .. 0.5 scanlines from a scanline's centre */
{
    double w = scan(a * CRT_T) + scan((1.0 - a) * CRT_T);
    return (uint8_t)floor((w > 1.0 ? 1.0 : w) * (LEVELS - 1) + 0.5);
}

void crt_free(Crt *c)
{
    free(c->lvl);
    memset(c, 0, sizeof *c);
}

void crt_set(Crt *c, int h, int fs_h, int lines)
{
    crt_free(c);
    luts();
    if (h < 1) return;
    if (fs_h < 1) fs_h = h;
    if (lines < 1) lines = 1;
    c->h = h;
    c->fs_h = fs_h;
    c->lines = lines;
    /* rows a scanline P = fs_h / lines: kept where P >= 2.25 or 1.4 <= P < 1.75, else the two-row grid */
    long long s = fs_h, n = lines;
    int grid = !(4 * s >= 9 * n || (5 * s >= 7 * n && 4 * s < 7 * n));
    c->lvl = malloc((size_t)h);
    if (!c->lvl) return;
    for (int e = 0; e < h; e++) {
        double py = (e + 0.5) * lines / fs_h;
        double a = grid ? ((e & 1) ? 0.5 : 0.0) : fabs(py - (floor(py) + 0.5));
        c->lvl[e] = level(a);
    }
}

void crt_apply(const Crt *c, uint32_t *pix, int w, int h)
{
    if (!c->lvl || h > c->h) return;
    for (int y = 0; y < h; y++) {
        uint32_t *row = pix + (size_t)y * (size_t)w;
        const uint32_t *f = fac[c->lvl[y]];
        uint32_t last_in = row[0] ^ 1u, last_out = 0;
        for (int x = 0; x < w; x++) {
            uint32_t p = row[x];
            if (p != last_in) {
                uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                uint32_t m = r > g ? r : g;
                m = m > b ? m : b;
                uint32_t k = f[m], v;
                v = (uint32_t)(((uint64_t)dec[r] * k) >> 16); r = enc[v > 65535 ? 65535 : v];
                v = (uint32_t)(((uint64_t)dec[g] * k) >> 16); g = enc[v > 65535 ? 65535 : v];
                v = (uint32_t)(((uint64_t)dec[b] * k) >> 16); b = enc[v > 65535 ? 65535 : v];
                last_in = p;
                last_out = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
            row[x] = last_out;
        }
    }
}
