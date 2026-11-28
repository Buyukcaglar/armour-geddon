/* The PC the recompiled program runs on: DOS, BIOS, EMS, keyboard, timer, VGA. */
#ifndef AG_PC_H
#define AG_PC_H

#include <stddef.h>
#include <stdint.h>

#define PSP_SEG 0x07F0u        /* like DOS 5/6 with DOS=HIGH; image at 0x0800 */
#define MEM_TOP 0xA000u

/* Prepares memory (IVT stubs, BIOS data area) and loads the MZ executable `exe`
 * with command tail `tail`. Files are opened relative to `root`. 0 on success. */
int pc_init(const char *root, const char *exe, const char *tail);

/* Runs the next program, as the launcher does with DOS EXEC once the previous one
 * has exited: memory, vectors, files and EMS start fresh; the screen, the BIOS
 * data area, the clock and the keyboard queue carry over. 0 on success. */
int pc_exec(const char *exe, const char *tail, size_t n);   /* tail: n bytes, may hold 0 */

void pc_press(uint8_t scancode);        /* queue make + break */
void pc_key(uint8_t scancode);          /* queue one make or break code */

/* Mouse driver (INT 33h); without pc_mouse_enable(1) there is none. Motion is in
 * mickeys (2 per 320x200 pixel); buttons: bit 0 left, bit 1 right, bit 2 middle. */
void pc_mouse_enable(int on);
void pc_mouse_move(int dx, int dy);
void pc_mouse_buttons(int buttons);
int pc_mouse_idle(void);                /* 1 once the program has read all motion */

#define PIT_HZ 1193182u

/* Slice mode (default, matches tools/emu/pcemu.py): raises the next hardware
 * interrupt, keyboard if a scancode is queued, else timer. */
void pc_tick(void);

/* Real-time mode: time is derived from the instruction count; PIT, PIC and VGA beam
 * follow it. pc_run_until runs to the given virtual time (PIT clocks). */
void pc_set_realtime(uint64_t instructions_per_second);
uint64_t pc_vtime(void);
int pc_run_until(uint64_t vt);         /* -1: cannot continue, 1: pc_break */
void pc_break(void);                    /* from a probe: pc_run_until returns at its address */

/* Real-time mode: moves up to `max` samples of mixed AdLib and Sound Blaster output
 * (OPL_RATE, mono) produced up to now; returns the number moved. */
size_t pc_audio_take(int16_t *out, size_t max);

/* INT 10h AH=00. The launcher sets text mode before each program; FILM draws in
 * the 256-colour mode that PSYG (always run before it) leaves behind. */
void pc_set_video_mode(uint8_t mode);

void pc_dump(const char *path);         /* memory and EMS pages, for analysis */

/* Sizes (paragraphs) the program's DOS memory blocks keep at least, in allocation order,
 * from the next pc_init/pc_exec on; NULL for none. */
void pc_set_alloc_plan(const uint16_t *paras, int n);

/* The start of the next program as unpacked (MZ header values, the image's size in
 * bytes), from the next pc_init/pc_exec on; NULL for none. A file that starts
 * elsewhere is the packed original: its own unpacking code runs, interpreted, up to
 * that start, and the program then starts as the unpacked one would. */
typedef struct PcEntry { uint16_t cs, ip, ss, sp; uint32_t image; } PcEntry;
void pc_set_entry(const PcEntry *e);

int pc_exited(void);
const char *pc_exe(void);               /* path of the program started last */
const char *pc_root(void);              /* the game directory of pc_init */

/* A whole machine (memory, CPU, DOS state, EMS, timers, VGA) moved aside: park leaves
 * a switched-off machine in its place for pc_init, unpark brings the parked one back
 * and discards the current one. The sound cards are separate (opl_swap, sb_swap). */
typedef struct PcMachine PcMachine;
PcMachine *pc_machine_park(void);
void pc_machine_unpark(PcMachine *m);
void pc_machine_free(PcMachine *m);
const uint8_t *pc_machine_memory(const PcMachine *m);
const struct Vga *pc_machine_vga(const PcMachine *m);
void pc_copy_ems(const PcMachine *from);   /* its EMS and page frame replace the current ones */                    /* exit code, or -1 while running */

#endif
