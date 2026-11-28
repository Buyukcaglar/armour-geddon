/* VGA model: four 64 KB planes, latches, write modes 0-3, read modes 0-1, DAC, CRTC start. */
#ifndef AG_VGA_H
#define AG_VGA_H

#include <stdint.h>

typedef struct Vga {
    uint8_t planes[4][0x10000];
    uint8_t latch[4];
    uint16_t latch_off;             /* the offset the latches were loaded from */
    uint8_t seq[8], gc[9], crtc[0x19];
    uint8_t seq_i, gc_i, crtc_i;
    uint8_t dac[768];               /* 6-bit RGB */
    unsigned dac_w, dac_r;
    uint8_t mode;
    uint8_t status;
} Vga;

extern Vga vga;

void vga_reset(void);
void vga_clear_records(void);           /* blank screen: no 2D writes recorded (vga_bg) */
void vga_set_mode(uint8_t mode);    /* INT 10h AH=00; bit 7 keeps the DAC */
void vga_port_out(uint16_t port, uint8_t v);
uint8_t vga_port_in(uint16_t port);

/* Converts the visible 320x200 screen to palette indices (pix) and returns the
 * 6-bit DAC in pal (768 bytes). */
void vga_frame(uint8_t *pix, uint8_t *pal);

/* Beam timing for real-time mode, `vt` in PIT clocks (1193182 Hz). The display runs
 * at 70 Hz with 449 lines per frame, 400 of them visible (each pixel row scanned
 * twice). vga_beam records the DAC per pixel row as the beam passes, so palette
 * changes made by raster interrupts in mid-frame show where they happened. */
void vga_beam(uint64_t vt);
uint8_t vga_status(uint64_t vt);        /* input status register 1 (3DAh) */

/* Renders the screen as 0xAARRGGBB pixels (320x200), using the per-row palettes of
 * the last complete frame when the beam is tracked. */
void vga_frame_rgba(uint32_t *out, uint64_t vt, int beam);

/* The palette (6-bit DAC) row y was shown with: the beam's per-row record of the
 * last complete frame if `beam` and there is one, else the current DAC. */
const uint8_t *vga_row_dac(int y, int beam);

/* Enhanced-mode bookkeeping (src/game/enhanced.c). Pixels are numbered across the
 * 256 KB of video memory: byte offset * 4 + plane in the 256 colour modes, byte
 * offset * 8 + bit (MSB first) in the planar 16 colour modes. For each pixel the
 * VGA keeps the colour of the last write that was not 3D drawing and the shape
 * serial (vga_serial) at that write. vga_3d, if set, tells whether the write being
 * made is 3D drawing; those leave the record alone. */
#define VGA_PIXELS 0x80000u
extern uint32_t vga_serial;
extern int (*vga_3d)(void);
extern uint32_t vga_last2d[VGA_PIXELS];
extern uint8_t vga_bg[VGA_PIXELS];
/* A latch copy in the 256 colour modes (write mode 1, or bit mask 0) copies the source
 * pixel's record to the pixel written, then tells vga_copied, if set (dst, src pixel
 * numbers). */
extern void (*vga_copied)(uint32_t dst, uint32_t src);

#endif
