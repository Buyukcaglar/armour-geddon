/*
 * Armour-Geddon on SDL3: runs the recompiled game in real time in a window.
 *
 * usage: armour-geddon [--game-dir DIR] [--fullscreen] [--mode N] [--enhanced on|off]
 *                      [--aspect on|off] [--scanlines on|off] [game_dir] [exe] [mode_digit]
 *   --game-dir  the folder of the player's copy (ARMOUR, FILM, PSYG), as launchers give it:
 *               only read; what the game writes goes to Save next to the program (else to
 *               Game in the preference directory). Not found: exit code 1. A run-time
 *               error in the game: exit code 3.
 *   --fullscreen  start in full screen; --mode N as mode_digit
 *   --enhanced, --aspect, --scanlines  the enhanced mode, the 4:3 aspect ratio of the
 *               320x200 picture (off: square pixels, 16:10) and the CRT scanlines filter
 *               (crt.h), each remembered as if chosen in the window
 *   game_dir    directory with the original game files (default: with the game built in
 *               (platform/gamefiles.h), a folder for what it writes in the preference
 *               directory; else this program's own directory if the game is there, else
 *               build/game). Files there take the place of the built-in ones.
 *   exe         the directory of PSYG, FILM and ARMOUR, as shipped or unpacked, run in
 *               the order of the original launcher (default game_dir), or one of them
 *   mode_digit  0 = VGA 256 colours, 1-3 = 16 colour modes, 2 without the intro (default:
 *               the mode last played, else 0)
 *
 * Keys: Alt+Enter toggles full screen, Ctrl+Shift+G the enhanced mode (the 3D
 * view drawn at the window's resolution; on by default, the choice is remembered),
 * Ctrl+Shift+V switches between the VGA and EGA versions of the game while it runs (the
 * mode is remembered too). On Windows the window's system menu (Alt+Space, or a right click
 * on the title bar; platform/win/host_win.c) has these, the 4:3 aspect ratio, the CRT
 * scanlines and the About box. A click in the window captures the mouse for the game's
 * mouse driver; Ctrl+Shift+M releases it. The EDEN code check is answered
 * automatically from the code list the game itself loads.
 *
 * On a phone or tablet (iOS, Android) the game folder is the app's own documents
 * folder (or a folder in it), the window fills the screen, and touch_sdl.c turns
 * fingers into the mouse and the keys. A paired keyboard works as on a desktop, and
 * game controllers (gamepad_sdl.c) everywhere.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <signal.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "game/enhanced.h"
#include "game/modeswitch.h"
#include "launcher.h"
#include "platform/gamefiles.h"
#include "platform/mt32.h"
#include "platform/opl.h"
#include "platform/pc.h"
#include "platform/vga.h"
#include "recomp/rt.h"
#include "gamepad_sdl.h"
#include "touch_sdl.h"
#include "crt.h"

#define IPS 20000000ull                 /* emulated instructions per second */
#define DS 0x3615                       /* ARMOUR data segment at run time */
#if defined(SDL_PLATFORM_IOS) || defined(SDL_PLATFORM_ANDROID)
#define AG_MOBILE 1
#include <unistd.h>
int headless_main(int argc, char **argv);   /* src/headless.c, built in as a test mode */
#endif
#if defined(_WIN32) && !defined(AG_MOBILE)
#define AG_HOSTWIN 1
#include "platform/win/host_win.h"
#endif

/* SDL scancode -> PC/XT set 1 make code; bit 8 marks an E0-prefixed key. */
static unsigned xt_scancode(SDL_Scancode sc)
{
    static const struct { SDL_Scancode sdl; unsigned xt; } map[] = {
        {SDL_SCANCODE_ESCAPE, 0x01}, {SDL_SCANCODE_1, 0x02}, {SDL_SCANCODE_2, 0x03}, {SDL_SCANCODE_3, 0x04},
        {SDL_SCANCODE_4, 0x05}, {SDL_SCANCODE_5, 0x06}, {SDL_SCANCODE_6, 0x07}, {SDL_SCANCODE_7, 0x08},
        {SDL_SCANCODE_8, 0x09}, {SDL_SCANCODE_9, 0x0A}, {SDL_SCANCODE_0, 0x0B}, {SDL_SCANCODE_MINUS, 0x0C},
        {SDL_SCANCODE_EQUALS, 0x0D}, {SDL_SCANCODE_BACKSPACE, 0x0E}, {SDL_SCANCODE_TAB, 0x0F},
        {SDL_SCANCODE_Q, 0x10}, {SDL_SCANCODE_W, 0x11}, {SDL_SCANCODE_E, 0x12}, {SDL_SCANCODE_R, 0x13},
        {SDL_SCANCODE_T, 0x14}, {SDL_SCANCODE_Y, 0x15}, {SDL_SCANCODE_U, 0x16}, {SDL_SCANCODE_I, 0x17},
        {SDL_SCANCODE_O, 0x18}, {SDL_SCANCODE_P, 0x19}, {SDL_SCANCODE_LEFTBRACKET, 0x1A},
        {SDL_SCANCODE_RIGHTBRACKET, 0x1B}, {SDL_SCANCODE_RETURN, 0x1C}, {SDL_SCANCODE_LCTRL, 0x1D},
        {SDL_SCANCODE_A, 0x1E}, {SDL_SCANCODE_S, 0x1F}, {SDL_SCANCODE_D, 0x20}, {SDL_SCANCODE_F, 0x21},
        {SDL_SCANCODE_G, 0x22}, {SDL_SCANCODE_H, 0x23}, {SDL_SCANCODE_J, 0x24}, {SDL_SCANCODE_K, 0x25},
        {SDL_SCANCODE_L, 0x26}, {SDL_SCANCODE_SEMICOLON, 0x27}, {SDL_SCANCODE_APOSTROPHE, 0x28},
        {SDL_SCANCODE_GRAVE, 0x29}, {SDL_SCANCODE_LSHIFT, 0x2A}, {SDL_SCANCODE_BACKSLASH, 0x2B},
        {SDL_SCANCODE_Z, 0x2C}, {SDL_SCANCODE_X, 0x2D}, {SDL_SCANCODE_C, 0x2E}, {SDL_SCANCODE_V, 0x2F},
        {SDL_SCANCODE_B, 0x30}, {SDL_SCANCODE_N, 0x31}, {SDL_SCANCODE_M, 0x32}, {SDL_SCANCODE_COMMA, 0x33},
        {SDL_SCANCODE_PERIOD, 0x34}, {SDL_SCANCODE_SLASH, 0x35}, {SDL_SCANCODE_RSHIFT, 0x36},
        {SDL_SCANCODE_KP_MULTIPLY, 0x37}, {SDL_SCANCODE_LALT, 0x38}, {SDL_SCANCODE_SPACE, 0x39},
        {SDL_SCANCODE_CAPSLOCK, 0x3A}, {SDL_SCANCODE_F1, 0x3B}, {SDL_SCANCODE_F2, 0x3C}, {SDL_SCANCODE_F3, 0x3D},
        {SDL_SCANCODE_F4, 0x3E}, {SDL_SCANCODE_F5, 0x3F}, {SDL_SCANCODE_F6, 0x40}, {SDL_SCANCODE_F7, 0x41},
        {SDL_SCANCODE_F8, 0x42}, {SDL_SCANCODE_F9, 0x43}, {SDL_SCANCODE_F10, 0x44},
        {SDL_SCANCODE_NUMLOCKCLEAR, 0x45}, {SDL_SCANCODE_SCROLLLOCK, 0x46}, {SDL_SCANCODE_KP_7, 0x47},
        {SDL_SCANCODE_KP_8, 0x48}, {SDL_SCANCODE_KP_9, 0x49}, {SDL_SCANCODE_KP_MINUS, 0x4A},
        {SDL_SCANCODE_KP_4, 0x4B}, {SDL_SCANCODE_KP_5, 0x4C}, {SDL_SCANCODE_KP_6, 0x4D},
        {SDL_SCANCODE_KP_PLUS, 0x4E}, {SDL_SCANCODE_KP_1, 0x4F}, {SDL_SCANCODE_KP_2, 0x50},
        {SDL_SCANCODE_KP_3, 0x51}, {SDL_SCANCODE_KP_0, 0x52}, {SDL_SCANCODE_KP_PERIOD, 0x53},
        {SDL_SCANCODE_F11, 0x57}, {SDL_SCANCODE_F12, 0x58},
        {SDL_SCANCODE_RCTRL, 0x11D}, {SDL_SCANCODE_RALT, 0x138}, {SDL_SCANCODE_KP_ENTER, 0x11C},
        {SDL_SCANCODE_KP_DIVIDE, 0x135}, {SDL_SCANCODE_HOME, 0x147}, {SDL_SCANCODE_UP, 0x148},
        {SDL_SCANCODE_PAGEUP, 0x149}, {SDL_SCANCODE_LEFT, 0x14B}, {SDL_SCANCODE_RIGHT, 0x14D},
        {SDL_SCANCODE_END, 0x14F}, {SDL_SCANCODE_DOWN, 0x150}, {SDL_SCANCODE_PAGEDOWN, 0x151},
        {SDL_SCANCODE_INSERT, 0x152}, {SDL_SCANCODE_DELETE, 0x153},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i].sdl == sc) return map[i].xt;
    return 0;
}

static void send_key(SDL_Scancode sc, int down)
{
    unsigned xt = xt_scancode(sc);
    if (!xt) return;
    if (xt & 0x100) pc_key(0xE0);
    pc_key((uint8_t)((xt & 0x7F) | (down ? 0 : 0x80)));
}

/* Settings kept between runs: one "key=value" per line in settings.ini in the
 * user's preference directory (%APPDATA%\Psygnosis\Armour-Geddon on Windows). */
static char *settings_path(void)
{
    static char path[1024];
    if (!path[0]) {
        char *dir = SDL_GetPrefPath("Psygnosis", "Armour-Geddon");
        if (!dir) return NULL;
        snprintf(path, sizeof path, "%ssettings.ini", dir);
        SDL_free(dir);
    }
    return path;
}

static int setting_enhanced = 1;        /* enhanced mode, on unless turned off */
static char setting_mode[2] = "0";      /* the mode digit last played */
static char setting_game_dir[1024];     /* the game folder chosen in the folder dialog */
static char setting_mt32_roms[1024];    /* a folder with the Roland MT-32 / CM-32L ROMs */
static int setting_aspect = 1;          /* 320x200 shown at 4:3, as on a CRT (else square pixels) */
static int setting_crt = 0;             /* the CRT scanlines filter (crt.h) */

static void settings_load(void)
{
    const char *path = settings_path();
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[1100];
    int v;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "enhanced=%d", &v) == 1) setting_enhanced = v != 0;
        else if (sscanf(line, "aspect=%d", &v) == 1) setting_aspect = v != 0;
        else if (sscanf(line, "crt=%d", &v) == 1) setting_crt = v != 0;
        else if (sscanf(line, "mode=%d", &v) == 1 && v >= 0 && v <= 3) setting_mode[0] = (char)('0' + v);
        else if (!strncmp(line, "game_dir=", 9)) snprintf(setting_game_dir, sizeof setting_game_dir, "%s", line + 9);
        else if (!strncmp(line, "mt32_roms=", 10)) snprintf(setting_mt32_roms, sizeof setting_mt32_roms, "%s", line + 10);
    }
    fclose(f);
}

static void settings_save(void)
{
    const char *path = settings_path();
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f) return;
    fprintf(f, "enhanced=%d\nmode=%c\naspect=%d\ncrt=%d\n", setting_enhanced, setting_mode[0], setting_aspect,
            setting_crt);
    if (setting_game_dir[0]) fprintf(f, "game_dir=%s\n", setting_game_dir);
    if (setting_mt32_roms[0]) fprintf(f, "mt32_roms=%s\n", setting_mt32_roms);
    fclose(f);
}

static uint64_t note_until;             /* "HD ON" / "HD OFF" shows until then */

/* The HD button, a pad's Back + Start, Ctrl+Shift+G: enhanced mode on or off, kept for the next run */
static void toggle_enhanced(void)
{
    enhanced_enable(!enhanced_enabled());
    setting_enhanced = enhanced_enabled();
    settings_save();
    SDL_Log("enhanced mode %s", setting_enhanced ? "on" : "off");
    note_until = SDL_GetTicksNS() + 1500000000ull;
}

/* A default path: relative to the current directory (the repository), or else to
 * the executable's (build/cmake when started by a double click). */
static const char *default_path(const char *rel, char *buf, size_t size)
{
    if (SDL_GetPathInfo(rel, NULL)) return rel;
    const char *base = SDL_GetBasePath();
    if (!base) return rel;
    snprintf(buf, size, "%s../../%s", base, rel);
    return SDL_GetPathInfo(buf, NULL) ? buf : rel;
}

static int has_game(const char *dir)
{
    char path[1100];
    size_t n = strlen(dir);
    snprintf(path, sizeof path, "%s%sARMOUR", dir, n && (dir[n - 1] == '/' || dir[n - 1] == '\\') ? "" : "/");
    return SDL_GetPathInfo(path, NULL);
}

static void SDLCALL folder_chosen(void *userdata, const char *const *files, int filter)
{
    (void)filter;
    int *state = userdata;
    if (files && files[0]) {
        snprintf(setting_game_dir, sizeof setting_game_dir, "%s", files[0]);
        *state = 1;
    } else
        *state = 2;
}

/* Asks for the game folder until one with the game is chosen; 0 if cancelled */
static int ask_game_dir(void)
{
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return 0;
    for (;;) {
        int state = 0;
        SDL_ShowOpenFolderDialog(folder_chosen, &state, NULL, NULL, false);
        while (!state) {
            SDL_PumpEvents();
            SDL_Delay(10);
        }
        if (state == 2) return 0;
        if (has_game(setting_game_dir)) return 1;
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Armour-Geddon",
                                 "That folder has no ARMOUR file. Choose the folder of the DOS game.", NULL);
    }
}

#ifdef AG_MOBILE
/* The app's documents folder, where the player copies the game: iOS's Files app shows
 * it as "Armour-Geddon"; on Android it is Android/data/<package>/files. */
static const char *documents_dir(void)
{
#ifdef SDL_PLATFORM_ANDROID
    return SDL_GetAndroidExternalStoragePath();
#else
    return SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
#endif
}
#endif

/* With the game built in (gamefiles.h) the game folder only holds what the game writes,
 * saved games and SOUND.CFG: the app's documents folder on a phone or tablet, else the
 * folder Game in the preference directory (%APPDATA%\Psygnosis\Armour-Geddon\Game,
 * ~/Library/Application Support/Psygnosis/Armour-Geddon/Game). */
static const char *builtin_game_dir(char *buf, size_t size)
{
#ifdef AG_MOBILE
    snprintf(buf, size, "%s", documents_dir() ? documents_dir() : ".");
#else
    char *pref = SDL_GetPrefPath("Psygnosis", "Armour-Geddon");
    snprintf(buf, size, "%sGame", pref ? pref : "");
    SDL_free(pref);
    SDL_CreateDirectory(buf);
#endif
    return buf;
}

#ifdef AG_MOBILE

static SDL_EnumerationResult SDLCALL find_game(void *userdata, const char *dir, const char *name)
{
    char path[1100];
    snprintf(path, sizeof path, "%s%s", dir, name);
    if (!has_game(path)) return SDL_ENUM_CONTINUE;
    snprintf(userdata, 1024, "%s", path);
    return SDL_ENUM_SUCCESS;
}

/* The documents folder if the game is there, else the first folder in it with the game;
 * until there is one, a message says where to put it. */
static const char *default_game_dir(char *buf, size_t size)
{
    (void)size;
    for (int told = 0;; told = 1) {
        const char *docs = documents_dir();
        if (!docs) return "";
        snprintf(buf, 1024, "%s", docs);
        if (has_game(buf)) return buf;
        if (SDL_EnumerateDirectory(docs, find_game, buf) && has_game(buf)) return buf;
        if (!told) {
            char msg[1400];
            snprintf(msg, sizeof msg, "Copy the folder of the DOS game (with the files ARMOUR, FILM and PSYG) "
#ifdef SDL_PLATFORM_ANDROID
                     "into %s"
#else
                     "into Armour-Geddon's folder in the Files app (On My iPhone / iPad), or with the "
                     "Finder from a Mac. (%s)"
#endif
                     "\n\nThe game starts once it is there.", docs);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Armour-Geddon", msg, NULL);
        }
        SDL_Delay(1000);
    }
}
#else
/* The game's directory: this program's own when installed next to the game files (on
 * macOS, the folder holding the .app), the one chosen before, the repository's
 * build/game, or else the player chooses it. */
static const char *default_game_dir(char *buf, size_t size)
{
    const char *base = SDL_GetBasePath();
    if (base) {
        snprintf(buf, size, "%s", base);
        if (has_game(buf)) return buf;
#ifdef __APPLE__
        snprintf(buf, size, "%s../../../", base);     /* X.app/Contents/Resources/ */
        if (has_game(buf)) return buf;
#endif
    }
    if (setting_game_dir[0] && has_game(setting_game_dir)) return setting_game_dir;
    const char *dev = default_path("build/game", buf, size);
    if (has_game(dev)) return dev;
    if (ask_game_dir()) {
        settings_save();
        return setting_game_dir;
    }
    return dev;
}
#endif

#ifndef AG_MOBILE
/* 1 if a file can be made in the folder */
static int writable_dir(const char *dir)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/.write-test", dir);
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fclose(f);
    remove(path);
    return 1;
}

/* With the player's copy read from its own folder (--game-dir, or the folder chosen), what
 * the game writes (saved games, SOUND.CFG) goes to the folder Save next to this program,
 * or, where that cannot be written (or on macOS, inside the .app), to Game in the
 * preference directory, as with the game built in. The player's folder is never changed. */
static const char *save_dir(char *buf, size_t size)
{
#ifndef __APPLE__
    const char *base = SDL_GetBasePath();
    if (base) {
        snprintf(buf, size, "%sSave", base);
        SDL_CreateDirectory(buf);
        if (writable_dir(buf)) return buf;
    }
#endif
    return builtin_game_dir(buf, size);
}
#endif

/* Where the Roland's ROM files may be: AG_MT32_ROMS, mt32_roms= in settings.ini, the
 * game folder and its ROMS folder, the player's folder of the game (when it is read from
 * there) and its ROMS folder, this program's folder and its ROMS folder, and the ROMS
 * folder in the preference directory */
static void set_rom_dirs(const char *game_dir, const char *source_dir)
{
    static char game_roms[1100], source_roms[1100], base_roms[1100], pref_roms[1100];
    const char *base = SDL_GetBasePath();
    char *pref = SDL_GetPrefPath("Psygnosis", "Armour-Geddon");
    snprintf(game_roms, sizeof game_roms, "%s/ROMS", game_dir);
    snprintf(source_roms, sizeof source_roms, "%s/ROMS", source_dir ? source_dir : game_dir);
    snprintf(base_roms, sizeof base_roms, "%sROMS", base ? base : "");
    snprintf(pref_roms, sizeof pref_roms, "%sROMS", pref ? pref : "");
    SDL_free(pref);
    const char *dirs[] = {getenv("AG_MT32_ROMS") ? getenv("AG_MT32_ROMS") : "", setting_mt32_roms, game_dir,
                          game_roms, source_dir ? source_dir : "", source_roms, base ? base : "",
                          base ? base_roms : "", pref_roms, NULL};
    mt32_set_rom_dirs(dirs);
}

/* A run-time error in the game (an instruction the runtime cannot run, a divide error)
 * ends the program with exit code 3, which launchers report */
static void on_abort(int sig)
{
    (void)sig;
    fflush(stderr);
    _Exit(3);
}

static void usage(void)
{
    printf("usage: armour-geddon [--game-dir DIR] [--fullscreen] [--mode 0-3] [--enhanced on|off]\n"
           "                     [game_dir [exe [mode]]]\n"
           "  --game-dir DIR  the folder of your copy of the DOS game (with ARMOUR, FILM and PSYG);\n"
           "                  it is only read, what the game writes goes to the folder Save\n"
           "  --fullscreen    start in full screen (Alt+Enter switches)\n"
           "  --mode N        0 = VGA 256 colours, 1-3 = the 16-colour modes (2 without the intro)\n"
           "  --enhanced on|off  the 3D view at the window's resolution (Ctrl+Shift+G switches)\n"
           "  --aspect on|off    320x200 shown at 4:3 as on a CRT (on), or with square pixels\n"
           "  --scanlines on|off the CRT scanlines filter\n");
}

int main(int argc, char **argv)
{
    static char dir_buf[1024], src_buf[1024];
    settings_load();
    signal(SIGABRT, on_abort);
    /* the options launchers use; the rest are the positional arguments below */
    static char *pos[8];
    int npos = 0, fullscreen = 0;
    const char *opt_game = NULL, *opt_mode = NULL;
    pos[npos++] = argv[0];
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game-dir") && i + 1 < argc) opt_game = argv[++i];
        else if (!strcmp(argv[i], "--fullscreen")) fullscreen = 1;
        else if (!strcmp(argv[i], "--window")) fullscreen = 0;
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc) opt_mode = argv[++i];
        else if (!strcmp(argv[i], "--enhanced") && i + 1 < argc) {
            const char *v = argv[++i];  /* on|off, kept as if switched with Ctrl+Shift+G */
            setting_enhanced = !strcmp(v, "on") || !strcmp(v, "1");
            settings_save();
        }
        else if ((!strcmp(argv[i], "--aspect") || !strcmp(argv[i], "--scanlines")) && i + 1 < argc) {
            int on = !strcmp(argv[i + 1], "on") || !strcmp(argv[i + 1], "1");
            if (argv[i][2] == 'a') setting_aspect = on;
            else setting_crt = on;
            i++;
            settings_save();
        }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        else if (!strncmp(argv[i], "-psn", 4)) continue;   /* old macOS Finder launches */
        else if (!strncmp(argv[i], "--", 2)) fprintf(stderr, "unknown option %s ignored\n", argv[i]);
        else if (npos < 7) pos[npos++] = argv[i];
    }
    pos[npos] = NULL;
    argc = npos;
    argv = pos;
    if (opt_mode && (opt_mode[0] < '0' || opt_mode[0] > '3' || opt_mode[1])) {
        fprintf(stderr, "--mode takes 0, 1, 2 or 3\n");
        opt_mode = NULL;
    }
    const char *source_dir = NULL;      /* the player's copy, read from its own folder */
#ifdef AG_MOBILE
    /* arguments (for testing: xcrun devicectl ... launch <id> . ARMOUR 0) are relative to
     * the documents folder; AG_HEADLESS=1 runs ag_headless's main there instead
     * (deterministic, to compare a device with a desktop) */
    if (getenv("AG_HEADLESS") && documents_dir() && chdir(documents_dir()) == 0)
        return headless_main(argc, argv);
    static char arg_dir[1100], arg_exe[1100];
    if (argc > 1 && argv[1][0] != '/') {
        snprintf(arg_dir, sizeof arg_dir, "%s/%s", documents_dir(), argv[1]);
        argv[1] = arg_dir;
    }
    if (argc > 2 && argv[2][0] != '/') {
        snprintf(arg_exe, sizeof arg_exe, "%s/%s", argv[1], argv[2]);
        argv[2] = arg_exe;
    }
#endif
    const char *dir;
    if (opt_game) {                     /* a launcher's: the player's copy, never written to */
        if (game_files_load_dir(opt_game)) {
            char msg[1400];
            snprintf(msg, sizeof msg, "The game's files ARMOUR, FILM and PSYG were not found in %s. "
                     "Choose the folder of your copy of the DOS game Armour-Geddon.", opt_game);
            fprintf(stderr, "%s\n", msg);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Armour-Geddon", msg, NULL);
            return 1;
        }
        source_dir = opt_game;
#ifdef AG_MOBILE
        dir = builtin_game_dir(dir_buf, sizeof dir_buf);
#else
        dir = save_dir(dir_buf, sizeof dir_buf);
#endif
    } else if (argc > 1) {
        dir = argv[1];                  /* a game folder used as it is (development) */
    } else if (game_files_complete()) {
        dir = builtin_game_dir(dir_buf, sizeof dir_buf);
    } else {
        dir = default_game_dir(dir_buf, sizeof dir_buf);
#ifndef AG_MOBILE
        /* the player's copy: read from its folder, written to Save */
        if (game_files_in_dir(dir) && !game_files_load_dir(dir)) {
            snprintf(src_buf, sizeof src_buf, "%s", dir);
            source_dir = src_buf;
            dir = save_dir(dir_buf, sizeof dir_buf);
        }
#endif
    }
    if (source_dir) fprintf(stderr, "game files from %s, saves in %s\n", source_dir, dir);
    const char *exe = argc > 2 ? argv[2] : dir;
    const char *digit = argc > 3 ? argv[3] : opt_mode ? opt_mode : setting_mode;
    char tail[8];
    snprintf(tail, sizeof tail, " %s", digit);
    Launcher launcher, *launch = NULL;
    pc_mouse_enable(1);
    set_rom_dirs(dir, source_dir);
    SDL_PathInfo info;
    int is_file = SDL_GetPathInfo(exe, &info) && info.type == SDL_PATHTYPE_FILE;
    rt_program = is_file ? rt_find_program(exe) : NULL;     /* a folder may be called ARMOUR */
    if (rt_program) {                   /* one program */
        launcher_memory_plan();
        if (pc_init(dir, exe, tail)) return 1;
        if (rt_program == &recomp_program_film) pc_set_video_mode(0x13);
    } else {                            /* the directory of all three: the launcher's sequence */
        if (launcher_start(&launcher, dir, exe, digit[0])) {
            char msg[1200];
            snprintf(msg, sizeof msg, "%s: no PSYG, FILM and ARMOUR there", exe);
            fprintf(stderr, "%s\n", msg);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Armour-Geddon", msg, NULL);
            return 1;
        }
        launch = &launcher;
    }
    pc_set_realtime(IPS);
    if (getenv("AG_ORIGINAL")) rt_natives = 0;          /* recompiled originals only */
    if (getenv("AG_VERIFY")) rt_set_verify(getenv("AG_VERIFY"));

    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");      /* touch_sdl.c handles fingers */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    enhanced_enable(setting_enhanced);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 3;
    }
#ifdef AG_MOBILE
    SDL_WindowFlags win_flags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    (void)fullscreen;
#else
    SDL_WindowFlags win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
                              | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
#endif
    SDL_Window *win = SDL_CreateWindow("Armour-Geddon", 960, 720, win_flags);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, NULL) : NULL;
    if (!ren) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 3;
    }
    SDL_SetRenderVSync(ren, 1);
#ifdef AG_HOSTWIN
    hostwin_init(SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL));
#endif
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 320, 200);
#if SDL_VERSION_ATLEAST(3, 4, 0)
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_PIXELART);
#else
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
#endif
    SDL_Texture *hd_tex = NULL;         /* enhanced mode or scanlines: the size of the picture on screen */
    uint32_t *hd = NULL;
    int hd_w = 0, hd_h = 0;
    Crt crt = {0};

    /* AdLib output: mono at the chip's native rate; SDL converts for the device */
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, OPL_RATE};
    SDL_AudioStream *audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (audio) SDL_ResumeAudioStreamDevice(audio);
    else fprintf(stderr, "no audio: %s\n", SDL_GetError());
    static int16_t samples[OPL_RATE / 4];

    static uint32_t frame[320 * 200];
    uint64_t t0 = SDL_GetTicksNS(), vt0 = pc_vtime();
    int eden = 0, running = 1;
    /* AG_SCRIPT, for testing the window build: comma separated <seconds>:<action>, the
     * action a key's scan code (hex, pressed and released), S (switch EGA/VGA), G
     * (enhanced mode on/off), A (4:3 aspect on/off), C (CRT scanlines on/off), F (full screen on/off), P<file> (save the window's picture as BMP; a relative name in the game folder), R<file>
     * (the same for the 320x200 frame of the original mode),
     * T<x>/<y> (a finger down at that 320x200 pixel), D<x>/<y> (it moves there), U (it lifts),
     * M<x>/<y> (the game's mouse pointer to that pixel, in ARMOUR), b<n> (mouse buttons: 1 left,
     * 2 right, 0 none) or Q (quit) */
    const char *script = getenv("AG_SCRIPT");
    double script_at = script ? strtod(script, NULL) : 0;
    uint64_t script_t0 = SDL_GetTicksNS();
    int captured = 0, buttons = 0;
    float pic_w = 960, pic_h = 720, mick_x = 0, mick_y = 0;    /* picture size, motion left over */
    SDL_FRect dst = {0, 0, 960, 720};   /* the picture in render output pixels */
    int ow = 960, oh = 720;             /* the render output's size */
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            int touched = touch_event(win, &ev, dst, ow, oh);
            if (touched == 'G') toggle_enhanced();
            else if (touched == 'V') modeswitch_request();
            if (touched) continue;
            int pad = gamepad_event(&ev);
            if (pad) {
                if (pad == 'G') toggle_enhanced();
                if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) touch_hide_once();
                continue;
            }
            /* a real keyboard (not the on-screen one, which types only into names) */
            if (ev.type == SDL_EVENT_KEY_DOWN && !SDL_TextInputActive(win)) touch_hide_once();
            if (ev.type == SDL_EVENT_QUIT) running = 0;
            else if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) {
                int down = ev.type == SDL_EVENT_KEY_DOWN;
                if (down && ev.key.scancode == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT)) {
                    SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
                    continue;
                }
                if (ev.key.scancode == SDL_SCANCODE_G && (ev.key.mod & SDL_KMOD_CTRL) && (ev.key.mod & SDL_KMOD_SHIFT)) {
                    if (down && !ev.key.repeat) toggle_enhanced();
                    continue;
                }
                if (ev.key.scancode == SDL_SCANCODE_V && (ev.key.mod & SDL_KMOD_CTRL) && (ev.key.mod & SDL_KMOD_SHIFT)) {
                    if (down && !ev.key.repeat) modeswitch_request();
                    continue;
                }
                if (ev.key.scancode == SDL_SCANCODE_M && (ev.key.mod & SDL_KMOD_CTRL) && (ev.key.mod & SDL_KMOD_SHIFT)) {
                    if (down && captured) {
                        SDL_SetWindowRelativeMouseMode(win, false);
                        captured = 0;
                        pc_mouse_buttons(buttons = 0);
                    }
                    continue;
                }
                if (!ev.key.repeat) send_key(ev.key.scancode, down);
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                int down = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                if (!captured) {                /* the first click only captures the mouse */
                    if (down && ev.button.button == SDL_BUTTON_LEFT) {
                        SDL_SetWindowRelativeMouseMode(win, true);
                        captured = 1;
                    }
                    continue;
                }
                int bit = ev.button.button == SDL_BUTTON_LEFT ? 1 : ev.button.button == SDL_BUTTON_RIGHT ? 2
                        : ev.button.button == SDL_BUTTON_MIDDLE ? 4 : 0;
                buttons = down ? buttons | bit : buttons & ~bit;
                pc_mouse_buttons(buttons);
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION && captured) {
                /* 2 mickeys per 320x200 pixel of the picture on screen */
                mick_x += ev.motion.xrel * 640.0f / pic_w;
                mick_y += ev.motion.yrel * 400.0f / pic_h;
                int dx = (int)mick_x, dy = (int)mick_y;
                mick_x -= (float)dx;
                mick_y -= (float)dy;
                if (dx || dy) pc_mouse_move(dx, dy);
            } else if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST && captured) {
                SDL_SetWindowRelativeMouseMode(win, false);
                captured = 0;
                pc_mouse_buttons(buttons = 0);
            }
        }
#ifdef AG_HOSTWIN
        for (int cmd; (cmd = hostwin_command()) != HOSTWIN_NONE;) {
            if (cmd == HOSTWIN_FULLSCREEN)
                SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
            else if (cmd == HOSTWIN_ENHANCED) toggle_enhanced();
            else if (cmd == HOSTWIN_EGA) modeswitch_request();
            else if (cmd == HOSTWIN_ASPECT || cmd == HOSTWIN_CRT) {
                if (cmd == HOSTWIN_ASPECT) setting_aspect = !setting_aspect;
                else setting_crt = !setting_crt;
                settings_save();
            } else if (cmd == HOSTWIN_ABOUT) {  /* modal: the game waits meanwhile */
                if (captured) {
                    SDL_SetWindowRelativeMouseMode(win, false);
                    captured = 0;
                    pc_mouse_buttons(buttons = 0);
                }
                hostwin_about();
            }
        }
        hostwin_state(&(HostWinState){(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0, enhanced_enabled(),
                                      !modeswitch_vga(), setting_aspect, setting_crt});
#endif
        /* run the game up to the host clock; after a stall, resume instead of catching up */
        uint64_t target = vt0 + (SDL_GetTicksNS() - t0) / 1000 * PIT_HZ / 1000000;
        if (target > pc_vtime() + PIT_HZ / 10) {
            vt0 = pc_vtime();
            t0 = SDL_GetTicksNS();
            target = vt0 + PIT_HZ / 70;
        }
        if (pc_run_until(target) < 0 && (!launch || pc_exited() < 0 || launcher_next(launch))) running = 0;
        if (modeswitch_service()) {     /* the game now runs in the other mode */
            setting_mode[0] = modeswitch_vga() ? '0' : modeswitch_ega_digit();
            settings_save();
        }
        launcher_answer_eden(&eden);
        touch_frame();
        gamepad_frame();

        size_t n = pc_audio_take(samples, sizeof samples / sizeof samples[0]);
        /* keep the device queue short (about 100 ms) so sound stays in sync */
        if (audio && SDL_GetAudioStreamQueued(audio) < (int)(OPL_RATE / 10 * sizeof(int16_t)))
            SDL_PutAudioStreamData(audio, samples, (int)(n * sizeof(int16_t)));

        /* 320x200 is shown at 4:3, as on a CRT (or with square pixels, 16:10, when the 4:3
         * aspect ratio is off), as large as the window allows (between the touch buttons
         * while they are shown) */
        SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
        touch_layout(win, ow, oh);
        int aw = ow - 2 * (int)touch_margin(ow, oh);
        int an = setting_aspect ? 3 : 10, ad = setting_aspect ? 4 : 16;    /* height / width */
        int pw = aw, ph = aw * an / ad;
        if (ph > oh) {
            ph = oh;
            pw = oh * ad / an;
        }
        dst = (SDL_FRect){(float)(ow - pw) / 2, (float)(oh - ph) / 2, (float)pw, (float)ph};
        if (pw > 0 && ph > 0) {
            float ww = (float)pw, wh = (float)ph;   /* in window coordinates, as mouse motion is */
            int win_w = 0, win_h = 0;
            if (SDL_GetWindowSize(win, &win_w, &win_h) && win_w > 0 && ow > 0) {
                ww = ww * (float)win_w / (float)ow;
                wh = wh * (float)win_h / (float)oh;
            }
            pic_w = ww;
            pic_h = wh;
        }
        SDL_Texture *shown = tex;
        if ((enhanced_enabled() || setting_crt) && pw > 0 && ph > 0) {
            if (pw != hd_w || ph != hd_h) {
                SDL_DestroyTexture(hd_tex);
                free(hd);
                hd_w = pw;
                hd_h = ph;
                hd = malloc((size_t)pw * (size_t)ph * sizeof *hd);
                hd_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, pw, ph);
            }
            if (hd && hd_tex) {
                if (enhanced_enabled()) enhanced_frame(hd, pw, ph, pc_vtime(), 1);
                else {                          /* the 320x200 frame scaled, each pixel its own colour */
                    static int xs[16384];
                    vga_frame_rgba(frame, pc_vtime(), 1);
                    for (int x = 0; x < pw && x < 16384; x++) xs[x] = x * 320 / pw;
                    for (int y = 0; y < ph; y++) {
                        int sy = y * 200 / ph;
                        uint32_t *out = hd + (size_t)y * (size_t)pw;
                        if (y > 0 && sy == (y - 1) * 200 / ph) memcpy(out, out - pw, (size_t)pw * 4);
                        else for (int x = 0; x < pw; x++) out[x] = frame[sy * 320 + xs[x]];
                    }
                }
                if (setting_crt) {
                    /* the scanlines spaced as over the picture's height in full screen on this
                     * display, so a window shows them as full screen does */
                    int fs_h = ph;
                    const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
                    if (dm && dm->w > 0) {
                        float d = dm->pixel_density > 0 ? dm->pixel_density : 1;
                        int dw = (int)(dm->w * d + 0.5f), dh = (int)(dm->h * d + 0.5f);
                        int fh = dw * an / ad < dh ? dw * an / ad : dh;
                        if (fh > fs_h) fs_h = fh;
                    }
                    if (crt.h != ph || crt.fs_h != fs_h) crt_set(&crt, ph, fs_h, 400);
                    crt_apply(&crt, hd, pw, ph);
                }
                SDL_UpdateTexture(hd_tex, NULL, hd, pw * 4);
                shown = hd_tex;
            }
        }
        if (shown == tex) {
            vga_frame_rgba(frame, pc_vtime(), 1);
            SDL_UpdateTexture(tex, NULL, frame, 320 * 4);
        }
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderTexture(ren, shown, NULL, &dst);
        touch_draw(ren, ow, oh);           /* (before the script, so P shows the buttons) */
        if (SDL_GetTicksNS() < note_until) {    /* the enhanced mode switch, confirmed */
            const char *note = enhanced_enabled() ? "HD ON" : "HD OFF";
            float s = fmaxf(2, floorf(dst.h / 200));
            float tw = (float)strlen(note) * 8 * s, th = 8 * s;
            SDL_FRect box = {dst.x + (dst.w - tw) / 2 - s * 4, dst.y + dst.h / 2 - th / 2 - s * 4, tw + s * 8, th + s * 8};
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 170);
            SDL_RenderFillRect(ren, &box);
            SDL_SetRenderScale(ren, s, s);
            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            SDL_RenderDebugText(ren, (box.x + s * 4) / s, (box.y + s * 4) / s, note);
            SDL_SetRenderScale(ren, 1, 1);
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
        }
        while (script && *script && (double)(SDL_GetTicksNS() - script_t0) / 1e9 >= script_at) {
            const char *s = strchr(script, ':');
            if (!s) break;
            s++;
            const char *end = strchr(s, ',');
            size_t len = end ? (size_t)(end - s) : strlen(s);
            if (*s == 'S') modeswitch_request();
            else if (*s == 'G') enhanced_enable(!enhanced_enabled());
            else if (*s == 'A') setting_aspect = !setting_aspect;     /* 4:3 on/off (not saved) */
            else if (*s == 'C') setting_crt = !setting_crt;           /* scanlines on/off (not saved) */
            else if (*s == 'Q') running = 0;
            else if (*s == 'M') {               /* ARMOUR's pointer to that 320x200 pixel, as ag_headless's M */
                char *p = (char *)s + 1;
                int mx = (int)strtol(p, &p, 10), my = *p == '/' ? (int)strtol(p + 1, NULL, 10) : 0;
                pc_mouse_move((mx - (int16_t)rw(DS, 0x0B90)) * 2, (my - (int16_t)rw(DS, 0x0B92)) * 2);
            }
            else if (*s == 'b') pc_mouse_buttons(buttons = (int)strtol(s + 1, NULL, 10));    /* 1 left, 2 right */
            else if (*s == 'T' || *s == 'D' || *s == 'U') {   /* a finger, as touch_sdl.c sees one */
                static SDL_Event finger;
                char *p = (char *)s + 1;
                if (*s != 'U') {
                    float fx = strtof(p, &p), fy = *p == '/' ? strtof(p + 1, NULL) : 0;
                    finger.type = *s == 'T' ? SDL_EVENT_FINGER_DOWN : SDL_EVENT_FINGER_MOTION;
                    finger.tfinger.x = (dst.x + fx * dst.w / 320) / (float)ow;
                    finger.tfinger.y = (dst.y + fy * dst.h / 200) / (float)oh;
                } else
                    finger.type = SDL_EVENT_FINGER_UP;
                finger.tfinger.touchID = 0;
                finger.tfinger.fingerID = 7;
                int act = touch_event(win, &finger, dst, ow, oh);
                if (act == 'G') toggle_enhanced();
                else if (act == 'V') modeswitch_request();
            }
            else if (*s == 'F') SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
            else if (*s == 'R') {             /* the 320x200 frame as sent to the texture */
                char path[512];
                if (s[1] == '/') snprintf(path, sizeof path, "%.*s", (int)(len - 1), s + 1);
                else snprintf(path, sizeof path, "%s/%.*s", dir, (int)(len - 1), s + 1);
                SDL_Surface *pic = SDL_CreateSurfaceFrom(320, 200, SDL_PIXELFORMAT_ARGB8888, frame, 320 * 4);
                if (pic) {
                    SDL_SaveBMP(pic, path);
                    SDL_DestroySurface(pic);
                }
            }
            else if (*s == 'P') {
                char path[512];
                if (s[1] == '/') snprintf(path, sizeof path, "%.*s", (int)(len - 1), s + 1);
                else snprintf(path, sizeof path, "%s/%.*s", dir, (int)(len - 1), s + 1);   /* in the game folder */
                SDL_Surface *pic = SDL_RenderReadPixels(ren, NULL);
                if (pic) {
                    SDL_SaveBMP(pic, path);
                    SDL_DestroySurface(pic);
                }
            } else {
                pc_press((uint8_t)strtoul(s, NULL, 16));
            }
            script = end ? end + 1 : "";
            script_at = *script ? strtod(script, NULL) : 0;
        }
        SDL_RenderPresent(ren);
    }
    if (pc_exited() >= 0) printf("program exited with code %d\n", pc_exited());
    SDL_Quit();
    return 0;
}
