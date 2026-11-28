/* Roland MPU-401 (UART mode) at ports 330h-331h with an MT-32 / CM-32L behind it,
 * emulated with Munt's mt32emu (LGPL 2.1, linked as a shared library). The synth needs
 * the player's ROM files (docs/PLAYING.txt). Times are virtual PIT clocks (pc_vtime),
 * so the music stays in step with the game; the output joins the AdLib's stream at
 * OPL_RATE. */
#ifndef AG_MT32_H
#define AG_MT32_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Folders to look for the ROM files in, in order; NULL ends the list. Copied. */
void mt32_set_rom_dirs(const char *const *dirs);

/* Is a synth there (its ROMs found)? Without one the ports read as no card. */
int mt32_present(void);
const char *mt32_rom_name(void);        /* "CM-32L" or "MT-32", after mt32_present() */

void mt32_write(uint16_t port, uint8_t v, uint64_t vt);
uint8_t mt32_read(uint16_t port, uint64_t vt);

/* Adds the synth's output to n mono samples whose first is sample `first` (sample i
 * plays at i * PIT_HZ / OPL_RATE, as opl_take counts them) */
void mt32_mix(uint64_t first, int16_t *out, size_t n);

/* Exchanges the card with a second one, for a machine parked by pc_machine_park */
void mt32_swap(void);

#ifdef __cplusplus
}
#endif

#endif
