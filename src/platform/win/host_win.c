/*
 * The Windows host window's system menu and About box (host_win.h), after Civ64's
 * platform/win32/host_win32.c: the same items' style, the same About box (the icon, the credit
 * lines, the repository's link, the licences in a read-only box, an owner-drawn OK button) and the
 * same light / dark mode (the system's AppsUseLightTheme; DWM's immersive dark title bar; uxtheme's
 * dark menus from Windows 10 1903 on).
 *
 * The SDL window is subclassed (SetWindowSubclass): the menu's commands arrive as WM_SYSCOMMAND
 * and are queued for the main loop, which applies them between frames.
 */
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "host_win.h"

#ifndef AG_VERSION_STR
#define AG_VERSION_STR "1.0"
#endif
#define PRODUCT L"Armour-Geddon 64bit"
#define ABOUT_URL L"https://github.com/Buyukcaglar/armour-geddon"

/* the system menu's commands: multiples of 16 below the system's own (0xF000 up) */
#define SC_AG_FULL 0x1010u
#define SC_AG_ENHANCED 0x1020u
#define SC_AG_EGA 0x1030u
#define SC_AG_ASPECT 0x1040u
#define SC_AG_CRT 0x1050u
#define SC_AG_ABOUT 0x1060u

/* the licence texts in armour-geddon.exe (cmake: licenses.rc) */
#define RES_LGPL 3
#define RES_SDL 4
#define RES_YMFM 5
#define RES_MT32_AUTHORS 6

static HWND g_hwnd;
static HostWinState g_state;
static int g_queue[16];
static unsigned g_q_head, g_q_tail;

/* ---- the system's colour preference ---------------------------------------------------------- */
#define THEME_DARK_BG RGB(32, 32, 32)
#define THEME_DARK_FIELD RGB(43, 43, 43)
#define THEME_DARK_TEXT RGB(255, 255, 255)
#define THEME_DARK_LINK RGB(96, 205, 255)

typedef int(WINAPI *ThemeModeFn)(int);
typedef BOOL(WINAPI *ThemeWindowFn)(HWND, BOOL);
typedef void(WINAPI *ThemeVoidFn)(void);
static ThemeModeFn g_ux_mode;
static ThemeWindowFn g_ux_window;
static ThemeVoidFn g_ux_refresh, g_ux_flush;
static int g_ux_tried;
static DWORD g_os_build;

static DWORD os_build(void)
{
    typedef LONG(WINAPI * VersionFn)(OSVERSIONINFOW *);
    OSVERSIONINFOW v;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    VersionFn fn = nt ? (VersionFn)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!fn || fn(&v) != 0 || v.dwMajorVersion < 10u) return 0u;
    return v.dwBuildNumber;
}

static void theme_load(void)
{
    HMODULE ux;
    if (g_ux_tried) return;
    g_ux_tried = 1;
    g_os_build = os_build();
    if (g_os_build < 18362u || !(ux = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32))) return;
    g_ux_mode = (ThemeModeFn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(135));     /* SetPreferredAppMode */
    g_ux_window = (ThemeWindowFn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(133)); /* AllowDarkModeForWindow */
    g_ux_refresh = (ThemeVoidFn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(104));  /* RefreshImmersiveColorPolicyState */
    g_ux_flush = (ThemeVoidFn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(136));    /* FlushMenuThemes */
    if (!g_ux_mode || !g_ux_window || !g_ux_refresh || !g_ux_flush) {
        g_ux_mode = NULL;
        g_ux_window = NULL;
        g_ux_refresh = g_ux_flush = NULL;
    }
}

static int theme_wanted(void)
{
    DWORD v = 1u, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &v, &n) != ERROR_SUCCESS)
        return 0;
    return v == 0u;
}

static int theme_setting(LPARAM l)
{
    return l && CompareStringOrdinal((LPCWCH)l, -1, L"ImmersiveColorSet", -1, TRUE) == CSTR_EQUAL;
}

static void theme_window(HWND h, int dark)
{
    BOOL on = dark ? TRUE : FALSE;
    theme_load();
    if (g_ux_window) (void)g_ux_window(h, on);
    if (g_os_build >= 17763u)
        (void)DwmSetWindowAttribute(h, g_os_build >= 18985u ? 20u : 19u, &on, sizeof on);
}

static void theme_apply(int redraw)
{
    int dark;
    theme_load();
    dark = theme_wanted();
    if (g_ux_mode) {
        (void)g_ux_mode(dark ? 2 : 3);           /* ForceDark, ForceLight: the menus as the title */
        g_ux_refresh();
        g_ux_flush();
    }
    if (g_hwnd) {
        theme_window(g_hwnd, dark);
        if (redraw)
            (void)SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

/* ---- the system menu ------------------------------------------------------------------------ */
static void add_menu(void)
{
    HMENU m;
    int n;
    (void)GetSystemMenu(g_hwnd, TRUE);
    m = GetSystemMenu(g_hwnd, FALSE);
    if (!m) return;
    (void)DeleteMenu(m, SC_CLOSE, MF_BYCOMMAND);
    n = GetMenuItemCount(m);
    if (n > 0 && (GetMenuState(m, (UINT)(n - 1), MF_BYPOSITION) & MF_SEPARATOR))
        (void)DeleteMenu(m, (UINT)(n - 1), MF_BYPOSITION);
    (void)AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    (void)AppendMenuW(m, MF_STRING, SC_AG_FULL, L"&Full screen\tAlt+Enter");
    (void)AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    (void)AppendMenuW(m, MF_STRING, SC_AG_ENHANCED, L"&Enhanced 3D view\tCtrl+Shift+G");
    (void)AppendMenuW(m, MF_STRING, SC_AG_EGA, L"16-colour E&GA version\tCtrl+Shift+V");
    (void)AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    (void)AppendMenuW(m, MF_STRING, SC_AG_ASPECT, L"4:3 &aspect ratio for 320 x 200 screens");
    (void)AppendMenuW(m, MF_STRING, SC_AG_CRT, L"CRT &scanlines");
    (void)AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    (void)AppendMenuW(m, MF_STRING, SC_AG_ABOUT, L"A&bout " PRODUCT L"…");
    (void)AppendMenuW(m, MF_SEPARATOR, 0u, NULL);
    (void)AppendMenuW(m, MF_STRING, SC_CLOSE, L"&Close\tAlt+F4");
    (void)SetMenuDefaultItem(m, SC_CLOSE, FALSE);
}

static void update_menu(void)
{
    HMENU m = g_hwnd ? GetSystemMenu(g_hwnd, FALSE) : NULL;
    if (!m) return;
    (void)CheckMenuItem(m, SC_AG_FULL, MF_BYCOMMAND | (g_state.fullscreen ? MF_CHECKED : MF_UNCHECKED));
    (void)CheckMenuItem(m, SC_AG_ENHANCED, MF_BYCOMMAND | (g_state.enhanced ? MF_CHECKED : MF_UNCHECKED));
    (void)CheckMenuItem(m, SC_AG_EGA, MF_BYCOMMAND | (g_state.ega ? MF_CHECKED : MF_UNCHECKED));
    (void)CheckMenuItem(m, SC_AG_ASPECT, MF_BYCOMMAND | (g_state.aspect ? MF_CHECKED : MF_UNCHECKED));
    (void)CheckMenuItem(m, SC_AG_CRT, MF_BYCOMMAND | (g_state.crt ? MF_CHECKED : MF_UNCHECKED));
}

static void queue(int cmd)
{
    if (g_q_tail - g_q_head < sizeof g_queue / sizeof g_queue[0])
        g_queue[g_q_tail++ % (sizeof g_queue / sizeof g_queue[0])] = cmd;
}

int hostwin_command(void)
{
    if (g_q_head == g_q_tail) return HOSTWIN_NONE;
    return g_queue[g_q_head++ % (sizeof g_queue / sizeof g_queue[0])];
}

void hostwin_state(const HostWinState *s)
{
    g_state = *s;
}

static LRESULT CALLBACK subclass_proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    (void)id;
    (void)data;
    switch (msg) {
    case WM_INITMENUPOPUP:
        if (HIWORD(l)) update_menu();            /* the system menu */
        break;
    case WM_SYSCOMMAND:
        switch (w & 0xFFF0u) {
        case SC_AG_FULL: queue(HOSTWIN_FULLSCREEN); return 0;
        case SC_AG_ENHANCED: queue(HOSTWIN_ENHANCED); return 0;
        case SC_AG_EGA: queue(HOSTWIN_EGA); return 0;
        case SC_AG_ASPECT: queue(HOSTWIN_ASPECT); return 0;
        case SC_AG_CRT: queue(HOSTWIN_CRT); return 0;
        case SC_AG_ABOUT: queue(HOSTWIN_ABOUT); return 0;
        default: break;
        }
        break;
    case WM_SETTINGCHANGE:
        if (theme_setting(l)) theme_apply(1);
        break;
    case WM_NCDESTROY:
        (void)RemoveWindowSubclass(h, subclass_proc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(h, msg, w, l);
}

void hostwin_init(void *hwnd)
{
    g_hwnd = (HWND)hwnd;
    if (!g_hwnd) return;
    theme_apply(1);
    add_menu();
    (void)SetWindowSubclass(g_hwnd, subclass_proc, 1, 0);
}

/* ---- the About box ---------------------------------------------------------------------------- */
#define IDC_ABOUT_ICON 201
#define IDC_ABOUT_LINK 202
#define IDC_ABOUT_LICENSE 203

static const wchar_t g_license[] =
    L"MIT License\r\n\r\n"
    L"Copyright (c) 2026 Onur BUYUKCAGLAR\r\n\r\n"
    L"Permission is hereby granted, free of charge, to any person obtaining a copy of this "
    L"software and associated documentation files (the \"Software\"), to deal in the Software "
    L"without restriction, including without limitation the rights to use, copy, modify, merge, "
    L"publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons "
    L"to whom the Software is furnished to do so, subject to the following conditions:\r\n\r\n"
    L"The above copyright notice and this permission notice shall be included in all copies or "
    L"substantial portions of the Software.\r\n\r\n"
    L"THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, "
    L"INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR "
    L"PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE "
    L"FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR "
    L"OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER "
    L"DEALINGS IN THE SOFTWARE.\r\n\r\n"
    L"The licence covers this port's own code (" PRODUCT L"). Armour-Geddon is (c) 1992 Psygnosis "
    L"Ltd; the game, its programs, pictures, music and data belong to their owners. They are not "
    L"part of this software, which needs a copy of the original game to run.\r\n\r\n"
    L"Third-party software\r\n\r\n";

static const wchar_t g_sdl_note[] =
    L"SDL 3 (https://libsdl.org), compiled into this program, under the zlib licence:\r\n\r\n";
static const wchar_t g_ymfm_note[] =
    L"\r\n\r\nThe AdLib's OPL sound chip is emulated by ymfm (https://github.com/aaronsgiles/ymfm), "
    L"compiled into this program, under the BSD 3-clause licence:\r\n\r\n";
static const wchar_t g_mt32_note[] =
    L"\r\n\r\nThe Roland MT-32 / CM-32L is emulated by libmt32emu 2.8.3, a part of the Munt project "
    L"(https://github.com/munt/munt), shipped unchanged beside this program as mt32emu-2.dll. libmt32emu is "
    L"free software: you can redistribute it and/or modify it under the terms of the GNU Lesser General "
    L"Public License as published by the Free Software Foundation, either version 2.1 of the License, or "
    L"(at your option) any later version. It is distributed in the hope that it will be useful, but WITHOUT "
    L"ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR "
    L"PURPOSE. See the GNU Lesser General Public License, at the end, for more details. libmt32emu "
    L"emulates the Roland MT-32; it is not endorsed by or affiliated with Roland Corporation. Its authors "
    L"and the notice of the SHA-1 code it incorporates:\r\n\r\n";
static const wchar_t g_lgpl_note[] = L"\r\n\r\n";

static wchar_t *g_about_text;
static int g_about_dark;
static HBRUSH g_about_bg, g_about_field;

static size_t put(wchar_t *out, size_t k, size_t cap, const wchar_t *s)
{
    size_t n = wcslen(s);
    if (k + n >= cap) n = cap - k - 1;
    memcpy(out + k, s, n * sizeof(wchar_t));
    return k + n;
}

/* an RCDATA text, its line ends CRLF for the edit control and its page breaks left out */
static size_t put_res(wchar_t *out, size_t k, size_t cap, int id)
{
    HMODULE m = GetModuleHandleW(NULL);
    HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));     /* RT_RCDATA */
    HGLOBAL g = r ? LoadResource(m, r) : NULL;
    const unsigned char *t = g ? (const unsigned char *)LockResource(g) : NULL;
    DWORD n = t ? SizeofResource(m, r) : 0u, i;
    if (!n) return put(out, k, cap, L"(This text is missing from the program's resources.)");
    for (i = 0; i < n && k + 2 < cap; i++) {
        if (t[i] == '\f') continue;
        if (t[i] == '\n' && (i == 0 || t[i - 1] != '\r')) out[k++] = L'\r';
        out[k++] = (wchar_t)t[i];
    }
    /* no trailing blank lines */
    while (k > 0 && (out[k - 1] == L'\r' || out[k - 1] == L'\n' || out[k - 1] == L' ')) k--;
    return k;
}

static const wchar_t *about_text(void)
{
    const size_t cap = 64000;
    size_t k = 0;
    if (g_about_text) return g_about_text;
    g_about_text = (wchar_t *)malloc(cap * sizeof(wchar_t));
    if (!g_about_text) return g_license;
    k = put(g_about_text, k, cap, g_license);
    k = put(g_about_text, k, cap, g_sdl_note);
    k = put_res(g_about_text, k, cap, RES_SDL);
    k = put(g_about_text, k, cap, g_ymfm_note);
    k = put_res(g_about_text, k, cap, RES_YMFM);
    k = put(g_about_text, k, cap, g_mt32_note);
    k = put_res(g_about_text, k, cap, RES_MT32_AUTHORS);
    k = put(g_about_text, k, cap, g_lgpl_note);
    k = put_res(g_about_text, k, cap, RES_LGPL);
    g_about_text[k] = L'\0';
    return g_about_text;
}

static void about_theme(HWND dlg)
{
    HWND c = GetDlgItem(dlg, IDC_ABOUT_LICENSE);
    g_about_dark = theme_wanted();
    theme_window(dlg, g_about_dark);
    if (c) {                                    /* the licence's scroll bar */
        if (g_ux_window) (void)g_ux_window(c, g_about_dark ? TRUE : FALSE);
        (void)SetWindowTheme(c, g_about_dark ? L"DarkMode_Explorer" : NULL, NULL);
        (void)SendMessageW(c, WM_THEMECHANGED, 0u, 0);
    }
    if ((c = GetDlgItem(dlg, IDOK)) != NULL) (void)InvalidateRect(c, NULL, TRUE);
}

/* the OK button, owner-drawn: no theme draws a dark push button */
static void about_button(const DRAWITEMSTRUCT *di)
{
    RECT r = di->rcItem;
    wchar_t text[32];
    int pressed = (di->itemState & ODS_SELECTED) != 0u;
    int focus = (di->itemState & ODS_FOCUS) != 0u;
    HFONT font = (HFONT)SendMessageW(di->hwndItem, WM_GETFONT, 0u, 0);
    HGDIOBJ old = font ? SelectObject(di->hDC, font) : NULL;
    text[0] = L'\0';
    (void)GetWindowTextW(di->hwndItem, text, (int)(sizeof text / sizeof text[0]));
    if (g_about_dark) {
        HBRUSH face = CreateSolidBrush(pressed ? RGB(45, 45, 45) : RGB(60, 60, 60));
        HBRUSH edge = CreateSolidBrush(focus ? THEME_DARK_LINK : RGB(100, 100, 100));
        if (g_about_bg) (void)FillRect(di->hDC, &r, g_about_bg);
        if (face) {
            (void)FillRect(di->hDC, &r, face);
            (void)DeleteObject(face);
        }
        if (edge) {
            (void)FrameRect(di->hDC, &r, edge);
            (void)DeleteObject(edge);
        }
        (void)SetTextColor(di->hDC, THEME_DARK_TEXT);
    } else {
        HTHEME th = OpenThemeData(di->hwndItem, L"BUTTON");
        if (th) {
            (void)FillRect(di->hDC, &r, GetSysColorBrush(COLOR_BTNFACE));
            (void)DrawThemeBackground(th, di->hDC, BP_PUSHBUTTON, pressed ? PBS_PRESSED : PBS_DEFAULTED, &r, NULL);
            (void)CloseThemeData(th);
        } else {
            (void)DrawFrameControl(di->hDC, &r, DFC_BUTTON, DFCS_BUTTONPUSH | (pressed ? DFCS_PUSHED : 0u));
        }
        (void)SetTextColor(di->hDC, GetSysColor(COLOR_BTNTEXT));
        if (focus && !(di->itemState & ODS_NOFOCUSRECT)) {
            RECT f = r;
            (void)InflateRect(&f, -3, -3);
            (void)DrawFocusRect(di->hDC, &f);
        }
    }
    (void)SetBkMode(di->hDC, TRANSPARENT);
    if (pressed) (void)OffsetRect(&r, 1, 1);
    (void)DrawTextW(di->hDC, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE |
                                               ((di->itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0u));
    if (old) (void)SelectObject(di->hDC, old);
}

static INT_PTR CALLBACK about_proc(HWND dlg, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_INITDIALOG: {
        HICON icon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
        if (icon) (void)SendDlgItemMessageW(dlg, IDC_ABOUT_ICON, STM_SETICON, (WPARAM)icon, 0);
        (void)SetDlgItemTextW(dlg, IDC_ABOUT_LICENSE, about_text());
        g_about_bg = CreateSolidBrush(THEME_DARK_BG);
        g_about_field = CreateSolidBrush(THEME_DARK_FIELD);
        about_theme(dlg);
        (void)SetFocus(GetDlgItem(dlg, IDOK));
        return FALSE;
    }
    case WM_DESTROY:
        if (g_about_bg) (void)DeleteObject(g_about_bg);
        if (g_about_field) (void)DeleteObject(g_about_field);
        g_about_bg = g_about_field = NULL;
        break;
    case WM_SETTINGCHANGE:
        if (theme_setting(l)) {
            about_theme(dlg);
            (void)RedrawWindow(dlg, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        }
        break;
    case WM_DRAWITEM:
        if (w == IDOK) {
            about_button((const DRAWITEMSTRUCT *)l);
            return TRUE;
        }
        break;
    case WM_CTLCOLORDLG:
        if (g_about_dark && g_about_bg) return (INT_PTR)g_about_bg;
        break;
    case WM_CTLCOLORSTATIC: {
        int dark = g_about_dark && g_about_bg && g_about_field;
        if ((HWND)l == GetDlgItem(dlg, IDC_ABOUT_LINK)) {
            (void)SetTextColor((HDC)w, dark ? THEME_DARK_LINK : RGB(0, 0, 204));
            (void)SetBkMode((HDC)w, TRANSPARENT);
            return (INT_PTR)(dark ? g_about_bg : GetSysColorBrush(COLOR_BTNFACE));
        }
        if (dark) {                             /* the labels, the icon and the read-only licence */
            int field = (HWND)l == GetDlgItem(dlg, IDC_ABOUT_LICENSE);
            (void)SetTextColor((HDC)w, THEME_DARK_TEXT);
            (void)SetBkColor((HDC)w, field ? THEME_DARK_FIELD : THEME_DARK_BG);
            return (INT_PTR)(field ? g_about_field : g_about_bg);
        }
        break;
    }
    case WM_SETCURSOR:
        if ((HWND)w == GetDlgItem(dlg, IDC_ABOUT_LINK)) {
            (void)SetCursor(LoadCursorW(NULL, MAKEINTRESOURCEW(32649)));   /* IDC_HAND */
            SetWindowLongPtrW(dlg, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(w) == IDC_ABOUT_LINK && HIWORD(w) == STN_CLICKED) {
            (void)ShellExecuteW(dlg, L"open", ABOUT_URL, NULL, NULL, SW_SHOWNORMAL);
            return TRUE;
        }
        if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) {
            EndDialog(dlg, 1);
            return TRUE;
        }
        break;
    default:
        break;
    }
    return FALSE;
}

/* DLGTEMPLATE builder: WORD-aligned header, DWORD-aligned items */
typedef struct Tmpl {
    WORD buf[512];
    size_t n;
} Tmpl;

static void t_word(Tmpl *t, WORD w)
{
    if (t->n < 512u) t->buf[t->n++] = w;
}

static void t_str(Tmpl *t, const wchar_t *s)
{
    do t_word(t, (WORD)*s);
    while (*s++ != L'\0');
}

static void t_item(Tmpl *t, DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls,
                   const wchar_t *text)
{
    if (t->n & 1u) t_word(t, 0);
    t_word(t, LOWORD(style));
    t_word(t, HIWORD(style));
    t_word(t, 0);
    t_word(t, 0);                               /* dwExtendedStyle */
    t_word(t, (WORD)x);
    t_word(t, (WORD)y);
    t_word(t, (WORD)cx);
    t_word(t, (WORD)cy);
    t_word(t, id);
    t_word(t, 0xFFFF);
    t_word(t, cls);
    t_str(t, text);
    t_word(t, 0);                               /* no creation data */
}

static const wchar_t g_about_title[] = L"About " PRODUCT L" v" AG_VERSION_STR;

void hostwin_about(void)
{
    static Tmpl t;
    DWORD style = DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    memset(&t, 0, sizeof t);
    t_word(&t, LOWORD(style));
    t_word(&t, HIWORD(style));
    t_word(&t, 0);
    t_word(&t, 0);
    t_word(&t, 7);                              /* items */
    t_word(&t, 0);
    t_word(&t, 0);
    t_word(&t, 260);
    t_word(&t, 196);
    t_word(&t, 0);                              /* no menu */
    t_word(&t, 0);                              /* the dialog class */
    t_str(&t, g_about_title);
    t_word(&t, 9);
    t_str(&t, L"Segoe UI");
    t_item(&t, WS_CHILD | WS_VISIBLE | SS_ICON, 10, 10, 21, 20, IDC_ABOUT_ICON, 0x0082, L"");
    t_item(&t, WS_CHILD | WS_VISIBLE | SS_LEFT, 42, 10, 208, 9, 0xFFFF, 0x0082, L"64bit version by Onur BUYUKCAGLAR");
    t_item(&t, WS_CHILD | WS_VISIBLE | SS_LEFT, 42, 21, 208, 9, 0xFFFF, 0x0082, L"with Anthropic Claude AI assistance");
    t_item(&t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | SS_LEFT | SS_NOTIFY, 42, 32, 208, 9, IDC_ABOUT_LINK, 0x0082,
           ABOUT_URL);
    t_item(&t, WS_CHILD | WS_VISIBLE | SS_LEFT, 10, 48, 240, 9, 0xFFFF, 0x0082, L"Licenses:");
    t_item(&t, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 10, 59,
           240, 108, IDC_ABOUT_LICENSE, 0x0081, L"");
    /* owner-drawn (about_button); Enter still chooses it: the dialog manager's default is IDOK */
    t_item(&t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 200, 174, 50, 15, IDOK, 0x0080, L"OK");
    (void)DialogBoxIndirectParamW(GetModuleHandleW(NULL), (LPCDLGTEMPLATEW)t.buf, g_hwnd, about_proc, 0);
}
