# FILM and its .ENZ films

Addresses are run-time segments (image loaded at 0800, PSP at 07F0), as the headless
runner, the emulator and the recompiler use them. Ghidra and `tools/disasm.py` number the
same code 0x800 higher (FILM 0800:xxxx = Ghidra 1000:xxxx; pass `FILM` as the 3rd argument).

Status marks: **[V]** verified (by decoding the data and comparing with the running
program, or by an exact match with tables in the code), **[C]** read from the code but not
exercised separately, **[I]** inferred.

## Summary

- An `.ENZ` member of FILM's SHADOW archive is an **Autodesk Animator FLI** file
  (magic `AF11`, 320x200, 8 bit) compressed with **LZHUF** (not the LZSS of ARMOUR's
  archive). [V]
- `build/data/film/*.ENZ` written by `tools/extract_all.py` are wrong: that script runs
  the LZSS decoder over these members too. Use `tools/lzhuf.py` (or `tools/enzview.py`,
  which reads the members straight from `build/unpacked/dosbox/FILM`).
- FILM uses only three FLI chunk types: `FLI_COLOR` (11) and `FLI_BRUN` (15) in the first
  frame, `FLI_LC` (12) in all others. Every file ends with the FLI ring frame, which
  turns the last frame back into the first one. [V]
- One frame per 6 vertical retraces: 11.67 frames/s at 70 Hz. The `speed` field of the
  header is ignored. [V]

## Compression: LZHUF (0800:04D1)

FILM opens the member through its SHADOW virtual open (0CAC:04D7) and decodes it with
its own LZHUF routine, which is Okumura and Yoshizaki's LZHUF (1988) unchanged: [V]

| item | value | code |
|---|---|---|
| header | u32 little-endian decompressed size, then the bit stream | 0800:04F3 (size only, AX=0), 0800:0541 |
| bit input | 16-bit big-endian words, MSB first, read through a 512-byte buffer | 0800:088B, 0800:090C |
| alphabet | 314 symbols: 0-255 literals, 256-313 = match length 3..60 | 0800:05A6 |
| Huffman | adaptive, 627 nodes, rebuilt when the root count reaches 8000h | 0800:0662 (init), 06CF (reconst), 07C4 (decode + update) |
| positions | upper 6 bits via the d_code/d_len tables at 0800:2DD8 / 2CD8, lower 6 bits plain | 0800:089A |
| window | 4096 bytes, filled with spaces (20h); writing starts at 0FC4h (N-F) | 0800:057B |

`tools/lzhuf.py` implements it; its tables match the bytes at 0800:2CD8/2DD8, and the sizes
decoded agree with the u32 headers for all nine members.

| member | packed | FLI size | frames (header) | shown by FILM | speed field | content |
|---|---|---|---|---|---|---|
| 01.ENZ | 217928 | 415480 | 42 | 0..39 | 0 | ship approaching, planet |
| 02.ENZ | 37913 | 66500 | 40 | 0..37 | 4 | |
| 03.ENZ | 22357 | 64028 | 140 | 0..137 | 4 | |
| 04.ENZ | 27244 | 51168 | 56 | 0..53 | 4 | |
| 05.ENZ | 39207 | 71066 | 19 | 0..16 | 4 | |
| 06.ENZ | 25019 | 49078 | 50 | 0..47 | 4 | |
| 07.ENZ | 17397 | 35818 | 115 | 0..112 | 4 | |
| ARMEND.ENZ | 259497 | 491840 | 101 | 0..98 | 4 | a base on a plain, a craft flies over, the base explodes into white |
| FAIL.ENZ | 151112 | 316942 | 268 | 0..265 | 3 | satellite over the planet; close-up of the satellite firing; a beam hitting the ground |

(`tools/enzview.py <member> <outdir>` writes a contact sheet of each.)

## FLI container

All little-endian. Only the fields FILM reads are marked "used".

```
header (128 bytes)
  +00 u32 file size                       (equals the LZHUF size)
  +04 u16 AF11h magic                     not checked
  +06 u16 frames N (ring frame excluded)  used: 0800:01CD
  +08 u16 width 320, +0A u16 height 200, +0C u16 depth 8
  +0E u16 flags (3; FAIL.ENZ 0)
  +10 u16 speed in 1/70 s (0, 3 or 4)     ignored
  +12..+7F zero, except byte +17 = 0/1/2  ignored
frame (from 80h; N frames, then the ring frame)
  +00 u32 frame size (header included)
  +04 u16 F1FAh magic                     not checked
  +06 u16 chunk count                     used: only frames with exactly 1 chunk are drawn
  +08 8 bytes reserved
  chunks: u32 chunk size (header included), u16 type, data
```

FILM does not walk the first frame's chunks: it takes the palette from file offset 9Ah
and the BRUN chunk from 39Ah. All nine files have exactly that layout (frame 0 =
COLOR chunk of 30Ah bytes with one packet of 256 colours, then BRUN). [V]

### FLI_COLOR (11), frame 0 only

`u16 packets`; per packet `u8 skip, u8 count (0 = 256)`, then count RGB triplets of
6-bit VGA DAC values. FILM copies the 768 bytes at file offset 9Ah to 0800:2EDA and
writes all 256 DAC entries (0800:0297, 0800:02B8). There are no palette changes
inside a film; each film sets its own palette when it starts. [V]

### FLI_BRUN (15), frame 0 (0800:01CD)

Byte-run compressed full screen, written sequentially from A000:0000 until 64000 pixels
are done: [V]
```
per line:   u8 packet count
per packet: s8 n;  n >= 0: the next byte repeated n times
                   n <  0: -n literal bytes follow
```
FILM does not reset the position per line; it relies on every line being 320 pixels.

### FLI_LC (12), the other frames (0800:02CD)

Delta against the previous frame: [V]
```
u16 lines to skip, u16 line count (FILM ignores the count; it stops at the end of the
chunk, from the chunk size, or at line 200)
per line:   u8 packet count (0 = line unchanged)
per packet: u8 x skip, s8 n;  n > 0: n literal bytes follow
                              n < 0: the next byte repeated -n times
```
Pixel offset = line * 320 + x (0800:03E8). Note that the sign convention is the opposite
of BRUN's.

### Empty frames

Frames with 0 chunks (16 bytes) hold the picture for one frame period; they are how the
films pause (03.ENZ has 20, FAIL.ENZ 87). FILM skips any frame whose chunk count is not
exactly 1 (0800:0329) and does not check the chunk type. [V]

## Playback (0800:000E)

1. Shrink the memory block to 1042h - PSP paragraphs (INT 21h/4Ah); on failure print
   "Mem dealloc error, exiting." and exit with code 1 (0800:011B). [C]
2. Read the digit from the command tail (third byte of PSP:80h, i.e. after the length
   byte and the space). A value above 2 counts as 0. Stored at CS:000C. The mailbox
   pointer that ARMOUR.EXE appends is not read. [V]
3. Set the SHADOW search list to `armour`, `film` (0CAC:0000, AX=4000h, list at
   1030:000C): files are looked up in ARMOUR's archive first, then FILM's, then on disk. [C]
4. Sound: 0800:3264 (see below). Then hook INT 8 and set the PIT to divisor 4277h
   (70.1 Hz) (0800:343D). [C]
5. Main loop (0800:0095), per frame:
   - 0800:013C advances the film script (below) and draws the next frame;
   - Esc, Space or Enter abort (sets CS:000D = 1);
   - wait for 6 vertical retrace starts (0800:012C, port 3DAh bit 3), then for at least
     one 35 Hz tick of the timer since the frame began (0800:3517);
   - stop after the script's end marker or when more films have been started than the
     limit at CS:004E (7 for the intro, 1 for the endings).
6. Free the film's memory. After the intro (mode 0) and only if not aborted, keep the
   last frame for 300 retraces (about 4.3 s). Stop the music (0800:3329), restore INT 8,
   the PIT and the speaker (0800:3469), exit with code 0. [V for the films shown and the
   hold, C for the rest]

FILM never sets a video mode: it draws into whatever mode 13h screen PSYG left behind
(no INT 10h anywhere in FILM). [V]

### Film script

| mode (command digit) | script at | films | music |
|---|---|---|---|
| 0 | 0800:31F1 | 01.enz ... 07.enz | song 1 |
| 1 | 0800:323F | fail.enz | not started |
| 2 | 0800:3231 | armend.enz | not started |

The mode is dispatched through the table at 0800:0048 (0050h, 0070h, 0060h), so **mode 1
plays FAIL.ENZ and mode 2 plays ARMEND.ENZ**. Checked by running `FILM 1` and `FILM 2`
headless and matching the screenshots (see below). [V]

Script entries: `name\0, u8 replays, u8 hold`, then FFh ends the list. A byte FEh inside
a name is followed by a byte stored at CS:31DC, which nothing reads (a leftover; no script
uses it). All shipped entries have replays = hold = 0. [V for the data, C for the meaning]

`0800:013C` per call:
1. while frames remain (CS:31E9): draw the next LC frame (0800:02CD);
2. else while CS:31E1 (replays) > 0: decrement, draw frame 0 again and restart;
3. else while CS:31E2 (hold) > 0: decrement, draw nothing (one frame period);
4. else take the next script entry: load the film (0800:0469: free the previous film,
   open, read the u32 size, allocate size/16+1 paragraphs, LZHUF-decode the whole file
   into memory), set its palette, draw frame 0. A film that cannot be opened or
   allocated is skipped. FFh returns carry: end of the film sequence.

The remaining-frame counter starts at N - 3 (0800:01D5: `[6] - 1 - 2`), so FILM shows
frames 0 .. N-3 and **never shows the last two frames nor the ring frame** of a file. The
headless screenshots confirm this (the last frames seen are 01.ENZ #39 and 07.ENZ #112). [V]

### Timing

- Frame period: 6 retraces = 85.7 ms at 70 Hz (11.67 frames/s) plus decode time; the 35 Hz
  tick test never adds anything at that rate. [V: the headless run shows about 4.2 frames
  per 0.357 s screenshot interval]
- Each film's loading (LZHUF decode) happens between films with the screen frozen.
- Intro: 448 frames shown, about 38 s of playback, plus loading and the 4.3 s hold: about
  47 s in all. FILM 1 (FAIL.ENZ): 266 frames, about 23 s. FILM 2 (ARMEND.ENZ): 99 frames,
  about 9 s plus loading.

### Timer and sound

- INT 8 handler at 0800:34B1: if a sound driver is loaded, calls the driver's entry
  0D2F:0000 with AX=FFFFh (its music tick); every second tick increments the frame tick
  counter CS:34B0; every fourth tick chains to the old INT 8 (so the BIOS clock runs at
  17.5 Hz while a film plays, about 4% slow). [C]
- 0800:3264: open `sound.cfg` from disk (plain DOS open). Its byte selects the driver
  (jump table 0800:329A): 0 `adlib.enc`, 1 `gold.enc`, 2 `blaster.enc`, 3 `proaudio.enc`,
  4 `roland.enc`, 5 auto-detect, 6 none. With no file, or 5, the drivers are tried in the
  order proaudio, gold, blaster, roland, adlib until one initialises; with a file naming a
  card, only that one is tried. [C]
- The driver is read from disk if present, else from the SHADOW archives (it lives in
  ARMOUR's, LZSS-compressed; decompressed by 0800:49AC) to 0D2F:0000, then initialised
  through 0D2F:0004 with AX=0 and DS:SI = two far pointers to RETF stubs (0800:3262/3263);
  AL != 0 means success. [C]
- Music: only the intro starts it, by writing 1 to the driver's byte at 0D2F:0008 (the song
  number); at the end FILM writes FFh there and calls 0D2F:0000 once more. The endings play
  no music unless the driver starts one on its own. [V: the intro's music records with
  the AdLib and the Sound Blaster driver (`AG_WAV`), sound through all 25 s]
- The song starts at the end of the sound setup (0800:3324), before the first film is
  unpacked (0800:0469 -> 04D1, about 45 million instructions for 01.ENZ, with interrupts
  on). How long the music plays over the Psygnosis logo before the first frame therefore
  depends on the CPU's speed: in DOSBox at its usual speed it starts with the film. The
  port's clock (20 million instructions a second) gave two seconds of music over the logo,
  so `src/game/film.c` runs the unpacking without counting its time: the first frame now
  comes 0.35 s after FILM starts, with the music. `AG_VERIFY=film_unpack` matches the
  original. [O]
- The headless log shows the lookups: `open sound.cfg`, `open failed: adlib.enc`,
  `open armour` (the driver from ARMOUR's archive), then `open film` per film. [V]

## Check against the running program

`AG_REALTIME=20000000 build/cmake/ag_headless.exe build/game build/game/FILM <m> ...`
writes a screenshot every 357 ms of virtual time when the screen changed. Each screenshot
was compared pixel for pixel (RGB) with every frame `tools/enzview.py` decodes:

| run | screenshots | exact matches | the others |
|---|---|---|---|
| FILM 0, 1000M instructions | 105 | 103, all from 01..07.ENZ in order | #0 black (before the first film); #1 frame 2 of 01.ENZ drawn under a different DAC state while still loading (headless start-up when FILM runs without PSYG) |
| FILM 1, 700M | 47 | 45, all FAIL.ENZ | #0 black, #1 the same start-up artifact |
| FILM 2, 700M | 23 | 21, all ARMEND.ENZ | as above |

The decoder is also self-consistent: in all nine files the ring frame decodes to exactly
frame 0.

## Tools

- `tools/lzhuf.py <in> <out>`: decompress one raw member.
- `tools/enzview.py <file|MEMBER.ENZ> [outdir] [--frames] [--sheet] [--all] [--raw]`:
  PNG frames and/or a contact sheet of the frames FILM shows (`--all`: every frame,
  including the ring frame).

## Settled

- By watching both: mode 2 (ARMEND.ENZ, the base destroyed) is the winning ending, mode 1
  (FAIL.ENZ, the satellite firing on the planet) the failure. What ends a game with each
  (a neutron bomb on the enemy keep; the WINANIM and LOSEANIM test codes): PROGRAMS.md,
  "How a game ends".
- The endings play no music: FILM never writes a song number for modes 1 and 2, and a
  WINANIM launcher run recorded with the AdLib driver (`AG_WAV`) is silent while
  ARMEND.ENZ plays. [V]

## Open questions

- None at the moment.
