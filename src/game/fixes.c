/*
 * Fixes for bugs of the original game (applied in original and enhanced mode).
 *
 * Launch count (docs/formats/MAP.md, "A launch-limit bug"): a target's byte +11h
 * holds, in bits 0..6, how many units it may still send out; launching takes one,
 * and a unit gives its place back when it is removed (`inc byte es:[target+11h]` at
 * 1BAA:9FCF, A3CF, A74B and B31C). Gun emplacements and plane launchers never take a
 * place, so each of their units raises the count, and after 125 of them the bits wrap
 * to 0: the target never acts again. The probes below run just before those
 * increments and keep the count from wrapping (7Fh stays the most), which changes
 * nothing for the targets that do take places (they never get above their limit).
 */
#include "native.h"

/* Bits 0..6 at 7Fh: one lower, so the increment that follows leaves them at 7Fh */
static void keep_from_wrapping(uint16_t seg, uint16_t target)
{
    uint8_t v = rb(seg, (uint16_t)(target + 0x11));
    if ((v & 0x7F) == 0x7F) wb(seg, (uint16_t)(target + 0x11), (uint8_t)(v - 1));
}

/* 1BAA:9FCF `inc byte es:[di+11h]`: the target is ES:DI */
void fix_probe_launch_count_esdi(void)
{
    keep_from_wrapping(cpu.es, cpu.di);
}

/* 1BAA:A3C7, A73C, B313: the unit (DS:SI) keeps a far pointer to its target at +F8h */
void fix_probe_launch_count_unit(void)
{
    keep_from_wrapping(rw(cpu.ds, (uint16_t)(cpu.si + 0xFA)), rw(cpu.ds, (uint16_t)(cpu.si + 0xF8)));
}
