# The small programs: ARMOUR.EXE, PSYG, SOUND.EXE, FILM

All four are read in their unpacked form (`build/unpacked/dosbox/`, see
docs/RESOURCES.md for the packers). Addresses are run-time segments with the image
loaded at 0800 (PSP at 07F0); Ghidra and `tools/disasm.py` number them 0x800 higher
(pass the program name as the 3rd argument of `disasm.py`).
Marks: **[V]** verified by running or by the data, **[C]** read from the code, **[I]** inferred.

`RUN.BAT` runs `sound` then `armour`.

## ARMOUR.EXE: the launcher

Image 18880 bytes, entry 0800:0000, DS = 0842, stack 0857:0100. The menu screen
animation (14384 bytes) is at 0867:0001, the CPU test at 0867:3831.

### Data (DS = 0842)

| offset | content |
|---|---|
| 000C, 0011, 0016 | `psyg`, `film`, `armour` (no extension: the files have none) |
| 001D | word: name offset for the next EXEC |
| 001F | EXEC parameter block: environment 0 (inherit), tail far pointer 0842:002D, FCBs 0 |
| 002D | command tail: length 7, `' '`, digit (002F), `'#'`, far pointer 0842:0035 (no CR) |
| 0035 | the **mailbox**, 14 bytes (0035..0042), initially `00 00 00 00 00 FF 00 ...` |
| 0043, 0045 | SS, SP saved across EXEC |
| 0047 | "ERROR! You must have a 286 CPU or higher to run "ARMOUR-GEDDON" !" |
| 008D | "ERROR! You must have a VGA card ..." (no reference found: unused) |
| 00D6, 00E8, 00F7 | "Not enough memory", "File not found", "Disk read error" |
| 0107 | "Please Insert Disk 4 For Tandy" (no reference found: unused) |
| 0126 | "Tech-Noir / Armour-Geddon / 291092" (the start banner) |

### Step by step (0800:0000)

1. CPU test (0867:3831, flags tricks; returns 86, 186, 286, 386 or 486 decimal). Below 286:
   print the 286 error, exit code 1. [C]
2. Video detection (0800:0267), flags in CS:0262..0266: [C]
   - INT 10h AX=0580h answering (PCjr/Tandy): no EGA/VGA, mode 6;
   - INT 10h AH=12h BL=10h unchanged (no EGA): CGA (CRTC 3D4h cursor register read back)
     gives mode 6; else MDA/Hercules (3B4h, then the 3BAh retrace bit for Hercules), mode 7
     and the mono text segment B000;
   - EGA present: DAC write-index read-back (3C8h returns 1 after a 3-byte write) means VGA:
     CS:0264 = 1 and mode 12h; plain EGA: CS:0264 = 0, mode 3.
   - CS:0263 = EGA-capable, CS:0264 = VGA-capable.
   Then print the banner "Tech-Noir Armour-Geddon 291092" and wait 150 retraces.
3. Menu (0800:0366): text mode 3 (or 7), cursor off, play the screen animation at
   0867:0001: a list of `(u16 offset, u16 char+attribute)` pairs written to text memory;
   FFFFh ends a frame (wait 2 retraces; at frame 52 the border colour is set to 1),
   FFFEh ends the list (105 frames, about 3 s). The final screen: [V, rendered from the data]
   ```
   ---- 'Armour-Geddon' ----
   Please select video mode.
     1. VGA hi-performance
     2. EGA 16 colours
     3. VGA (older cards & LCD)
     4. VGA 256 colours
   ```
   Lines the hardware cannot run get attribute 36h (0800:009D; line 1, 3 and 4 need
   VGA, line 2 needs EGA). The keyboard buffer is flushed and the memory block shrunk to
   0867h - PSP paragraphs (INT 21h/4Ah).
4. Key loop (0800:0057, INT 21h/07h): [C]

   | key | game digit | needs |
   |---|---|---|
   | 1 | 1 (VGA hi-performance) | VGA |
   | 2 | 2 (EGA 16 colours) | EGA |
   | 3 | 3 (VGA, older cards and LCD) | VGA |
   | 4 | 0 (VGA 256 colours) | VGA |
   | Esc | quit: text mode 3, exit 0 | |

   A key for missing hardware beeps (INT 10h/0Eh, BEL). This answers the open point in
   RESOURCES.md: digits 1 and 3 are the two 16-colour modes on VGA hardware, 2 is real EGA.
5. Run (0800:0109): store the digit at 002F, reset the text mode, then
   ```
   if digit != 2:  psyg <d>#mb ; film 0#mb        (the intro; EGA cards skip it)
   loop:
       psyg <d>#mb ; armour <d>#mb
       r = mailbox[4]
       if r == 0: text mode 3, exit 0
       psyg r#mb ; film r#mb                       (an ending; then the game again)
   ```
   `<d>` is the menu digit, `#mb` the far pointer to the mailbox (0842:0035). [C]
6. EXEC errors (0800:0181, INT 21h/4B00h): 8 "Not enough memory", 2 "File not found",
   5 "Disk read error" are printed, a key is awaited, and the launcher exits with that
   error number as its exit code; any other error is ignored. [C]

### The mailbox

ARMOUR finds it through the 4 bytes after `#` (copied to DS:195C at 0800:1383, flag
DS:195B = 1). Layout (14 bytes): [C]

| bytes | meaning | written / read by ARMOUR |
|---|---|---|
| 0..3 | a 32-bit value, saved from [DS:B4A4] when a game ends with an ending film and restored at the next start; the score: 8 packed BCD digits, low byte first; 1000:E168 adds a target's score to it with `daa` (MAP.md, target descriptor +1E), 1BAA:0102 clears it for a new game and 1BAA:0134 turns it into digits for the high-score table [C] | written 0800:5310, read 0800:1EBF |
| 4 | result: 0 = quit to DOS, 1 = the failure ending (FILM 1, FAIL.ENZ), 2 = the winning ending (FILM 2, ARMEND.ENZ; identified by watching both). What sets 1 and 2: see "How a game ends" below | written 0800:5310 (1 at 0800:530A, 2 at 0800:530E); read at 0800:1430 (skip EDEN) and 0800:1EBF (go to 0800:2483, which clears it and continues with the score / high-score path) |
| 5 | FFh = joystick question not asked yet; then 1 = analogue joystick, 0 = none | 0800:081B asks "Use analogue joystick? (Y/N)" when FFh (Y: calibrate, 0800:0868), 0800:0877 saves |
| 6..13 | joystick calibration, 4 words ([DS:02A0], [029E], [02A4], [02A2]) | saved 0800:0877, restored 0800:0844 |

The mailbox keeps the joystick answer, the score and the EDEN state across the restarts
of ARMOUR within one launcher session. Note: `src/launcher.c` initialises only 10 bytes at
0040:00F0; ARMOUR writes up to byte 13 (0040:00FD), still inside the 16-byte BIOS
inter-application area, so it works, but the comment there ("10-byte mailbox") is short of
the original's 14. [C]

At exit (0800:00E2..0800:0193) ARMOUR leaves graphics mode on when mailbox[4] != 0 (an
ending film follows) and sets text mode 3 otherwise. Exit codes: 0 normally (the INT 21h
function in [DS:00BE] = 4C00h), 2 after "I could not find the file '...' anywhere, sorry."
([DS:00BE] = 4C02h, 0800:0155), 0 after a failed EDEN logon (docs/formats/CODELIST.md). [C]

## PSYG: the Psygnosis logo

Image 65680 bytes: 0x1B0 bytes of code and data, then the picture at 081B:0000. [V]

1. DS = 0809. INT 10h AH=12h BL=10h (EGA present?) and the DAC write-index read-back
   (VGA?). Without VGA: text mode 3, cursor at row 12, column 31, print "Please Wait.....",
   exit 0.
2. With VGA: mode 13h; set 96 DAC entries (INT 10h AX=1012h, BX=0, CX=60h) from
   081B:FA00; copy 64 KB (32768 words) from 081B:0000 to A000:0000 (the 64000-byte
   picture uses colours 0..31 only); exit 0. [V: rendered from the data, it is the
   "PSYGNOSIS PRESENTS" logo with the owl]

It does not wait and does not read its command line. The logo stays on screen while the
launcher loads the next program (FILM decodes its first film, ARMOUR loads its data), and
FILM draws into the mode 13h it leaves set. [C]

## SOUND.EXE: sound card setup

Image 33824 bytes, entry 0800:0001, DS = 0F01, menu screen (80x25 text, char+attribute)
at 0F28:0000, SHADOW code at 0E7F (same as ARMOUR's and FILM's). [V for the data]

1. Read the 4th byte of the command tail and compare it with `d`; the result is not used
   (a test was removed): hardware detection always runs. [C]
2. SHADOW search list `armour`, `film` (DS:0160). Detect the display as ARMOUR.EXE does
   (0800:17B4): mono cards use B000 and mode 7. Copy the menu screen (0800:18A4), border
   colour 1, flush the keyboard. [C]
3. Probe the cards (0800:0093, rows 14..17): print "Testing...", load the driver (disk
   first, else the archive; LZSS-decoded by 0800:15C4) to 099B:0000 and call its init
   099B:0004 with AX=FFFFh (probe) and DS:SI = two far pointers to RETF stubs; AL != 0
   prints "(detected)", otherwise blanks. Order: `adlib.enc`, `blaster.enc`,
   `proaudio.enc`, `roland.enc` (`gold.enc` is skipped). [C]
4. If a Sound Blaster, ProAudio Spectrum or AdLib Gold answered ([DS:0110] = 1), check
   EMS (0800:18DF: device `EMMXXXX0`, INT 67h status, version >= 3.0, page frame, at least
   4 free pages = 64 KB); without it beep and print on row 24 "Warning! You do not have the
   64k of EMS 3.0 needed to choose cards 2/3/4 !". [C]
5. The screen (rendered from 0F28:0000): [V]
   ```
   Armour-Geddon Sound Board Selection........
     Note:-  This mini-program should only be used if you have a non-standard sound
             card which fails the game's auto-detect. It creates the file 'sound.cfg'
             which the game looks for and uses even if it doesn't think your card is
             there. Do not select a card you don't have!
     Select Sound Board........
        1. Adlib Compatible  (base model)
        2. Sound Blaster     (Needs 64k EMS!)
        3. ProAudio Spectrum (Needs 64k EMS!)
        4. Roland LAPC1
        5. Auto-Detect       (Default)
        6. No Sound.
   ```
6. Key loop (INT 21h/07h). Keys 1..6 write one byte to `sound.cfg` (created/truncated in
   the current directory, 0800:16D6): [C]

   | key | byte | FILM/ARMOUR driver |
   |---|---|---|
   | 1 | 0 | adlib.enc |
   | 2 | 2 | blaster.enc |
   | 3 | 3 | proaudio.enc |
   | 4 | 4 | roland.enc |
   | 5 | 5 | auto-detect |
   | 6 | 6 | no sound |
   | Esc | file not written | |

   Value 1 (`gold.enc`, AdLib Gold) is understood by FILM (and per docs/PROGRESS.md by
   ARMOUR) but SOUND.EXE never writes it. Then text mode 3, border colour 0, exit 0. A
   write error prints "Error saving file!, disk full or write protect?" and also exits 0.

## FILM: the film player

Command line `film <digit>`: 0 intro (01..07.ENZ, with music), 1 FAIL.ENZ, 2 ARMEND.ENZ
(any other digit counts as 0). It reads `sound.cfg` and a sound driver, plays the films
from its own SHADOW archive (LZHUF-compressed FLI files) at 6 retraces per frame, can be
skipped with Esc, Space or Enter, holds the intro's last frame for about 4.3 s, and exits
with code 0 (1 only when shrinking its memory fails). It never sets a video mode and
ignores the mailbox pointer. Details: docs/formats/FILM.md. [V]

## Whole sequence (original launcher)

```
ARMOUR.EXE menu -> digit d
  PSYG (logo stays up) -> FILM 0 (intro)                    [not for d = 2]
  PSYG -> ARMOUR d    (joystick question and EDEN on the first run only)
     result 0 -> DOS
     result r -> PSYG -> FILM r (1: FAIL.ENZ, 2: ARMEND.ENZ) -> PSYG -> ARMOUR d ...
```
`src/launcher.c` follows this order (the menu is replaced by the digit given to the port,
and digit 2 skips the intro as here); the only difference found is that it passes PSYG the
game digit before an ending where the original passes the result digit, which PSYG ignores.

### How a game ends

0800:530A (DL = 1) and 0800:530E (DL = 2) fall into 0800:5310, which writes the score and
DL to the mailbox, sets [3D34] = FFFFh and leaves ARMOUR. Every way there needs the
MISC screen's TRAINING MODE switch [3D46] at 0 (OFF). The button at 0800:229B flips it
(only while no game is running, [3662] != 0), 0800:22B0 shows "OFF" or a lit box, and
in a link game the master sends it to the other machine (3016:01BD; received at
1BAA:CF06). Training mode also places the kind 20h targets (MAP.md), runs a countdown
three times as fast (1BAA:9440) and takes vehicle field +12h instead of +14h when a
vehicle is reset (0800:3B56). The MISC "mode" field is a different thing (0800:2388):
STAND-BY while no game is running ([3662] != 0, as after an ending, 0800:2483, and before
the first game), else MULTIPLE when [372C] is negative (a link game) or SINGLE. Three jumps lead
there (found by scanning the code for jumps to 530A/530E): [C]

- **Win, in play (0800:E1BE).** Object type 51 (33h) is a neutron bomb going off: when a
  neutron bomb shell (type 40, 28h; the NEUTRON BOMB store item at DS:6FC0) hits
  something, 1BAA:631A turns it into type 51 with a 40-tick countdown at [SI+EAh]. Its
  handler (0800:E1B5, entry 51 of the object handler table at DS:B1B4) calls 1BAA:1C56,
  which counts down and, at 20 ticks left, checks that the blast is within FA00h units
  in x and in z of (8A0C73h, 81F603h) and that training mode is off. That point is the enemy keep
  (`keep1b`, map cell x 17, z 16, at (8A1133h, 81F5C2h)), beside the transformer at
  network node 0. So the game is won by dropping a neutron bomb on the enemy keep, in a
  game outside training mode. [C]
- **Loss, in play (0800:EB77).** The object at [C18E] has a 32-bit counter at [SI+4]
  that 0800:4512 shows as a percentage (counter / 1200, followed by "%"). When it reaches
  17700h (80 %), the game is lost; in training mode it stays at 80 % instead. The failure
  film shows the enemy satellite firing on the planet. [C; what the counter stands for
  is [I]]
- **Test codes (0800:2531 / 2534).** "init/hardware" on the MISC screen (0800:2517)
  shows the link and joystick menu ("CHOOSE.... 1) USE SERIAL PORT COM1 ..."). 1BAA:07B2
  reads its keys and also matches two hidden words: typing WINANIM (scan codes at
  1BAA:0800) ends the game with result 2, LOSEANIM (1BAA:080A) with result 1. Checked in
  the port: the mailbox result is 2 and 1, and in a launcher run WINANIM plays FILM 2
  (ARMEND.ENZ) and then the high-score table. [O]

**Endings on an EGA card.** ARMOUR.EXE runs PSYG and FILM after an ending whatever the
card. Checked in the port with digit 2 (EGA card) and WINANIM: PSYG 2 sets mode 13h,
FILM 2 plays ARMEND.ENZ in 256 colours, then the high-score table follows and ARMOUR
comes back in EGA with the MISC screen at STAND-BY. A real EGA card has no mode 13h, so
there the film would draw into whatever mode the BIOS leaves; the original was evidently
not tested that way. The port shows the film, which is what a VGA owner of the EGA
version saw. [O]

## Open questions

- None at the moment.
