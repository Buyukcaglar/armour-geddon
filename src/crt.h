/*
 * The optional "CRT scanlines" filter of the picture, as Civ64's (Sid Meier's Civilization 64bit,
 * present/crt.c): DOSBox Pure Unleashed's CRT shader with "Only Scanlines", "Normal gaps",
 * "Sharpest", no curvature, reimplemented in portable C (no shader code is used).
 *
 * Each output pixel keeps its own (scaled) colour, multiplied in linear light by its row's scan
 * weight w = own + neighbour (cos(min(0.5, a T) 2 pi) / 2 + 1/2 for the distance a from the
 * nearest scanline's centre and 1 - a, T = 0.65), followed by the shader's tonal curve. The
 * picture is double-scanned: 2 x 200 = 400 scanlines. They are spaced as over the picture's
 * height in full screen (fs_h), so a window shows the same scanlines in screen pixels as full
 * screen; where the period fs_h / 400 gives no clear gap (below 2.25 rows a scanline, except
 * 1.4 .. 1.75), one scanline lies on every two output rows instead.
 */
#ifndef AG_CRT_H
#define AG_CRT_H

#include <stdint.h>

typedef struct Crt {
    int h, fs_h, lines;     /* the table's picture height, full screen height, scanlines */
    uint8_t *lvl;           /* per output row: the scan weight's level (0..255) */
} Crt;

/* the tables for a picture of h rows whose full-screen height is fs_h (< 1: h) */
void crt_set(Crt *c, int h, int fs_h, int lines);
void crt_free(Crt *c);

/* filters the w x h XRGB picture in place (h as crt_set's) */
void crt_apply(const Crt *c, uint32_t *pix, int w, int h);

#endif
