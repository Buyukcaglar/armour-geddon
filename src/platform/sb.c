/*
 * Sound Blaster DSP and DMA controller (see sb.h).
 *
 * The game's BLASTER.ENC driver resets the DSP, finds the IRQ with command F2h,
 * checks for the SB Pro mixer, turns the speaker on (D1h), then plays each sample
 * with a time constant (40h) and an 8-bit single-cycle DMA transfer (14h) on
 * channel 1. Its interrupt handler acknowledges by reading the status port and
 * starts the next part of the sample, if any.
 *
 * A transfer copies its bytes when it starts, so the output can be produced later,
 * when the platform collects audio; it ends (and interrupts) after length / rate.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "opl.h"
#include "pc.h"
#include "sb.h"
#include "../recomp/rt.h"

/* ---- DMA controller (8237, channels 0-3) ------------------------------------------ */
static struct {
    uint16_t addr, count;               /* programmed base address and count - 1 */
    uint8_t page, mode, masked;
} dma[4];
static uint8_t dma_flip;

void dma_out(uint16_t port, uint8_t v)
{
    static const uint8_t page_ch[8] = {0xFF, 2, 3, 1, 0xFF, 0xFF, 0xFF, 0};   /* 81h-87h */
    if (port < 8) {
        uint16_t *r = port & 1 ? &dma[port >> 1].count : &dma[port >> 1].addr;
        *r = dma_flip ? (uint16_t)((*r & 0x00FF) | v << 8) : (uint16_t)((*r & 0xFF00) | v);
        dma_flip ^= 1;
    } else if (port == 0x0A) {
        dma[v & 3].masked = (v >> 2) & 1;
    } else if (port == 0x0B) {
        dma[v & 3].mode = v;
    } else if (port == 0x0C) {
        dma_flip = 0;
    } else if (port == 0x0F) {
        for (int i = 0; i < 4; i++) dma[i].masked = (v >> i) & 1;
    } else if (port >= 0x81 && port <= 0x87 && page_ch[port - 0x80] != 0xFF) {
        dma[page_ch[port - 0x80]].page = v;
    }
}

uint8_t dma_in(uint16_t port)
{
    (void)port;
    return 0;
}

/* ---- DSP ---------------------------------------------------------------------------- */
#define HISTORY 16                      /* transfers kept for sb_mix (at least 1 s) */

typedef struct {
    uint64_t start, end;                /* virtual time */
    uint32_t rate;                      /* samples per second */
    uint32_t len;
    uint8_t *data;
} Transfer;

static Transfer hist[HISTORY];
static unsigned hist_next;
static uint8_t out_queue[8], out_n;     /* bytes for the read-data port */
static uint8_t cmd, args[2], nargs, want;
static uint8_t time_constant = 0xA6;    /* about 11 kHz */
static uint8_t reset_latch, speaker, irq_pending;
static uint64_t irq_due = ~0ull;        /* end of the running transfer */
static uint64_t halted_left;            /* remaining time of a transfer paused by D0h */
static uint8_t mixer_index;

void sb_reset(void)
{
    for (unsigned i = 0; i < HISTORY; i++) { free(hist[i].data); hist[i].data = NULL; hist[i].len = 0; }
    hist_next = 0;
    out_n = nargs = want = 0;
    speaker = irq_pending = 0;
    irq_due = ~0ull;
}

static void reply(uint8_t v)
{
    if (out_n < sizeof out_queue) out_queue[out_n++] = v;
}

static Transfer *current(void)
{
    return &hist[(hist_next + HISTORY - 1) % HISTORY];
}

static void start_dma(uint32_t len, uint64_t vt)
{
    const int ch = 1;
    uint32_t lin = (uint32_t)dma[ch].page << 16 | dma[ch].addr;
    uint32_t avail = (uint32_t)dma[ch].count + 1;
    if (len > avail) len = avail;
    Transfer *t = &hist[hist_next++ % HISTORY];
    free(t->data);
    t->data = malloc(len);
    if (!t->data) { t->len = 0; return; }
    for (uint32_t i = 0; i < len; i++) t->data[i] = mem[(lin + i) & 0xFFFFF];
    t->len = len;
    t->rate = 1000000u / (256u - time_constant);
    t->start = vt;
    t->end = vt + (uint64_t)len * PIT_HZ / t->rate;
    if (!speaker) t->len = 0;           /* the DAC is off: silence, same timing */
    irq_due = t->end;
    static int log = -1;
    if (log < 0) log = getenv("AG_SB_LOG") != NULL;
    if (log)
        fprintf(stderr, "[sb] dma %05X len %u rate %u at %.3f s%s\n", (unsigned)lin, (unsigned)len,
                (unsigned)t->rate, (double)vt / PIT_HZ, speaker ? "" : " (speaker off)");
}

static int command(uint64_t vt)
{
    if (getenv("AG_SB_LOG") && cmd != 0x14)
        fprintf(stderr, "[sb] command %02X %02X %02X at %.3f s\n", cmd, args[0], args[1], (double)vt / PIT_HZ);
    switch (cmd) {
    case 0x10: break;                   /* direct DAC sample: ignored */
    case 0x14: case 0x91: start_dma((uint32_t)(args[0] | args[1] << 8) + 1u, vt); break;
    case 0x40: time_constant = args[0]; break;
    case 0xD0:                          /* pause DMA */
        if (irq_due != ~0ull) {
            halted_left = irq_due > vt ? irq_due - vt : 0;
            current()->end = vt;
            irq_due = ~0ull;
        }
        break;
    case 0xD4:                          /* continue DMA (as silence) */
        if (halted_left) { irq_due = vt + halted_left; halted_left = 0; }
        break;
    case 0xD1: speaker = 1; break;
    case 0xD3: speaker = 0; break;
    case 0xD8: reply(speaker ? 0xFF : 0x00); break;
    case 0xE0: reply((uint8_t)~args[0]); break;
    case 0xE1: reply(2); reply(1); break;   /* DSP version 2.01 */
    case 0xF2:                          /* interrupt request, after ~40 us like a real DSP */
        if (vt + PIT_HZ / 25000 < irq_due) irq_due = vt + PIT_HZ / 25000;
        break;
    default: break;
    }
    return 0;
}

static uint8_t arg_count(uint8_t c)
{
    switch (c) {
    case 0x10: case 0x40: case 0xE0: return 1;
    case 0x14: case 0x91: case 0x48: return 2;
    default: return 0;
    }
}

uint8_t sb_in(uint16_t port, uint64_t vt)
{
    (void)vt;
    switch (port - SB_BASE) {
    case 0x5: return 0xFF;              /* mixer data: no SB Pro mixer */
    case 0xA: {                         /* read data */
        if (!out_n) return 0xFF;
        uint8_t v = out_queue[0];
        memmove(out_queue, out_queue + 1, --out_n);
        return v;
    }
    case 0xC: return 0x7F;              /* write status: ready */
    case 0xE:                           /* read status; acknowledges the interrupt */
        irq_pending = 0;
        return out_n ? 0xFF : 0x7F;
    default: return 0xFF;
    }
}

int sb_out(uint16_t port, uint8_t v, uint64_t vt)
{
    switch (port - SB_BASE) {
    case 0x4: mixer_index = v; return 0;
    case 0x5: (void)mixer_index; return 0;
    case 0x6:                           /* reset: 1 then 0 */
        if (v & 1) reset_latch = 1;
        else if (reset_latch) {
            reset_latch = 0;
            out_n = nargs = want = 0;
            speaker = 0;
            irq_due = ~0ull;
            reply(0xAA);
        }
        return 0;
    case 0xC:                           /* write command / data */
        if (want) {
            args[nargs++] = v;
            if (nargs < want) return 0;
            want = 0;
            return command(vt);
        }
        cmd = v;
        nargs = 0;
        want = arg_count(v);
        return want ? 0 : command(vt);
    default: return 0;
    }
}

uint64_t sb_irq_due(void)
{
    return irq_due;
}

void sb_irq_raised(void)
{
    irq_due = ~0ull;
    irq_pending = 1;
}

void sb_mix(uint64_t first, int16_t *out, size_t n)
{
    for (size_t j = 0; j < n; j++) {
        uint64_t t = (first + j) * PIT_HZ / OPL_RATE;
        for (unsigned h = 0; h < HISTORY; h++) {
            const Transfer *tr = &hist[h];
            if (!tr->len || t < tr->start || t >= tr->end) continue;
            uint64_t pos = (t - tr->start) * tr->rate / PIT_HZ;
            if (pos >= tr->len) break;
            int s = out[j] + (tr->data[pos] - 128) * 160;
            out[j] = (int16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
            break;
        }
    }
}

/* ---- a second card, for a machine parked by pc_machine_park ------------------------ */
#define SB_STATE(X) X(dma) X(dma_flip) X(hist) X(hist_next) X(out_queue) X(out_n) X(cmd) X(args) \
    X(nargs) X(want) X(time_constant) X(reset_latch) X(speaker) X(irq_pending) X(irq_due)          \
    X(halted_left) X(mixer_index)
#define SB_SIZE(v) + sizeof(v)
#define SB_SWAP(v) { uint8_t t[sizeof(v)]; memcpy(t, &(v), sizeof(v)); memcpy(&(v), p, sizeof(v));   \
                     memcpy(p, t, sizeof(v)); p += sizeof(v); }

void sb_swap(void)
{
    static uint8_t parked[0 SB_STATE(SB_SIZE)];
    static int have_parked;
    uint8_t *p = parked;
    if (!have_parked) {                 /* the second card starts as a fresh one */
        have_parked = 1;
        SB_STATE(SB_SWAP)
        memset(hist, 0, sizeof hist);   /* its buffers belong to the parked card now */
        sb_reset();
        time_constant = 0xA6;
        return;
    }
    SB_STATE(SB_SWAP)
}
