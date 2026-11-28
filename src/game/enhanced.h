/* Enhanced mode: the 3D view redrawn at the display's resolution (enhanced.c). */
#ifndef AG_ENHANCED_H
#define AG_ENHANCED_H

#include <stdint.h>

/* Starts or stops recording polygons. Recording starts empty: what is on screen
 * shows at the original resolution until the game draws it again. */
void enhanced_enable(int on);
int enhanced_enabled(void);

/* A new screen (or the cockpit) starts: no shape drawn before shows any more. */
void enhanced_new_screen(void);

/* Renders the screen as 0xAARRGGBB pixels at w x h (the whole 320x200 picture,
 * stretched), with the per-row palettes when `beam` (see vga_frame_rgba). The
 * polygon buffers follow the size of the last call: after a change of size,
 * polygons show again once the game redraws them. */
void enhanced_frame(uint32_t *out, int w, int h, uint64_t vt, int beam);

#endif
