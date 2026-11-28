/*
 * Headless runner for the recompiled game, the C twin of tools/emu/run_game.py:
 * runs a fixed instruction budget in 20000-instruction slices, injects keys from a
 * script, answers the EDEN copy protection and writes a screenshot (8-bit BMP)
 * whenever the screen changes, so results can be compared with the emulator's.
 *
 * usage: ag_headless <game_dir> <exe> <mode_digit> <million_insns> <outdir> [keys]
 *   keys: comma separated <million_insns>:<scancode hex>, e.g. "6:31"; d<scancode>
 *         presses a key and keeps it down, u<scancode> releases it (1xx: E0-prefixed,
 *         d148 = the up arrow); m<dx>/<dy> moves
 *         the mouse (mickeys, 2 per pixel, decimal) and b<n> sets its buttons (bit 0
 *         left, bit 1 right); M<x>/<y> moves it to ARMOUR's pointer position x, y. The
 *         mouse driver is there only if the script uses it. S switches between the EGA
 *         and VGA versions (modeswitch.c); G turns enhanced mode on or off (AG_ENHANCED
 *         gives the size). W<offset>=<word> writes a word
 *         in ARMOUR's DS (hex; for tests). P<n> asks the sound driver for song n (decimal; 0 stops it),
 *         as 1000:168D would (ARMOUR never does; FILM starts song 1, the intro music).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game/enhanced.h"
#include "game/modeswitch.h"
#include "launcher.h"
#include "platform/mt32.h"
#include "platform/opl.h"
#include "platform/pc.h"
#include "platform/vga.h"
#include "recomp/rt.h"

#define SLICE 20000

/* rt_deadline_hook: a native ran the original past the end of a slice; the timer
 * tick the main loop gives after each slice */
static void slice_deadline(void)
{
    pc_tick();
    rt_deadline = cpu.icount + SLICE;
}
#define DS 0x3615                       /* ARMOUR data segment at run time (Ghidra 3E15) */

static void save_bmp(const char *path, const uint8_t *pix, const uint8_t *pal)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const int w = 320, h = 200;
    uint32_t off = 14 + 40 + 1024, size = off + (uint32_t)(w * h);
    uint8_t hdr[54] = {'B', 'M'};
    memcpy(hdr + 2, &size, 4);
    memcpy(hdr + 10, &off, 4);
    uint32_t v = 40; memcpy(hdr + 14, &v, 4);
    int32_t sw = w, sh = h; memcpy(hdr + 18, &sw, 4); memcpy(hdr + 22, &sh, 4);
    uint16_t planes = 1, bpp = 8; memcpy(hdr + 26, &planes, 2); memcpy(hdr + 28, &bpp, 2);
    v = 256; memcpy(hdr + 46, &v, 4);
    fwrite(hdr, 1, sizeof hdr, f);
    for (int i = 0; i < 256; i++) {
        uint8_t q[4] = {(uint8_t)(pal[i * 3 + 2] * 255 / 63), (uint8_t)(pal[i * 3 + 1] * 255 / 63),
                        (uint8_t)(pal[i * 3] * 255 / 63), 0};
        fwrite(q, 1, 4, f);
    }
    for (int y = h - 1; y >= 0; y--) fwrite(pix + y * w, 1, (size_t)w, f);
    fclose(f);
}

/* 24-bit BMP of w x h 0xAARRGGBB pixels (w a multiple of 4) */
static void save_bmp_rgba(const char *path, const uint32_t *px, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint32_t off = 54, size = off + (uint32_t)(w * h * 3), v;
    uint8_t hdr[54] = {'B', 'M'};
    memcpy(hdr + 2, &size, 4);
    memcpy(hdr + 10, &off, 4);
    v = 40; memcpy(hdr + 14, &v, 4);
    int32_t sw = w, sh = h; memcpy(hdr + 18, &sw, 4); memcpy(hdr + 22, &sh, 4);
    uint16_t planes = 1, bpp = 24; memcpy(hdr + 26, &planes, 2); memcpy(hdr + 28, &bpp, 2);
    fwrite(hdr, 1, sizeof hdr, f);
    for (int y = h - 1; y >= 0; y--)
        for (int x = 0; x < w; x++) {
            uint32_t c = px[y * w + x];
            uint8_t bgr[3] = {(uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16)};
            fwrite(bgr, 1, 3, f);
        }
    fclose(f);
}

static uint64_t fnv(const uint8_t *p, size_t n, uint64_t h)
{
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}


int main(int argc, char **argv)
{
    if (argc < 6) {
        fprintf(stderr, "usage: %s <game_dir> <exe> <mode_digit> <million_insns> <outdir> [keys]\n", argv[0]);
        return 2;
    }
    char tail[8];
    snprintf(tail, sizeof tail, " %s", argv[3]);
    /* <exe> may be one program, or the directory holding all three: then they run
     * in the launcher's order (real-time mode only) */
    Launcher launcher, *launch = NULL;
    /* the Roland's ROM files: AG_MT32_ROMS=<folder>, else the game folder */
    const char *roms[] = {getenv("AG_MT32_ROMS") ? getenv("AG_MT32_ROMS") : "", argv[1], NULL};
    mt32_set_rom_dirs(roms);
    rt_program = rt_find_program(argv[2]);
    if (rt_program) {
        launcher_memory_plan();
        if (pc_init(argv[1], argv[2], tail)) return 1;
        if (rt_program == &recomp_program_film) pc_set_video_mode(0x13);   /* as PSYG leaves it */
    } else {
        if (launcher_start(&launcher, argv[1], argv[2], argv[3][0])) {
            fprintf(stderr, "%s: no PSYG, FILM and ARMOUR there\n", argv[2]);
            return 2;
        }
        launch = &launcher;
    }
    if (getenv("AG_COVERAGE")) rt_coverage = fopen(getenv("AG_COVERAGE"), "w");
    uint64_t budget = (uint64_t)(atof(argv[4]) * 1e6);
    const char *out = argv[5];
    struct { uint64_t at; uint16_t sc; char how; int dx, dy; } keys[64];
    int nkeys = 0, k = 0;
    if (argc > 6) {
        char *s = argv[6];
        while (*s && nkeys < 64) {
            keys[nkeys].at = (uint64_t)(strtod(s, &s) * 1e6);
            if (*s == ':') s++;
            keys[nkeys].how = *s == 'd' || *s == 'u' || *s == 'm' || *s == 'b' || *s == 'M' || *s == 'S' || *s == 'G' || *s == 'P' || *s == 'W' ? *s++ : 0;
            if (keys[nkeys].how == 'W') {      /* W<offset>=<word>, hex, in ARMOUR's DS */
                keys[nkeys].sc = (uint16_t)strtoul(s, &s, 16);
                if (*s == '=') s++;
                keys[nkeys].dx = (int)strtoul(s, &s, 16);
            } else if (keys[nkeys].how == 'm' || keys[nkeys].how == 'M') {
                keys[nkeys].dx = (int)strtol(s, &s, 10);
                if (*s == '/') s++;
                keys[nkeys].dy = (int)strtol(s, &s, 10);
            } else {
                keys[nkeys].sc = (uint16_t)strtoul(s, &s, keys[nkeys].how == 'b' || keys[nkeys].how == 'P' ? 10 : 16);
            }
            if (keys[nkeys].how == 'm' || keys[nkeys].how == 'M' || keys[nkeys].how == 'b') pc_mouse_enable(1);
            nkeys++;
            if (*s == ',') s++;
        }
    }
    const char *trace = getenv("AG_TRACE");
    int no_irq = trace != NULL;         /* lockstep comparison runs without interrupts */
    if (trace) rt_trace = fopen(trace, "wb");
    rt_strict = getenv("AG_STRICT") != NULL;            /* stop at a missing block */
    if (getenv("AG_ORIGINAL")) rt_natives = 0;          /* recompiled originals only */
    if (getenv("AG_VERIFY")) rt_set_verify(getenv("AG_VERIFY"));
    if (getenv("AG_SKIP")) rt_set_skip(getenv("AG_SKIP"));
    /* AG_BLOCKLOG=<file>: the AG_TRACE record of each block, from AG_BLOCKLOG_FROM=<million
     * instructions> on, with interrupts */
    FILE *blocklog = getenv("AG_BLOCKLOG") ? fopen(getenv("AG_BLOCKLOG"), "wb") : NULL;
    uint64_t blocklog_from = getenv("AG_BLOCKLOG_FROM") ? (uint64_t)(atof(getenv("AG_BLOCKLOG_FROM")) * 1e6) : 0;
    /* AG_PROFILE=<file>, from AG_PROFILE_FROM=<million instructions> on */
    FILE *profile = getenv("AG_PROFILE") ? fopen(getenv("AG_PROFILE"), "w") : NULL;
    uint64_t profile_from = getenv("AG_PROFILE_FROM") ? (uint64_t)(atof(getenv("AG_PROFILE_FROM")) * 1e6) : 0;
    rt_interp_only = getenv("AG_INTERP_ONLY") != NULL;  /* testing the interpreter */
    /* AG_ENHANCED=<w>x<h>: enhanced mode, screenshots also at that size (_hd) */
    int hd_w = 0, hd_h = 0;
    uint32_t *hd = NULL;
    if (getenv("AG_ENHANCED") && sscanf(getenv("AG_ENHANCED"), "%dx%d", &hd_w, &hd_h) == 2 && hd_w > 0 && hd_h > 0) {
        hd_w &= ~3;
        hd = malloc((size_t)hd_w * (size_t)hd_h * sizeof *hd);
        if (hd) {
            enhanced_enable(1);
            enhanced_frame(hd, hd_w, hd_h, 0, 0);       /* sets the buffer size */
        }
    }
    uint64_t last = 0, ticks = 0;
    int shot = 0, eden = 0;
    static uint8_t pix[320 * 200], pal[768];
    int rc = 0;
    /* AG_REALTIME=<instructions per second>: the virtual clock of the SDL build, one
     * step per 70 Hz frame, screenshots rendered with the per-row palettes */
    const char *rt_env = getenv("AG_REALTIME");
    uint64_t rt_ips = rt_env ? strtoull(rt_env, NULL, 10) : 0;
    if (rt_ips) pc_set_realtime(rt_ips);
    /* AG_WAV=<file>: in real-time mode, record the AdLib output (16-bit mono) */
    FILE *wav = rt_ips && getenv("AG_WAV") ? fopen(getenv("AG_WAV"), "wb") : NULL;
    uint64_t wav_samples = 0;
    if (wav) {
        uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0,
                         1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0};
        uint32_t rate = OPL_RATE, bytes = OPL_RATE * 2;
        memcpy(h + 24, &rate, 4);
        memcpy(h + 28, &bytes, 4);
        fwrite(h, 1, sizeof h, wav);
    }
    if (!rt_ips && !no_irq) rt_deadline_hook = slice_deadline;
    while (cpu.icount < budget) {
        if (rt_ips) {
            int r = pc_run_until(pc_vtime() + PIT_HZ / 70);
            modeswitch_service();
            if (r < 0) {
                int next = launch && pc_exited() >= 0 ? launcher_next(launch) : 1;
                if (next) { rc = next < 0 || pc_exited() < 0; break; }
            }
            if (wav) {
                int16_t buf[OPL_RATE / 10];
                size_t n = pc_audio_take(buf, sizeof buf / sizeof buf[0]);
                fwrite(buf, sizeof buf[0], n, wav);
                wav_samples += n;
            }
        } else if (rt_run(cpu.icount + SLICE) < 0) { rc = 1; break; }
        if (pc_exited() >= 0) { printf("program exited with code %d\n", pc_exited()); break; }
        ticks++;
        if (profile && !rt_profile && cpu.icount >= profile_from) rt_profile = profile;
        if (blocklog && !rt_trace && cpu.icount >= blocklog_from) rt_trace = blocklog;
        while (k < nkeys && cpu.icount >= keys[k].at) {
            if ((keys[k].how == 'd' || keys[k].how == 'u') && keys[k].sc > 0xFF) pc_key(0xE0);  /* 1xx: E0 xx */
            if (keys[k].how == 'd') pc_key((uint8_t)keys[k].sc);    /* held down */
            else if (keys[k].how == 'u') pc_key((uint8_t)(keys[k].sc | 0x80));
            else if (keys[k].how == 'm') pc_mouse_move(keys[k].dx, keys[k].dy);
            else if (keys[k].how == 'M')    /* to ARMOUR's pointer position [B90], [B92] */
                pc_mouse_move((keys[k].dx - (int16_t)rw(DS, 0x0B90)) * 2, (keys[k].dy - (int16_t)rw(DS, 0x0B92)) * 2);
            else if (keys[k].how == 'b') pc_mouse_buttons(keys[k].sc);
            else if (keys[k].how == 'S') modeswitch_request();
            else if (keys[k].how == 'G') enhanced_enable(!enhanced_enabled());
            else if (keys[k].how == 'W') ww(DS, keys[k].sc, (uint16_t)keys[k].dx);
            else if (keys[k].how == 'P') {      /* the music request, as 1000:168D */
                wb(0x18A8, 8, (uint8_t)keys[k].sc);
                wb(0x18A8, 9, 0);
            }
            else pc_press((uint8_t)keys[k].sc);
            k++;
        }
        launcher_answer_eden(&eden);
        if (ticks % 25 == 0) {
            uint64_t h = fnv(vga.dac, sizeof vga.dac, 0xCBF29CE484222325ull);
            h = fnv(&vga.planes[0][0], sizeof vga.planes, h);
            if (h != last) {
                last = h;
                char path[600];
                snprintf(path, sizeof path, "%s/shot_%04d_%lluk.bmp", out, shot++,
                         (unsigned long long)(cpu.icount / 1000));
                if (rt_ips) {
                    static uint32_t px[320 * 200];
                    vga_frame_rgba(px, pc_vtime(), 1);
                    save_bmp_rgba(path, px, 320, 200);
                } else {
                    vga_frame(pix, pal);
                    save_bmp(path, pix, pal);
                }
                printf("[shot] %s\n", path);
                if (hd) {
                    enhanced_frame(hd, hd_w, hd_h, pc_vtime(), rt_ips != 0);
                    snprintf(path, sizeof path, "%s/shot_%04d_%lluk_hd.bmp", out, shot - 1,
                             (unsigned long long)(cpu.icount / 1000));
                    save_bmp_rgba(path, hd, hd_w, hd_h);
                }
            }
        }
        if (!no_irq && !rt_ips) pc_tick();
    }
    if (hd) {                           /* the last picture, also when only enhanced mode changed */
        char path[600];
        snprintf(path, sizeof path, "%s/final_hd.bmp", out);
        enhanced_frame(hd, hd_w, hd_h, pc_vtime(), rt_ips != 0);
        save_bmp_rgba(path, hd, hd_w, hd_h);
    }
    if (rt_trace) fclose(rt_trace);
    if (rt_coverage) fclose(rt_coverage);
    if (rt_profile) { rt_profile_write(); fclose(rt_profile); }
    if (wav) {                          /* fill in the RIFF sizes */
        uint32_t data = (uint32_t)(wav_samples * 2), riff = data + 36;
        fseek(wav, 4, SEEK_SET); fwrite(&riff, 4, 1, wav);
        fseek(wav, 40, SEEK_SET); fwrite(&data, 4, 1, wav);
        fclose(wav);
    }
    printf("executed %llu instructions, stopped at %04X:%04X\n", (unsigned long long)cpu.icount, cpu.cs, cpu.ip);
    if (rt_interp_count) printf("interpreted %llu instructions\n", (unsigned long long)rt_interp_count);
    if (getenv("AG_DUMP")) pc_dump(getenv("AG_DUMP"));     /* see pc_dump */
    /* AG_PEEK=[<seg>:]<off>,...: words there (hex; the segment defaults to ARMOUR's DS) */
    for (char *s = getenv("AG_PEEK"); s && *s;) {
        uint16_t seg = DS, o = (uint16_t)strtoul(s, &s, 16);
        if (*s == ':') {
            seg = o;
            o = (uint16_t)strtoul(s + 1, &s, 16);
        }
        printf("[%04X:%04X] = %04X\n", seg, o, rw(seg, o));
        if (*s == ',') s++;
        else break;
    }
    return rc;
}
