/* The sequence of the original launcher, ARMOUR.EXE: the Psygnosis logo (PSYG),
 * the intro film (FILM 0), then the game (ARMOUR) after the logo again; when the
 * game ends with a result, the matching ending film (FILM <result>) runs and the
 * game starts over. Graphics mode 2 skips the logo and the intro, as there. */
#ifndef AG_LAUNCHER_H
#define AG_LAUNCHER_H

typedef struct Launcher {
    char exe_dir[512];                  /* directory of the unpacked PSYG, FILM, ARMOUR */
    char digit;                         /* graphics mode digit '0'-'3' */
    char result;                        /* film to show after the game: '1', '2' */
    int step;
} Launcher;

/* Prepares the PC and starts the first program. 0 on success. */
int launcher_start(Launcher *l, const char *game_dir, const char *exe_dir, char digit);

/* Sets pc_set_alloc_plan for rt_program: ARMOUR's blocks sized for both graphics
 * modes (src/game/alloc_plan.c), none for the others. */
void launcher_memory_plan(void);

/* Types the code the EDEN copy check (23AA:8050) expects, once ARMOUR has waited for
 * it at 20 calls: *state counts them, -1 once answered. */
void launcher_answer_eden(int *state);

/* Starts the next program after the current one has exited. Returns 0 if one was
 * started, 1 when the player has quit, -1 on an error. */
int launcher_next(Launcher *l);

#endif
