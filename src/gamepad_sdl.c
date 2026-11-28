/*
 * Game controllers (any SDL knows: Xbox, PlayStation, MFi, Switch...), on every
 * platform. The game knows only the keyboard, the mouse and an analogue PC joystick,
 * so the pad is turned into keys and the mouse:
 *
 *   left stick        the stick (arrow keys), on past half way
 *   right stick       moves the mouse pointer (the menus; in the cockpit with mouse
 *                     control, M, the pointer is the stick)
 *   A / B             left / right mouse button: click, drag, fire (keyboard control
 *                     fires with the left button too, as Enter)
 *   X                 S, the engine
 *   Y                 keypad 8, look ahead
 *   LB                the next weapon slot: Q, A, Z in turn
 *   RB                keypad ., the external view
 *   LT / RT           - / =, the throttle (or a helicopter's collective)
 *   d-pad up / down   Ctrl / Tab, gun elevation
 *   d-pad left/right  , / ., a helicopter's yaw
 *   Back              keypad 0, the satellite view
 *   Start             Escape; with Back held, enhanced mode (HD) on/off
 *   Share, touchpad   enhanced mode on/off (where the pad has them)
 *   L3 / R3           M / K, mouse or keyboard control
 */
#include <math.h>

#include "gamepad_sdl.h"

#include "platform/pc.h"

typedef struct { int button; unsigned xt; } ButtonKey;

static const ButtonKey button_keys[] = {
    {SDL_GAMEPAD_BUTTON_WEST, 0x1F},           /* S */
    {SDL_GAMEPAD_BUTTON_NORTH, 0x48},          /* keypad 8 */
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0x53}, /* keypad . */
    {SDL_GAMEPAD_BUTTON_DPAD_UP, 0x1D},        /* Ctrl */
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0x0F},      /* Tab */
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0x33},      /* , */
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0x34},     /* . */
    {SDL_GAMEPAD_BUTTON_BACK, 0x52},           /* keypad 0 */
    {SDL_GAMEPAD_BUTTON_START, 0x01},          /* Escape */
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, 0x32},     /* M */
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 0x25},    /* K */
};

/* the left stick's four directions, the triggers: held keys */
enum { LEFT, RIGHT, UP, DOWN, THR_DOWN, THR_UP, NHELD };
static const unsigned held_xt[NHELD] = {0x14B, 0x14D, 0x148, 0x150, 0x0C, 0x0D};
static int held[NHELD];

static int mouse_buttons;               /* bit 0 A, bit 1 B */
static float right_x, right_y;          /* the right stick, -1..1 */
static float mick_x, mick_y;            /* pointer motion left over */
static uint64_t last_ns;
static int weapon_slot;                 /* the slot LB chooses next */

static void send_xt(unsigned xt, int down)
{
    if (xt & 0x100) pc_key(0xE0);
    pc_key((uint8_t)((xt & 0x7F) | (down ? 0 : 0x80)));
}

static void hold(int which, int on)
{
    if (held[which] == on) return;
    held[which] = on;
    send_xt(held_xt[which], on);
}

/* on past 50 %, off below 35 % */
static void axis_pair(float v, int neg, int pos)
{
    hold(neg, held[neg] ? v < -0.35f : v < -0.5f);
    hold(pos, held[pos] ? v > 0.35f : v > 0.5f);
}

int gamepad_event(const SDL_Event *ev)
{
    switch (ev->type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        SDL_OpenGamepad(ev->gdevice.which);
        return 1;
    case SDL_EVENT_GAMEPAD_REMOVED: {
        SDL_Gamepad *pad = SDL_GetGamepadFromID(ev->gdevice.which);
        if (pad) SDL_CloseGamepad(pad);
        for (int i = 0; i < NHELD; i++) hold(i, 0);
        pc_mouse_buttons(mouse_buttons = 0);
        right_x = right_y = 0;
        return 1;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        int down = ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, b = ev->gbutton.button;
        static int back_held, start_hd;
        if (b == SDL_GAMEPAD_BUTTON_BACK) back_held = down;
        if (b == SDL_GAMEPAD_BUTTON_MISC1 || b == SDL_GAMEPAD_BUTTON_TOUCHPAD) return down ? 'G' : 1;
        if (b == SDL_GAMEPAD_BUTTON_START && (back_held || start_hd)) {
            start_hd = down;            /* no Escape for this press */
            return down ? 'G' : 1;
        }
        if (b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_EAST) {
            int bit = b == SDL_GAMEPAD_BUTTON_SOUTH ? 1 : 2;
            mouse_buttons = down ? mouse_buttons | bit : mouse_buttons & ~bit;
            pc_mouse_buttons(mouse_buttons);
        } else if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) {
            static const uint8_t slots[3] = {0x10, 0x1E, 0x2C};     /* Q A Z */
            if (down) {
                pc_press(slots[weapon_slot]);
                weapon_slot = (weapon_slot + 1) % 3;
            }
        } else {
            for (size_t i = 0; i < sizeof button_keys / sizeof button_keys[0]; i++)
                if (button_keys[i].button == b) send_xt(button_keys[i].xt, down);
        }
        return 1;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        float v = (float)ev->gaxis.value / 32767.0f;
        switch (ev->gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: axis_pair(v, LEFT, RIGHT); break;
        case SDL_GAMEPAD_AXIS_LEFTY: axis_pair(v, UP, DOWN); break;
        case SDL_GAMEPAD_AXIS_RIGHTX: right_x = v; break;
        case SDL_GAMEPAD_AXIS_RIGHTY: right_y = v; break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: hold(THR_DOWN, held[THR_DOWN] ? v > 0.25f : v > 0.4f); break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: hold(THR_UP, held[THR_UP] ? v > 0.25f : v > 0.4f); break;
        default: break;
        }
        return 1;
    }
    default:
        return 0;
    }
}

/* the pointer's speed at full deflection, in 320x200 pixels per second */
#define POINTER_SPEED 240.0f

void gamepad_frame(void)
{
    uint64_t now = SDL_GetTicksNS();
    float dt = last_ns ? (float)(now - last_ns) / 1e9f : 0;
    last_ns = now;
    if (dt > 0.1f) dt = 0.1f;
    float x = fabsf(right_x) > 0.15f ? right_x : 0, y = fabsf(right_y) > 0.15f ? right_y : 0;
    if (!x && !y) return;
    /* squared for fine control near the centre; 2 mickeys per pixel */
    mick_x += x * fabsf(x) * POINTER_SPEED * 2 * dt;
    mick_y += y * fabsf(y) * POINTER_SPEED * 2 * dt;
    int dx = (int)mick_x, dy = (int)mick_y;
    mick_x -= (float)dx;
    mick_y -= (float)dy;
    if (dx || dy) pc_mouse_move(dx, dy);
}
