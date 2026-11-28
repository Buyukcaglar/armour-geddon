/* Sound Blaster 2.0 at 220h, IRQ 7, DMA 1: the DSP's 8-bit single-cycle DMA output
 * (the game's digitized samples) and the 8237 DMA controller's channel registers.
 * The FM part is the OPL2 of opl.h. Times are virtual PIT clocks (pc_vtime). */
#ifndef AG_SB_H
#define AG_SB_H

#include <stddef.h>
#include <stdint.h>

#define SB_BASE 0x220
#define SB_IRQ 7

void sb_reset(void);

/* DSP and mixer ports (SB_BASE + 4..0xF). sb_out returns nonzero if the card raises
 * its interrupt now; interrupts that come later are reported by sb_irq_due. */
uint8_t sb_in(uint16_t port, uint64_t vt);
int sb_out(uint16_t port, uint8_t v, uint64_t vt);

/* 8237 DMA controller ports 00h-0Fh and page registers 81h-87h */
void dma_out(uint16_t port, uint8_t v);
uint8_t dma_in(uint16_t port);

/* Virtual time the card interrupts next (end of a DMA transfer, command F2h), or ~0 */
uint64_t sb_irq_due(void);
void sb_irq_raised(void);               /* the platform raised the end-of-transfer IRQ */

/* Adds the DSP output to `n` samples at OPL_RATE, the first of which is sample
 * number `first` (see opl_take) */
void sb_mix(uint64_t first, int16_t *out, size_t n);

/* Exchanges the card with a second one, for a machine parked by pc_machine_park */
void sb_swap(void);

#endif
