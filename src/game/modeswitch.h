/* Switching between the EGA and VGA versions of the game while it runs (modeswitch.c) */
#ifndef AG_MODESWITCH_H
#define AG_MODESWITCH_H

/* Asks for a switch; it happens at the game's next frame, in modeswitch_service. */
void modeswitch_request(void);

/* Call after each pc_run_until: switches if one was asked for and the game is at the
 * point between frames. Returns 1 if it switched. */
int modeswitch_service(void);

int modeswitch_vga(void);               /* the game runs in VGA (else EGA) mode */
char modeswitch_ega_digit(void);        /* the launcher digit of the 16-colour variant in use */

#endif
