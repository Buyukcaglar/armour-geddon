/*
 * The Windows host window's extras, as Civ64's (Sid Meier's Civilization 64bit): the system menu's
 * items (full screen, enhanced mode, EGA version, 4:3 aspect ratio, CRT scanlines, About) and the
 * About box with the licences, both in the system's light or dark mode.
 */
#ifndef AG_HOST_WIN_H
#define AG_HOST_WIN_H

enum {
    HOSTWIN_NONE,
    HOSTWIN_FULLSCREEN,
    HOSTWIN_ENHANCED,
    HOSTWIN_EGA,
    HOSTWIN_ASPECT,
    HOSTWIN_CRT,
    HOSTWIN_ABOUT,
};

typedef struct HostWinState {
    int fullscreen, enhanced, ega, aspect, crt;
} HostWinState;

/* hwnd: the SDL window's HWND (SDL_PROP_WINDOW_WIN32_HWND_POINTER) */
void hostwin_init(void *hwnd);
/* the items' check marks, from the current state */
void hostwin_state(const HostWinState *s);
/* the next command the player chose in the system menu, HOSTWIN_NONE when none */
int hostwin_command(void);
/* the About box, modal over the window */
void hostwin_about(void);

#endif
