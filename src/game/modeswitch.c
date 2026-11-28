/*
 * Switching between the EGA and VGA versions of the game while it runs.
 *
 * ARMOUR is one program for both graphics modes. The command line digit picks a
 * video driver (256.ENC or EGA.ENC), sets the mode flag DS:196E (1 VGA, 0 EGA) and
 * makes every resource descriptor load its VGA or its EGA file (.25Z or .ENC, .C25 or
 * .C16). With the allocation plan (alloc_plan.c) the DOS memory blocks lie at the
 * same segments in both modes, so the two versions of the game differ only in:
 *
 * - what they set up at start: the driver, its tables in the code segment, the art
 *   and 3D objects loaded at start, the mode flag. Those bytes (mode_map.c, found by
 *   tools/mode_map.py) are taken from the other mode's machine at its first menu
 *   frame, started aside for the purpose (boot_image) and kept for later switches;
 * - the files loaded since: pictures and cockpit art, cached compressed in EMS (the
 *   table at DS:0A1C) and unpacked into fixed buffers. The other mode's EMS and table
 *   replace the current ones, so the next load reads the other mode's file;
 * - the screen: the picture, its palette and the pointers a screen sets up for the
 *   mode (in the cockpit, DS:AE70). The game sets them up again when it enters the
 *   screen once more, see below.
 *
 * Everything else, the game's state, stays. Each screen of the game (the menus, HQ,
 * the equipment, a vehicle) starts by resetting the stack to CS:[12FC]:194E and then
 * loads and draws what it shows; its loop runs until the next screen starts the same
 * way. After a switch the game goes back to the start of the screen it is on, which
 * loads the screen's files again, now the other mode's, and draws it. A vehicle's
 * screen is entered through boarding it (1BAA:5425 and the like), which loads its
 * cockpit and sets up its pointers.
 *
 * The switch happens at 0800:11FE, where every menu and the cockpit read the mouse
 * once per frame: a point between frames where no driver or loader code is running.
 */
#include <stdlib.h>
#include <string.h>

#include "enhanced.h"
#include "launcher.h"
#include "mode_map.h"
#include "modeswitch.h"
#include "native.h"
#include "platform/mt32.h"
#include "platform/opl.h"
#include "platform/pc.h"
#include "platform/sb.h"
#include "platform/vga.h"

#define MODE_FLAG 0x196E                /* DS: 1 VGA, 0 EGA */
#define EMS_TABLE 0x0A1C                /* DS: end pointer, then 32 5-word entries, FFFFh when free */
#define EMS_TABLE_END 0x0B60
#define IN_VEHICLE 0x941D               /* the screen entry of a vehicle, after boarding it */
#define VEHICLE 0x3D4A                  /* DS: the vehicle being driven */
#define HQ_FIRST 0x25E3                 /* HQ's screen entries, the first with its music */
#define HQ_AGAIN 0x263A
#define HQ_PALETTE 0x46F1

static int pending;                     /* a switch was asked for */
static int booting, synced;             /* a machine starting aside, stopped at the sync point */
static PcMachine *boot_image[2];        /* each mode's machine at its first menu frame */
static char ega_digit = '1';            /* the 16-colour variant to go back to (docs/RESOURCES.md) */

/* Where the current screen started, with the registers it started with */
static Cpu screen, boarding;
static int have_screen, have_boarding;

/* The boarding routines (1BAA) and the places in 0800 that call them */
static const struct { uint16_t routine, site; } boards[] = {
    {0x5425, 0x93ED}, {0x54D2, 0x93F4}, {0x547B, 0x93FB}, {0x5580, 0x9402}, {0x5529, 0x9409}, {0x55D7, 0x9410},
};

int modeswitch_vga(void) { return rb(SEG_DATA, MODE_FLAG) != 0; }

/* The digit this machine was started with, kept across switches, unless it is VGA's */
char modeswitch_ega_digit(void)
{
    const uint8_t *psp = mem + (PSP_SEG << 4);
    for (unsigned i = 0; i < psp[0x80] && i < 0x7F; i++)
        if (psp[0x81 + i] >= '1' && psp[0x81 + i] <= '3') return (char)psp[0x81 + i];
    return ega_digit;
}

void modeswitch_request(void)
{
    if (rt_program == &recomp_program_armour) pending = 1;
}

/* 0800:11FE reads the mouse motion once per frame of every menu loop and of the cockpit */
void modeswitch_probe_sync(void)
{
    static const char *dump;
    static int dumped, checked;
    if (!checked) { checked = 1; dump = getenv("AG_SYNCDUMP"); }   /* for tools/mode_map.py */
    if (booting) {
        synced = 1;
        pc_break();
        return;
    }
    if (dump && !dumped) {
        dumped = 1;
        pc_dump(dump);
    }
    if (pending && have_screen) pc_break();     /* modeswitch_service runs next */
}

/* 0800:1339 (the program's start), 1EAD, 2021, 25E3, 263A, 2853, 2E18, 2EDA, 3191, 941D,
 * F360: a screen starts */
void modeswitch_probe_screen(void)
{
    if (booting) return;
    screen = cpu;
    have_screen = cpu.ip != 0x1339;
    enhanced_new_screen();
}

/* 1BAA:5425 and the like: boarding a vehicle, called far from 0800 */
void modeswitch_probe_board(void)
{
    if (booting) return;
    enhanced_new_screen();
    for (unsigned i = 0; i < sizeof boards / sizeof boards[0]; i++)
        if (boards[i].routine == cpu.ip) {
            boarding = cpu;
            boarding.sp += 4;           /* before the far call */
            boarding.cs = SEG_MAIN;
            boarding.ip = boards[i].site;
            have_boarding = 1;
        }
}

/* Starts ARMOUR in the other mode on a machine of its own, as the launcher started
 * this one, and keeps that machine at its first menu frame. */
static PcMachine *boot(int vga_mode)
{
    char exe[600], tail[128];
    uint8_t mailbox[14];
    snprintf(exe, sizeof exe, "%s", pc_exe());
    const uint8_t *psp = mem + (PSP_SEG << 4);
    size_t n = psp[0x80] < sizeof tail ? psp[0x80] : sizeof tail - 1;
    memcpy(tail, psp + 0x81, n);
    for (size_t i = 0; i < n; i++)
        if (tail[i] >= '0' && tail[i] <= '3') {
            if (tail[i] != '0') ega_digit = tail[i];
            tail[i] = vga_mode ? '0' : ega_digit;
            break;
        }
    memcpy(mailbox, mem + 0x4F0, sizeof mailbox);      /* 0040:00F0, see launcher.c */

    opl_swap();
    sb_swap();
    mt32_swap();
    PcMachine *self = pc_machine_park();
    PcMachine *other = NULL;
    if (self && !pc_init(pc_root(), exe, "")) {
        memcpy(mem + 0x4F0, mailbox, sizeof mailbox);
        if (!pc_exec(exe, tail, n)) {
            booting = 1;
            synced = 0;
            uint64_t start = cpu.icount, press = start;
            int eden = 0;
            while (!synced && cpu.icount - start < 300000000u) {
                if (cpu.icount >= press) {      /* a key, until the title gives way to the menu */
                    pc_press(0x31);
                    press = cpu.icount + 10000000u;
                }
                if (pc_run_until(pc_vtime() + PIT_HZ / 100) < 0) break;
                launcher_answer_eden(&eden);
            }
            booting = 0;
            if (synced) other = pc_machine_park();
        }
    }
    if (self) pc_machine_unpark(self);
    opl_swap();
    sb_swap();
    mt32_swap();
    if (!other) fprintf(stderr, "[modeswitch] could not start the %s version\n", vga_mode ? "VGA" : "EGA");
    return other;
}

static void perform(void)
{
    int to_vga = !modeswitch_vga();
    int enhanced = enhanced_enabled();
    enhanced_enable(0);
    if (!boot_image[to_vga]) boot_image[to_vga] = boot(to_vga);
    const PcMachine *other = boot_image[to_vga];
    if (!other) {
        enhanced_enable(enhanced);
        return;
    }

    /* what the start sets up, and the other mode's file cache */
    const uint8_t *om = pc_machine_memory(other);
    for (unsigned i = 0; i < mode_map_count; i++)
        memcpy(mem + mode_map[i].lo, om + mode_map[i].lo, mode_map[i].len);
    uint32_t t = LIN(SEG_DATA, EMS_TABLE);
    memcpy(mem + t, om + t, EMS_TABLE_END - EMS_TABLE);
    pc_copy_ems(other);

    /* its video mode, with nothing on screen yet */
    Vga *v = malloc(sizeof *v);
    if (v) {
        *v = *pc_machine_vga(other);
        memset(v->planes, 0, sizeof v->planes);
        vga = *v;
        free(v);
    }
    vga_clear_records();                /* enhanced mode's 2D colours were the other mode's */

    /* back to the start of the screen */
    uint64_t icount = cpu.icount;
    if (have_boarding && screen.cs == SEG_MAIN && screen.ip == IN_VEHICLE) {
        /* Boarding first sets up the EGA cockpit's raster interrupt (0800:F632, mode 1)
         * when the vehicle has left its lift: on the lift (word 18h of the vehicle
         * nonzero) the vehicle's screen sets mode 2 itself. */
        cpu = boarding;
        if (rw(SEG_DATA, (uint16_t)(rw(SEG_DATA, VEHICLE) + 0x18)) == 0) {
            push16(cpu.ip);
            cpu.ip = 0xF632;
        }
    } else {
        cpu = screen;
        if (cpu.cs == SEG_MAIN && cpu.ip == HQ_FIRST) {
            /* HQ's first entry also resets the selections and starts its music: enter it
             * again past those, after its EGA palette (0800:46F1) as the first entry sets */
            push16(HQ_AGAIN);
            cpu.ip = HQ_PALETTE;
        }
    }
    cpu.icount = icount;
    rt_irq_line = 1;
    enhanced_enable(enhanced);
    fprintf(stderr, "[modeswitch] now %s, screen %04X:%04X\n", to_vga ? "VGA" : "EGA", cpu.cs, cpu.ip);
}

int modeswitch_service(void)
{
    if (!pending || rt_program != &recomp_program_armour || cpu.cs != SEG_MAIN || cpu.ip != 0x11FE) return 0;
    pending = 0;
    perform();
    return 1;
}
