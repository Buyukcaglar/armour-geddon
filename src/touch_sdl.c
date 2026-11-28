/*
 * Touch screen play: the game wants a mouse and a keyboard, a phone has neither.
 *
 * Pointer: a finger on the picture moves ARMOUR's mouse pointer ([DS:0B90], [DS:0B92],
 * in 320x200 pixels) under it, as the headless key script's M<x>/<y> does: the
 * driver reports the difference as motion, 2 mickeys per pixel, each time the game
 * has read the last motion. The left button goes down once the pointer is there and
 * up with the finger, so a tap clicks and a drag drags (the equipment screen). In the
 * cockpit with mouse control the pointer is the stick, so a finger steers. A second
 * finger on the picture is the right button.
 *
 * Buttons: a column of keys on either side of the picture (over it where the screen
 * has no room beside it): the stick (arrows), gun elevation (Ctrl, Tab), yaw (, .),
 * Escape and the system keyboard (for typing names) on the left; fire (Enter), Space,
 * the engine (S), throttle (= -), the weapon slots (Q A Z), views and the VGA/EGA and
 * enhanced mode switches on the right. While they are shown the picture keeps out of
 * their way (touch_margin), so on a 4:3 tablet it gets smaller; KEYS hides them, all
 * but itself, and gives the picture the whole screen. They appear once
 * the screen is touched (or from the start with AG_TOUCH=1), so a desktop never sees
 * them.
 */
#include <math.h>
#include <string.h>

#include "touch_sdl.h"

#include "game/enhanced.h"
#include "platform/pc.h"
#include "recomp/rt.h"

#define DS 0x3615                       /* ARMOUR's data segment at run time */
#define POINTER_X 0x0B90
#define POINTER_Y 0x0B92

enum { ACT_KEY, ACT_HIDE, ACT_TYPE, ACT_MODE, ACT_HD };

typedef struct {
    int right;                          /* 0: left side, 1: right side */
    float col, row, w, h;               /* in buttons, the column counted from the screen's edge */
    const char *label;
    int action;
    unsigned xt;                        /* ACT_KEY: XT make code, bit 8 for an E0 prefix */
} Button;

static const Button buttons[] = {
    {0, 0, 0, 1, 1, "KEYS", ACT_HIDE, 0},
    {0, 1, 0, 1, 1, "ESC", ACT_KEY, 0x01},
    {0, 2, 0, 1, 1, "TYPE", ACT_TYPE, 0},
    {0, 0, 2, 1, 1, "GUN+", ACT_KEY, 0x1D},
    {0, 1, 2, 1, 1, "GUN-", ACT_KEY, 0x0F},
    {0, 0, 3, 1, 1, "YAW<", ACT_KEY, 0x33},
    {0, 1, 3, 1, 1, "YAW>", ACT_KEY, 0x34},
    {0, 1, 5, 1, 1, "UP", ACT_KEY, 0x148},
    {0, 0, 6, 1, 1, "LEFT", ACT_KEY, 0x14B},
    {0, 2, 6, 1, 1, "RIGHT", ACT_KEY, 0x14D},
    {0, 1, 7, 1, 1, "DOWN", ACT_KEY, 0x150},
    {1, 0, 0, 1, 1, "HD", ACT_HD, 0},
    {1, 1, 0, 1, 1, "VGA", ACT_MODE, 0},
    {1, 0, 1, 1, 1, "OUT", ACT_KEY, 0x53},      /* keypad . : external view */
    {1, 1, 1, 1, 1, "FWD", ACT_KEY, 0x48},      /* keypad 8 : look ahead */
    {1, 2, 1, 1, 1, "MAP", ACT_KEY, 0x52},      /* keypad 0 : satellite view */
    {1, 2, 2, 1, 1, "Q", ACT_KEY, 0x10},
    {1, 1, 2, 1, 1, "A", ACT_KEY, 0x1E},
    {1, 0, 2, 1, 1, "Z", ACT_KEY, 0x2C},
    {1, 2, 3, 1, 1, "ENG", ACT_KEY, 0x1F},
    {1, 1, 3, 1, 1, "M", ACT_KEY, 0x32},
    {1, 0, 3, 1, 1, "K", ACT_KEY, 0x25},
    {1, 1, 4, 1, 1, "THR+", ACT_KEY, 0x0D},
    {1, 0, 4, 1, 1, "THR-", ACT_KEY, 0x0C},
    {1, 2, 7, 1, 1, "SPC", ACT_KEY, 0x39},
    {1, 0, 6, 2, 2, "FIRE", ACT_KEY, 0x1C},
};
#define NBUTTONS (int)(sizeof buttons / sizeof buttons[0])

static int seen;                        /* a finger has touched the screen */
static int hidden;                      /* KEYS: only that button is shown */
static SDL_FingerID held[NBUTTONS];     /* the finger on each button, 0 if none */

static SDL_FingerID pointer_finger, second_finger;
static int target_x, target_y;          /* where the pointer goes, 320x200 pixels */
static int waiting;                     /* frames waited for the pointer to get there */
static int pressed, lifted;             /* left button down; finger already up (a tap) */

/* Where the buttons may go, in render output pixels: the window's safe area, clear of
 * a phone's rounded corners, its camera cut-out and its home indicator. */
static SDL_FRect area;

void touch_layout(SDL_Window *win, int ow, int oh)
{
    area = (SDL_FRect){0, 0, (float)ow, (float)oh};
    SDL_Rect safe;
    int ww = 0, wh = 0;
    if (!SDL_GetWindowSafeArea(win, &safe) || !SDL_GetWindowSize(win, &ww, &wh) || ww <= 0 || wh <= 0
        || safe.w <= 0 || safe.h <= 0)
        return;
    float sx = (float)ow / (float)ww, sy = (float)oh / (float)wh;
    area = (SDL_FRect){(float)safe.x * sx, (float)safe.y * sy, (float)safe.w * sx, (float)safe.h * sy};
}

static float unit(int ow, int oh)
{
    if (area.w <= 0) area = (SDL_FRect){0, 0, (float)ow, (float)oh};
    float u = area.h / 8;
    return fminf(u, area.w / 14);
}

static int shown(void)
{
    static int forced = -1;             /* AG_TOUCH=1: shown from the start */
    if (forced < 0) forced = SDL_getenv("AG_TOUCH") != NULL;
    return seen || forced;
}

void touch_hide_once(void)
{
    static int done;
    if (done || !seen) return;
    done = 1;
    hidden = 1;
}

float touch_margin(int ow, int oh)
{
    if (!shown() || hidden) return 0;
    float u = unit(ow, oh);
    return fmaxf(area.x, (float)ow - area.x - area.w) + 3 * u;
}

static SDL_FRect button_rect(const Button *b, int ow, int oh)
{
    float u = unit(ow, oh);
    (void)ow;
    (void)oh;
    float x = b->right ? area.x + area.w - (b->col + b->w) * u : area.x + b->col * u;
    return (SDL_FRect){x, area.y + b->row * u, b->w * u, b->h * u};
}

static void send_xt(unsigned xt, int down)
{
    if (xt & 0x100) pc_key(0xE0);
    pc_key((uint8_t)((xt & 0x7F) | (down ? 0 : 0x80)));
}

static int is_armour(void) { return rt_program == &recomp_program_armour; }

static void aim(float px, float py, SDL_FRect pic)
{
    int x = (int)((px - pic.x) * 320 / pic.w), y = (int)((py - pic.y) * 200 / pic.h);
    int max_x = rw(DS, 0x01CA) == 2 ? 0x136 : 0x130;
    target_x = x < 0 ? 0 : x > max_x ? max_x : x;
    target_y = y < 0 ? 0 : y > 0xBB ? 0xBB : y;
}

static int button_at(float x, float y, int ow, int oh)
{
    for (int i = 0; i < NBUTTONS; i++) {
        if (hidden && buttons[i].action != ACT_HIDE) continue;
        SDL_FRect r = button_rect(&buttons[i], ow, oh);
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return i;
    }
    return -1;
}

int touch_event(SDL_Window *win, const SDL_Event *ev, SDL_FRect pic, int ow, int oh)
{
    if (ev->type != SDL_EVENT_FINGER_DOWN && ev->type != SDL_EVENT_FINGER_UP
        && ev->type != SDL_EVENT_FINGER_MOTION && ev->type != SDL_EVENT_FINGER_CANCELED)
        return 0;
    if (ev->tfinger.touchID && SDL_GetTouchDeviceType(ev->tfinger.touchID) != SDL_TOUCH_DEVICE_DIRECT)
        return 1;                       /* (touch id 0: AG_SCRIPT's T and U) */                       /* a Mac's trackpad also reports fingers: the mouse does */
    float x = ev->tfinger.x * (float)ow, y = ev->tfinger.y * (float)oh;
    SDL_FingerID id = ev->tfinger.fingerID + 1;     /* Android counts fingers from 0; 0 is "none" here */
    seen = 1;
    if (ev->type == SDL_EVENT_FINGER_DOWN) {
        int i = button_at(x, y, ow, oh);
        if (i >= 0) {
            const Button *b = &buttons[i];
            held[i] = id;
            if (b->action == ACT_KEY) send_xt(b->xt, 1);
            else if (b->action == ACT_HIDE) hidden = !hidden;
            else if (b->action == ACT_TYPE) {
                if (SDL_TextInputActive(win)) SDL_StopTextInput(win);
                else SDL_StartTextInput(win);
            } else return b->action == ACT_MODE ? 'V' : 'G';
            return 1;
        }
        if (!pointer_finger) {
            pointer_finger = id;
            aim(x, y, pic);
            waiting = 0;
            pressed = lifted = 0;
        } else if (!second_finger) {
            second_finger = id;
            pc_mouse_buttons(pressed | 2);
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_FINGER_MOTION) {
        if (id == pointer_finger) aim(x, y, pic);
        return 1;
    }
    /* up or cancelled */
    for (int i = 0; i < NBUTTONS; i++)
        if (held[i] == id) {
            held[i] = 0;
            if (buttons[i].action == ACT_KEY) send_xt(buttons[i].xt, 0);
        }
    if (id == second_finger) {
        second_finger = 0;
        pc_mouse_buttons(pressed);
    }
    if (id == pointer_finger) {
        pointer_finger = 0;
        if (pressed) {
            pressed = 0;
            pc_mouse_buttons(second_finger ? 2 : 0);
        } else
            lifted = 1;             /* a tap: click once the pointer is there */
    }
    return 1;
}

void touch_frame(void)
{
    if (!pointer_finger && !lifted) return;
    if (!is_armour()) {             /* the logo and the films: just the button */
        pc_mouse_buttons(1);
        pc_mouse_buttons(0);
        lifted = 0;
        pressed = 0;
        return;
    }
    int dx = target_x - (int16_t)rw(DS, POINTER_X), dy = target_y - (int16_t)rw(DS, POINTER_Y);
    if ((dx || dy) && pc_mouse_idle()) pc_mouse_move(dx * 2, dy * 2);
    if (pressed) return;
    if ((dx || dy) && ++waiting < 15) return;
    if (lifted) {                   /* the press is latched, so the game still sees it */
        pc_mouse_buttons(1 | (second_finger ? 2 : 0));
        pc_mouse_buttons(second_finger ? 2 : 0);
        lifted = 0;
    } else {
        pc_mouse_buttons(1 | (second_finger ? 2 : 0));
        pressed = 1;
    }
}

void touch_draw(SDL_Renderer *ren, int ow, int oh)
{
    if (!shown()) return;
    float u = unit(ow, oh), inset = u * 0.06f;
    float scale = fmaxf(1, floorf(u / 40));     /* the debug font is 8x8 pixels */
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < NBUTTONS; i++) {
        const Button *b = &buttons[i];
        if (hidden && b->action != ACT_HIDE) continue;
        SDL_FRect r = button_rect(b, ow, oh);
        r.x += inset;
        r.y += inset;
        r.w -= 2 * inset;
        r.h -= 2 * inset;
        int on = held[i] != 0 || (b->action == ACT_HD && enhanced_enabled());
        SDL_SetRenderDrawColor(ren, on ? 200 : 90, on ? 160 : 90, on ? 60 : 90, on ? 200 : 110);
        SDL_RenderFillRect(ren, &r);
        SDL_SetRenderDrawColor(ren, 220, 220, 220, 160);
        SDL_RenderRect(ren, &r);
        size_t n = strlen(b->label);
        float s = fminf(scale, fmaxf(1, floorf(r.w * 0.9f / (float)(n * 8))));
        SDL_SetRenderScale(ren, s, s);
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 230);
        SDL_RenderDebugText(ren, (r.x + r.w / 2) / s - (float)n * 4, (r.y + r.h / 2) / s - 4, b->label);
        SDL_SetRenderScale(ren, 1, 1);
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
}
