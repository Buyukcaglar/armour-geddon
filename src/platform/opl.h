/* AdLib (YM3812 / OPL2) at ports 388h-389h, emulated with ymfm. Times are virtual
 * PIT clocks (pc_vtime), so the music stays in step with the game. */
#ifndef AG_OPL_H
#define AG_OPL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OPL_RATE 49716                  /* 3.579545 MHz / 72 */

void opl_reset(void);
void opl_write(uint16_t port, uint8_t v, uint64_t vt);
uint8_t opl_read(uint16_t port, uint64_t vt);

/* Generates the output up to `vt` into the internal buffer, then moves up to `max`
 * mono samples to `out`; returns the number moved. `first` receives the index of
 * out[0] counted from time 0 (sample i plays at i * PIT_HZ / OPL_RATE). */
size_t opl_take(uint64_t vt, int16_t *out, size_t max, uint64_t *first);

/* Exchanges the card with a second one, for a machine parked by pc_machine_park */
void opl_swap(void);

#ifdef __cplusplus
}
#endif

#endif
