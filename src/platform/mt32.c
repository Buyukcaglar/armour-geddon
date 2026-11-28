/*
 * Roland MPU-401 + MT-32 / CM-32L (see mt32.h).
 *
 * The game's ROLAND.ENC driver (docs/formats/SOUND.md) uses the MPU-401 only in UART
 * mode: it waits for bit 6 of the status port (331h) to clear before each write, sends
 * the reset command FFh and reads the FEh acknowledge from 330h once bit 7 clears,
 * switches to UART mode with 3Fh, then writes MIDI bytes to 330h: SysEx that loads its
 * own timbres ("tiny sound" ...), then notes on eight channels. Here the bytes are
 * parsed into messages and played on the synth at the virtual time they are written,
 * after rendering the synth's output up to that time.
 */
#include "mt32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mt32emu.h>

#include "opl.h"
#include "pc.h"

#define MAX_DIRS 8
#define SYSEX_MAX 512
#define KEEP OPL_RATE                   /* output kept when nobody takes it: one second */

typedef struct {
    mt32emu_context ctx;
    int tried;                          /* opening the synth was attempted */
    uint64_t generated;                 /* index of the next sample to render */
    int16_t *buf;                       /* rendered samples not yet mixed, from buf_first */
    size_t buf_n, buf_cap;
    uint64_t buf_first;
    /* MPU-401 */
    int uart;
    uint8_t rx[4];                      /* bytes to read from 330h (acknowledges) */
    unsigned rx_n;
    /* MIDI parser */
    uint8_t status, data[2];
    unsigned have, need;
    uint8_t sysex[SYSEX_MAX];
    unsigned sysex_n;
    int in_sysex;
} Card;

static Card cards[2];                   /* the card in use and a parked one (mt32_swap) */
static Card *c = &cards[0];
static char *dirs[MAX_DIRS];
static const char *rom_name = "";

void mt32_set_rom_dirs(const char *const *list)
{
    for (unsigned i = 0; i < MAX_DIRS; i++) {
        free(dirs[i]);
        dirs[i] = NULL;
    }
    for (unsigned i = 0, n = 0; list && list[i] && n < MAX_DIRS; i++)
        if (list[i][0] && (dirs[n] = malloc(strlen(list[i]) + 1)) != NULL) strcpy(dirs[n++], list[i]);
}

/* The ROM pairs tried, best first: the CM-32L is the LAPC-I's synth, the card the game
 * names ("Roland LAPC-1"); the MT-32 plays the same timbres. Names as Munt and DOSBox
 * use them. */
static const struct {
    const char *name, *control[5], *pcm[3];
} sets[] = {
    {"CM-32L", {"cm32l_ctrl_1_02.rom", "CM32L_CONTROL.ROM", "cm32l_ctrl_1_00.rom"},
     {"cm32l_pcm.rom", "CM32L_PCM.ROM"}},
    {"MT-32", {"mt32_ctrl_1_07.rom", "MT32_CONTROL.ROM", "mt32_ctrl_1_06.rom", "mt32_ctrl_1_05.rom",
               "mt32_ctrl_1_04.rom"},
     {"mt32_pcm.rom", "MT32_PCM.ROM"}},
};

static int exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* The first file of `names` in `dir`, into `out` */
static int find(const char *dir, const char *const *names, char *out, size_t size)
{
    for (unsigned i = 0; names[i]; i++) {
        size_t n = strlen(dir);
        snprintf(out, size, "%s%s%s", dir, n && (dir[n - 1] == '/' || dir[n - 1] == '\\') ? "" : "/", names[i]);
        if (exists(out)) return 1;
    }
    return 0;
}

static mt32emu_context open_synth(void)
{
    static const mt32emu_report_handler_i no_reports = {NULL};
    for (unsigned d = 0; d < MAX_DIRS && dirs[d]; d++)
        for (unsigned s = 0; s < sizeof sets / sizeof sets[0]; s++) {
            char control[1100], pcm[1100];
            if (!find(dirs[d], sets[s].control, control, sizeof control) ||
                !find(dirs[d], sets[s].pcm, pcm, sizeof pcm))
                continue;
            mt32emu_context ctx = mt32emu_create_context(no_reports, NULL);
            if (!ctx) return NULL;
            if (mt32emu_add_rom_file(ctx, control) >= 0 && mt32emu_add_rom_file(ctx, pcm) >= 0) {
                mt32emu_set_stereo_output_samplerate(ctx, OPL_RATE);
                mt32emu_set_samplerate_conversion_quality(ctx, MT32EMU_SRCQ_GOOD);
                if (mt32emu_open_synth(ctx) == MT32EMU_RC_OK) {
                    rom_name = sets[s].name;
                    fprintf(stderr, "[mt32] %s ROMs from %s (mt32emu %s)\n", rom_name, dirs[d],
                            mt32emu_get_library_version_string());
                    return ctx;
                }
            }
            fprintf(stderr, "[mt32] the %s ROMs in %s did not load\n", sets[s].name, dirs[d]);
            mt32emu_free_context(ctx);
        }
    return NULL;
}

static int ready(void)
{
    if (!c->tried) {
        c->tried = 1;
        c->ctx = open_synth();
        c->generated = 0;
        c->buf_n = 0;
    }
    return c->ctx != NULL;
}

int mt32_present(void) { return ready(); }
const char *mt32_rom_name(void) { return rom_name; }

static uint64_t sample_at(uint64_t vt) { return vt * OPL_RATE / PIT_HZ; }

/* Renders the output up to sample `upto` (not included) */
static void render(uint64_t upto)
{
    if (!c->generated || upto < c->generated) {   /* first use, or a new machine's clock */
        c->generated = upto;
        c->buf_n = 0;
    }
    while (c->generated < upto) {
        int16_t st[2 * 512];
        uint64_t n = upto - c->generated;
        if (n > 512) n = 512;
        mt32emu_render_bit16s(c->ctx, st, (mt32emu_bit32u)n);
        if (c->buf_n + n > c->buf_cap) {
            size_t cap = c->buf_cap ? c->buf_cap * 2 : 4096;
            while (cap < c->buf_n + n) cap *= 2;
            int16_t *b = realloc(c->buf, cap * sizeof *b);
            if (!b) return;
            c->buf = b;
            c->buf_cap = cap;
        }
        if (!c->buf_n) c->buf_first = c->generated;
        for (uint64_t i = 0; i < n; i++) c->buf[c->buf_n++] = (int16_t)((st[2 * i] + st[2 * i + 1]) / 2);
        c->generated += n;
    }
    if (c->buf_n > KEEP) {              /* nobody is listening */
        size_t drop = c->buf_n - KEEP;
        memmove(c->buf, c->buf + drop, KEEP * sizeof *c->buf);
        c->buf_n = KEEP;
        c->buf_first += drop;
    }
}

static unsigned data_bytes(uint8_t status)
{
    switch (status & 0xF0) {
    case 0xC0: case 0xD0: return 1;
    case 0xF0: return status == 0xF2 ? 2 : status == 0xF1 || status == 0xF3 ? 1 : 0;
    default: return 2;
    }
}

/* One byte of the MIDI stream, at virtual time vt */
static void midi_byte(uint8_t b, uint64_t vt)
{
    if (b >= 0xF8) return;              /* real-time messages: none the synth needs */
    if (c->in_sysex) {
        if (c->sysex_n < SYSEX_MAX) c->sysex[c->sysex_n++] = b;
        if (b != 0xF7 && !(b & 0x80)) return;
        c->in_sysex = 0;
        if (b != 0xF7) c->sysex_n--;    /* a status byte ends it without F7 */
        render(sample_at(vt));
        if (getenv("AG_MT32_LOG")) {
            fprintf(stderr, "[sysex] %.3f %u bytes:", (double)vt / PIT_HZ, c->sysex_n);
            for (unsigned i = 0; i < c->sysex_n && i < 16; i++) fprintf(stderr, " %02X", c->sysex[i]);
            fprintf(stderr, "\n");
        }
        mt32emu_play_sysex_now(c->ctx, c->sysex, c->sysex_n);
        if (b == 0xF7) return;
    }
    if (b == 0xF0) {
        c->in_sysex = 1;
        c->sysex[0] = b;
        c->sysex_n = 1;
        c->status = 0;
        return;
    }
    if (b & 0x80) {                     /* a status byte */
        c->status = b;
        c->have = 0;
        c->need = data_bytes(b);
        if (b >= 0xF0) c->status = 0;   /* system common messages: no running status */
        return;
    }
    if (!c->status) return;
    c->data[c->have++] = b;
    if (c->have < c->need) return;
    c->have = 0;                        /* running status: the next data bytes reuse it */
    render(sample_at(vt));
    static int log = -1;                /* AG_MT32_LOG=1: the messages on stderr */
    if (log < 0) log = getenv("AG_MT32_LOG") != NULL;
    if (log)
        fprintf(stderr, "[midi] %.3f %02X %02X %02X\n", (double)vt / PIT_HZ, c->status, c->data[0], c->need > 1 ? c->data[1] : 0);
    mt32emu_play_msg_now(c->ctx, c->status | (uint32_t)c->data[0] << 8 | (c->need > 1 ? (uint32_t)c->data[1] << 16 : 0));
}

void mt32_write(uint16_t port, uint8_t v, uint64_t vt)
{
    if (!ready()) return;
    if (port & 1) {                     /* command */
        if (v == 0xFF) {                /* reset: leaves UART mode */
            c->uart = 0;
            c->in_sysex = 0;
            c->status = 0;
        } else if (v == 0x3F)
            c->uart = 1;
        if (c->rx_n < sizeof c->rx) c->rx[c->rx_n++] = 0xFE;    /* acknowledge */
        return;
    }
    if (c->uart) midi_byte(v, vt);
}

uint8_t mt32_read(uint16_t port, uint64_t vt)
{
    (void)vt;
    if (!ready()) return 0xFF;          /* no card */
    if (port & 1) return (uint8_t)(0x3F | (c->rx_n ? 0 : 0x80));  /* bit 6 clear: ready for a byte */
    if (!c->rx_n) return 0xFF;
    uint8_t b = c->rx[0];
    memmove(c->rx, c->rx + 1, --c->rx_n);
    return b;
}

void mt32_mix(uint64_t first, int16_t *out, size_t n)
{
    if (!c->ctx || !n) return;
    render(first + n);
    for (size_t j = 0; j < n; j++) {
        uint64_t i = first + j;
        if (i < c->buf_first || i >= c->buf_first + c->buf_n) continue;
        int s = out[j] + c->buf[i - c->buf_first];
        out[j] = (int16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
    /* what has been mixed is not needed again */
    uint64_t end = first + n;
    if (end > c->buf_first) {
        size_t used = end - c->buf_first < c->buf_n ? (size_t)(end - c->buf_first) : c->buf_n;
        memmove(c->buf, c->buf + used, (c->buf_n - used) * sizeof *c->buf);
        c->buf_n -= used;
        c->buf_first += used;
    }
}

void mt32_swap(void)
{
    c = c == &cards[0] ? &cards[1] : &cards[0];
}
