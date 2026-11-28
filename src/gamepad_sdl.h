/* Game controllers as the game's keys and mouse; the mapping is in gamepad_sdl.c. */
#ifndef AG_GAMEPAD_SDL_H
#define AG_GAMEPAD_SDL_H

#include <SDL3/SDL.h>

/* Handles a gamepad event (opening pads as they are connected); 1 if it was one, 'G'
 * for enhanced mode on/off (Back + Start, or Share / the touchpad). */
int gamepad_event(const SDL_Event *ev);

/* Once per frame: the right stick moves the mouse pointer. */
void gamepad_frame(void);

#endif
