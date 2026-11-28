/*
 * LZSS decompression of archive members (original: 23AA:7EEC, run time 1BAA:7EEC).
 *
 * Called by decompress_file (23AA:6AA4), which has opened the member, set the
 * output pointer, filled the first 1 KB of input and set DS = CS. The format
 * (docs/RESOURCES.md):
 *   - a 4 KB ring buffer, written from 0xFEE;
 *   - a flag byte announces 8 items, least significant bit first; 1 = a literal
 *     byte, 0 = a 2-byte reference: position = lo | (hi >> 4) << 8,
 *     length = (hi & 15) + 3, copied from the ring;
 *   - the reference 00 00 followed by a 0 byte ends the stream. 00 00 followed by
 *     another byte is position 0, length 3, and that byte is read again.
 *
 * All state lives in the loader's code segment, where the original keeps it.
 */
#include "native.h"

/* Variables in the loader segment (CS) */
#define LZ_PUSHBACK_FLAG 0x7EE3         /* u8: a byte was put back */
#define LZ_PUSHBACK_BYTE 0x7EE4         /* u8: that byte */
#define LZ_HANDLE        0x7EE6         /* u16: DOS handle of the input */
#define LZ_OUTPUT        0x7EE8         /* far pointer: where the output goes */
#define LZ_COUNT_LO      0x7FDF         /* u32 in two words: bytes written */
#define LZ_COUNT_HI      0x7FE1
#define LZ_INPUT         0x6AD2         /* 1 KB input buffer */
#define LZ_RING          0x6ED2         /* 4 KB ring buffer */

#define RING_SIZE   0x1000
#define RING_START  0x0FEE              /* first ring position written */
#define INPUT_SIZE  0x400

static uint16_t seg;                    /* the loader segment (CS) */
static uint64_t work;                   /* instructions the original would execute */

/* getc (23AA:7F91): the next input byte; refills the 1 KB buffer from the file
 * after its last byte is taken. Uses SI and DS like the original's LODSB. */
static uint8_t next_byte(void)
{
    if (rb(seg, LZ_PUSHBACK_FLAG)) {
        wb(seg, LZ_PUSHBACK_FLAG, 0);
        work += 5;
        return rb(seg, LZ_PUSHBACK_BYTE);
    }
    uint8_t b = rb(cpu.ds, (uint16_t)(cpu.si + LZ_INPUT));
    cpu.si = (uint16_t)((cpu.si + (cpu.df ? -1 : 1)) & (INPUT_SIZE - 1));
    work += 7;
    if (cpu.si == 0) {                  /* buffer used up: read the next 1 KB */
        Cpu saved = cpu;
        cpu.ah = 0x3F;
        cpu.bx = rw(seg, LZ_HANDLE);
        cpu.cx = INPUT_SIZE;
        cpu.dx = LZ_INPUT;
        native_int(0x21);               /* errors are ignored, as in the original */
        uint64_t icount = cpu.icount;
        cpu = saved;
        cpu.icount = icount;
        work += 20;
    }
    return b;
}

/* putc (23AA:7FE3): store at ES:DI, moving ES on by 64 KB when DI wraps, and
 * count the byte. */
static void output_byte(uint8_t b)
{
    wb(cpu.es, cpu.di, b);
    cpu.di = (uint16_t)(cpu.di + (cpu.df ? -1 : 1));
    if (cpu.di == 0) cpu.es = (uint16_t)(cpu.es + 0x1000);
    uint16_t lo = (uint16_t)(rw(seg, LZ_COUNT_LO) + 1);
    ww(seg, LZ_COUNT_LO, lo);
    if (lo == 0) ww(seg, LZ_COUNT_HI, (uint16_t)(rw(seg, LZ_COUNT_HI) + 1));
    work += 6;
}

void native_lzss_decompress(void)
{
    seg = cpu.cs;
    work = 0;
    uint16_t caller_es = cpu.es;

    ww(seg, LZ_COUNT_LO, 0);
    ww(seg, LZ_COUNT_HI, 0);
    cpu.di = rw(seg, LZ_OUTPUT);
    cpu.es = rw(seg, LZ_OUTPUT + 2);
    wb(seg, LZ_PUSHBACK_FLAG, 0);
    cpu.si = 0;

    /* The original clears 0x7F7 words, not the whole ring: the last 18 bytes keep
     * what the previous file left there. */
    for (uint16_t i = 0; i < RING_START; i++) wb(seg, (uint16_t)(LZ_RING + i), 0);
    cpu.cx = 0;
    work += 9 + 0x7F7 * 4;

    uint16_t pos = RING_START;          /* BP: next ring position */
    uint16_t flags = 0;                 /* DX: flag bits, with a marker in the high byte */
    uint16_t from = cpu.bx;             /* BX: ring position copied from (set by references) */
    for (;;) {
        flags >>= 1;
        work += 3;
        if (!(flags & 0x100)) {         /* the marker is gone: 8 items used, read flags */
            flags = (uint16_t)(0xFF00 | next_byte());
            work += 2;
        }
        work += 2;
        if (flags & 1) {                /* literal */
            uint8_t b = next_byte();
            output_byte(b);
            wb(seg, (uint16_t)(LZ_RING + pos), b);
            pos = (pos + 1) & (RING_SIZE - 1);
            work += 4;
            continue;
        }
        uint8_t lo = next_byte(), hi = next_byte();
        work += 4;
        if (lo == 0 && hi == 0) {
            uint8_t b = next_byte();
            work += 2;
            if (b == 0) break;          /* end of stream */
            wb(seg, LZ_PUSHBACK_FLAG, 1);   /* not the end: position 0, length 3 */
            wb(seg, LZ_PUSHBACK_BYTE, b);
            work += 5;
        }
        from = (uint16_t)(lo | (hi >> 4) << 8);
        unsigned length = (hi & 15u) + 3;
        work += 8;
        for (unsigned i = 0; i < length; i++) {
            uint8_t b = rb(seg, (uint16_t)(LZ_RING + from));
            output_byte(b);
            wb(seg, (uint16_t)(LZ_RING + pos), b);
            from = (from + 1) & (RING_SIZE - 1);
            pos = (pos + 1) & (RING_SIZE - 1);
            work += 8;
        }
        work += 1;
    }

    /* registers as the original leaves them */
    cpu.ax = 0;
    cpu.bx = from;
    cpu.cx = 0;
    cpu.dx = flags;
    cpu.bp = pos;
    cpu.es = caller_es;
    flags_equal();                      /* from CMP AL,0 on the final 0 byte */
    charge(work + 2);
    ret_near();
}
