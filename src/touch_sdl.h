/* Touch screen play (iOS, Android, any touch screen): a finger on the picture puts the
 * game's mouse pointer under it and holds the left button; on-screen buttons at the
 * sides send the keys a vehicle needs. See touch_sdl.c. */
#ifndef AG_TOUCH_SDL_H
#define AG_TOUCH_SDL_H

#include <SDL3/SDL.h>

/* Once per frame, before the rest: lays the buttons out in the window's safe area. */
void touch_layout(SDL_Window *win, int ow, int oh);

/* Handles a finger event; 1 if it was one. pic: the game picture's rectangle and
 * ow, oh the render output's size, both in render output pixels. */
int touch_event(SDL_Window *win, const SDL_Event *ev, SDL_FRect pic, int ow, int oh);

/* The width the buttons take at either side while they are shown, 0 otherwise: the
 * picture goes between them. */
float touch_margin(int ow, int oh);

/* A keyboard or a controller is in use: the buttons go (once; KEYS brings them back). */
void touch_hide_once(void);

/* Once per frame: moves the pointer towards the finger, presses the button once there. */
void touch_frame(void);

/* Draws the buttons over the frame, once a finger has touched the screen (HD lit while
 * enhanced mode is on). */
void touch_draw(SDL_Renderer *ren, int ow, int oh);

#endif
