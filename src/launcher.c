/*
 * The original launcher (ARMOUR.EXE, see docs/RESOURCES.md) in C.
 *
 * It passes each program the command tail " <digit>#" followed by a far pointer to
 * a 14-byte mailbox in its own memory. ARMOUR keeps state there across the ending
 * film and stores its result in byte 4: 0 = quit to DOS, 1 = the failure ending,
 * 2 = the winning ending: the FILM mode to show (layout: docs/formats/PROGRAMS.md).
 * Here the mailbox lives at 0040:00F0, the BIOS inter-application communication
 * area, which pc_exec leaves alone.
 */
#include <stdio.h>
#include <string.h>

#include "game/alloc_plan.h"
#include "launcher.h"
#include "platform/gamefiles.h"
#include "platform/mt32.h"
#include "platform/pc.h"
#include "recomp/rt.h"

#define MAILBOX_SEG 0x0040
#define MAILBOX_OFF 0x00F0

enum { PSYG_INTRO, FILM_INTRO, PSYG_GAME, GAME, PSYG_END, FILM_END };

void launcher_memory_plan(void)
{
    if (rt_program == &recomp_program_armour) pc_set_alloc_plan(armour_alloc_plan, ARMOUR_ALLOC_BLOCKS);
    else pc_set_alloc_plan(NULL, 0);

    /* Each program's start as unpacked (tools/unpack_exe.py), so the packed files as
     * shipped run too: PSYG is LZEXE and EXEPACK, FILM and ARMOUR PKLITE and EXEPACK */
    static const PcEntry psyg = {0x0000, 0x0000, 0x000B, 0x0100, 65680};
    static const PcEntry film = {0x0000, 0x000E, 0x0832, 0x0100, 34080};
    static const PcEntry armour = {0x0000, 0x1328, 0x3E14, 0x0000, 319808};
    pc_set_entry(rt_program == &recomp_program_armour ? &armour : rt_program == &recomp_program_film ? &film
                 : rt_program == &recomp_program_psyg ? &psyg : NULL);
}

void launcher_answer_eden(int *state)
{
    static const uint8_t digit_scan[10] = {0x0B, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A};
    if (*state < 0 || rt_program != &recomp_program_armour || cpu.cs != 0x0800 || cpu.ip != 0x03BA) return;
    if (++*state < 20) return;
    uint16_t seg = rw(0x3615, 0x1952), off = rw(0x3615, 0xC8E2);   /* in CODELIST.ENC */
    char code[7] = {0};
    for (int i = 0; i < 6; i++) {
        code[i] = (char)rb(seg, (uint16_t)(off + i));
        pc_press(digit_scan[(code[i] - '0') % 10]);
    }
    pc_press(0x1C);
    fprintf(stderr, "[eden] typing code %s\n", code);
    *state = -1;
}

static int run(Launcher *l, const char *name, char digit, int first, const char *game_dir)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s", l->exe_dir, name);
    const char tail[7] = {' ', digit, '#', MAILBOX_OFF & 0xFF, MAILBOX_OFF >> 8, MAILBOX_SEG & 0xFF,
                          MAILBOX_SEG >> 8};
    rt_program = rt_find_program(path);
    if (!rt_program) return -1;
    fprintf(stderr, "[launcher] %s %c\n", name, digit);
    launcher_memory_plan();
    if (first) {
        if (pc_init(game_dir, path, "")) return -1;
        static const uint8_t mailbox[14] = {0, 0, 0, 0, 0, 0xFF};
        for (unsigned i = 0; i < sizeof mailbox; i++) wb(MAILBOX_SEG, (uint16_t)(MAILBOX_OFF + i), mailbox[i]);
    }
    return pc_exec(path, tail, sizeof tail);
}

/* SOUND.EXE, the original setup, writes the sound card's number into SOUND.CFG; without
 * it ARMOUR picks a card this PC does not have. A missing one is written as SOUND.EXE
 * would for the Roland (4) when the MT-32 / CM-32L ROMs are found, else for the Sound
 * Blaster (2: AdLib music and digitized effects). */
static void sound_config(const char *game_dir)
{
    char path[600];
    snprintf(path, sizeof path, "%s/SOUND.CFG", game_dir);
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return; }
    if (game_file_find("SOUND.CFG")) return;    /* the player's own, read from their folder */
    if (!(f = fopen(path, "wb"))) return;
    int roland = mt32_present();
    fputc(roland ? 4 : 2, f);
    fclose(f);
    fprintf(stderr, "[launcher] wrote %s: %s%c", path, roland ? "Roland" : "Sound Blaster", 10);
}

int launcher_start(Launcher *l, const char *game_dir, const char *exe_dir, char digit)
{
    sound_config(game_dir);
    snprintf(l->exe_dir, sizeof l->exe_dir, "%s", exe_dir);
    l->digit = digit;
    l->result = 0;
    l->step = digit == '2' ? PSYG_GAME : PSYG_INTRO;
    return run(l, "PSYG", digit, 1, game_dir);
}

int launcher_next(Launcher *l)
{
    switch (l->step) {
    case PSYG_INTRO: l->step = FILM_INTRO; return run(l, "FILM", '0', 0, NULL);
    case FILM_INTRO: l->step = PSYG_GAME; return run(l, "PSYG", l->digit, 0, NULL);
    case PSYG_GAME: l->step = GAME; return run(l, "ARMOUR", l->digit, 0, NULL);
    case GAME: {
        uint8_t r = rb(MAILBOX_SEG, MAILBOX_OFF + 4);
        if (!r) return 1;
        l->result = (char)('0' + r);
        l->step = PSYG_END;
        return run(l, "PSYG", l->digit, 0, NULL);
    }
    case PSYG_END: l->step = FILM_END; return run(l, "FILM", l->result, 0, NULL);
    default: l->step = PSYG_GAME; return run(l, "PSYG", l->digit, 0, NULL);
    }
}
