# Sound: drivers, SOUND.CFG and SAMPLES.ENC

ARMOUR plays sound through one driver chosen at start: `ADLIB.ENC`, `BLASTER.ENC`,
`ROLAND.ENC` or `PROAUDIO.ENC` (a fifth name, `gold.enc` for the AdLib Gold, is in the
code but not in the archive). All four were written by Sound Images ("Music/FX by Sound
Images (c) 1992") and share one design: a byte-code sequencer for music and effects that
drives the card's synthesizer (OPL2 FM or MIDI), plus, on the two digital cards, 8-bit
samples from `SAMPLES.ENC` for vehicle engines and explosions.

Addresses: game code in Ghidra numbering (`1000:xxxx` = run-time `0800:xxxx`,
`23AA:xxxx` = run-time `1BAA:xxxx`, DS = run-time 3615). Driver offsets are offsets into
the decompressed files in `build/data/armour/`, which are also the run-time offsets in
segment **18A8**, where the driver is loaded.

Status marks: **[V]** verified (read in the code, or seen at run time), **[I]** inferred.

## Where the driver lives

- Run-time segment 18A8 is a 3020h-byte hole in the ARMOUR image (Ghidra 20A8). In the
  file it holds a stub (`18A8:0000 call 301A; retf`, `18A8:0004 call 301A; retf`, where
  301A is a `ret`) followed by zeros. The driver file is read over it, so ARMOUR runs
  without sound if no driver loads [V].
- The game code right after the hole, `18A8:3020` = `1BAA:0000`, is the per-frame sound
  tick (below).
- At run time with SOUND.CFG = 2 the headless runner loaded `blaster.enc` there and ran
  the driver's IRQ probe handler at `18A8:0904`, issuing DSP commands F2h then D1h [V].

**Correction to `docs/formats/SEGMENTS.md`:** segment 2816 is not the sound driver. It is
the serial link module (8250 UART: `[24]` data, `[26]` interrupt enable, `[2A]` line
control, set to 83h to load the divisor, `[2C]` modem control, `[2E]` line status; COM
settings chosen by CX at `2816:005A`; data in segment 35C6). `2816:008E` appends AL to the
transmit ring buffer at 35C6:00A6..0109, and only when `[372C]` (link active) is set; the
bytes are link protocol messages (`2B` handshake, `13`, `2D` ...), not sound numbers.
`2816:0012` is a no-op called at exit [V]. Segment 18A8 is the sound driver, not "Sound
Blaster DMA": it does the DMA only because BLASTER.ENC is loaded into it.

## SOUND.CFG and driver selection

`SOUND.CFG` is one byte written by `SOUND.EXE`. `1000:1557` reads it and jumps through the
table at `1000:158A` [V]:

| value | SOUND.EXE menu | driver(s) tried | needs EMS |
|---|---|---|---|
| 0 | 1. Adlib Compatible | `adlib.enc` | no |
| 1 | (not in the menu) | `gold.enc` (AdLib Gold; not in the archive, so it fails) | yes |
| 2 | 2. Sound Blaster | `blaster.enc` | yes |
| 3 | 3. ProAudio Spectrum | `proaudio.enc` | yes |
| 4 | 4. Roland LAPC1 | `roland.enc` | no |
| 5 | 5. Auto-Detect (default) | proaudio, gold, blaster, roland, adlib, first that loads and finds its card | per driver |
| 6 | 6. No Sound | none | - |
| no file | | as 5 | |

No release at hand has `gold.enc`: not the DOSBox and the internet installs, the three
install disks, nor the PC World (March 1994) release; a web search finds no mention of
AdLib Gold support either. The driver was planned (ARMOUR and SOUND.EXE name it, and
auto-detect tries it second) but apparently never shipped. (Disk 3 holds two deleted
directory entries, `?TGOLD.CFG` and `?TGOLD.COM`, dated 1990 and 1992, not a driver.)

With a fixed choice (0..4) a failure turns sound off; for the EMS cards the game also
prints `64k of EMS 3.0 needed for that audio card!` (`DS:1A26`) and waits. [V]

The digital drivers (`1000:1602`) first allocate 4 EMS pages (int 67h AH=43h, BX=4,
handle in `[010E]`) and map them; then the driver is loaded and initialised, and
`samples.enc` is loaded at offset 0 of the EMS page frame (segment `[0B7E]`, kept in
`[010C]`). AdLib and Roland go straight to `1000:16A2` [V].

## Driver header (common layout) [V]

| offset | content |
|---|---|
| 00 | entry 0, **tick**: `call tick; retf`. The tick starts with `jcxz` and returns at once when CX != 0. |
| 04 | entry 1, **init / shutdown**: `call init; retf` |
| 08 | u8 music request (song number; 0 = none) |
| 09 | u8 song playing |
| 0A | u8 effect request (1..10) |
| 0B | u8 effect stop request (effect number, FFh = all) |
| 0C, 0D | u8 tempo (ticks per step) and its countdown |
| 0E | u16 port: 388h (AdLib, PAS FM), 228h after init (Blaster's FM port; file has 388h), 330h (Roland MPU-401) |
| 10 | far pointer to the engine block (DS:B000), set by init |
| 12 | segment of the game's DS (the same far pointer's segment) |
| 1A.. | text: `Type : <card>`, `File : Armour Geddon$Date : <date>$Music/FX by Sound Images (c) 1992` |

Dates: ADLIB 18.11.92, BLASTER 27.10.92, PROAUDIO 27.10.92, ROLAND 24.10.92. The
type strings are "AdLib", "Soundblaster", "ProAudio Spectrum", "Roland LAPC-1".

Driver-specific variables: BLASTER 0076 = sample segment (init AX), 007B = SB Pro mixer
found, 007C = busy, 007F/0083 = the two EMS callbacks; PROAUDIO 007B = sample segment,
0080 = busy, 0083/0087 = callbacks; ADLIB 0072 = busy; ROLAND 007B = init AX, 0078 = busy.

## Game interface [V]

| what | game code | registers / memory |
|---|---|---|
| load + init | `1000:16A2` | file read to 18A8:0000; DS:1A00 (far pointers 1BAA:0035 = map the 4 EMS pages, 1BAA:0084 = restore the EMS mapping) copied to DS:AFF8; `call 18A8:0004` with AX = `[010C]` (EMS page frame), SI = AFF8. The driver takes SI+8 = DS:B000 as the engine block. Returns AL != 0 when the card answered. Then `[1A0E]` = 1 (sound on) and the music request word 18A8:0008 = 0. |
| tick | `1BAA:0000` (= 18A8:3020), called by `1000:3C8D` in the per-frame timer event (`docs/formats/VIDEO_DRIVER.md`, raster split) | if `[1A0E]`: `call 18A8:0000` with AX = `[3D5A]` (player vehicle index, FFFFh in the menus), BX = `[3D4A]` (player vehicle record), CX = `[1A08]` (1 while the game rewrites the engine block, so the driver skips that tick) |
| effect | `1000:16F0` | 18A8:000A = AL |
| effect stop | `1000:16FE` | 18A8:000B = AL (no callers found) |
| music | `1000:168D` | 18A8:0008 = AL, 0009 = 0 (no callers found) |
| shutdown | `1000:1679` (from the exit paths 1000:0048, 00F4) | `call 18A8:0004` with SI = 0: all notes off and the chip reset; BLASTER / PROAUDIO also stop the DMA and restore their IRQ vector and PIC mask |
| engine list | `1000:8B1A` inserts, `1000:A53B` clears, `1BAA:0018` copies | see below |

The tick runs the drivers' MPU/OPL/DSP work at the display frame rate; there is no other
interrupt besides the digital cards' end-of-DMA IRQ.

### Engine block (DS:B000) [V]

Five records of 6 bytes: u16 distance (FFFFh = empty), far pointer to an object record
(offset, segment = DS). The game builds a sorted list of the five nearest sound-emitting
objects at DS:B01E (`1000:8B1A`, distance from `[22E8]`, object from `[22FC]`) and copies it
to DS:B000 with `[1A08]` = 1 (`1BAA:0018`). When no music plays, the drivers read the list
each tick and give each object one of 5 synthesizer channels (and, on the digital cards,
the sample voice). The object's first word is its type; the drivers have one handler
table for a new object (BLASTER 1182h) and one per tick (BLASTER 13A3h), 51 types (0..32h).

The type is the game's object type, the same index as ARMOUR's handler table DS:B1B4
(the item records give the vehicles' and weapons' numbers). Sound column: BLASTER's
new-object handler / per-tick handler (161Bh is the shared per-tick routine):

| type | object | sound | mark |
|---|---|---|---|
| 0 | heavy tank (`tankb2`) | 11E8 / 140A: engine sample 3 | [V] run, item DS:6CB8 |
| 1 | light tank (`ltank2`) | 1208 / 1456: sample 4 | [V] item DS:6D06 |
| 2 | hovercraft HOVA (`hover1f`) | 1216 / 148E: sample 8 | [V] item DS:6D54 |
| 3 | bomber (`bombskid`) | 1228 / 14A7: sample 7, pitch from the speed +2A | [V] item DS:6DA2 |
| 4 | fighter (`fight2d`) | 1236 / 151A: sample 6 | [V] run, item DS:6DF0 |
| 5 | helicopter (`helo1e`) | 1244 / 1584: sample 2 | [V] run, item DS:6E3E |
| 6 | a vehicle being teleported between telepods (1000:F4FD, 23AA:D09C) | 128B: default FM tone | [C] |
| 7, 21h, 2Dh | inert (handler RET) | 128B / 127D | [C] |
| 8, 9, 0Ah, 0Bh, 0Ch, 0Dh | wreck states (MAP.md, "Wrecks"; 9 and 0Ah set by 23AA:151C/1527) | 128B | [C] |
| 0Eh, 0Fh | enemy helicopter: 0Fh launched by `lnch_chp` (23AA:C0A2), 0Eh a second state | 1252: rotor (FM instrument 0) | [V] 0Eh in a run |
| 10h, 16h | enemy light tank launched by `lnch_tnk` (23AA:BD8F); 16h shares its handler | 12A5 / 15EE: FM engine (instrument 2) | [C], [I] 16h |
| 11h, 17h | a state of a gun emplacement's turret (list DS:FCE8); 17h shares its handler | 12A5 / 15EE | [C], [I] 17h |
| 12h, 13h, 14h | `saucer2` launched by bld1a 124/125 (23AA:BBFC) and its states | 12B9: FM instrument 0Eh with a pitch sweep | [C] |
| 15h | a shot fired by an enemy unit (model from the firer's +8Ch, 23AA:B20A) | 128B | [C] |
| 18h, 19h, 1Ah | `alfly2` launched by `lnch_pln` (19h, 23AA:C2AF) and its states (also the turrets') | 12DC: FM instrument 4 | [C] |
| 1Bh | shares its handler with 0Ah; no writer found | 128B | [I] |
| 1Ch, 1Dh | gun turret (`gunet1`) raised by a gun emplacement: 1Ch for kinds 06..08 (23AA:B89F), 1Dh for kind 09 (B974) | 12B9 | [C] |
| 1Eh | laser shot | 12FB: FM instrument 0Bh, note 24h | [V] item DS:6E88 |
| 1Fh | rocket (`miss1b`) | 1284 | [V] item |
| 20h | vehicle destroyed in the lift ("DESTROYED IN LIFT", 23AA:147F) | 127D | [C] |
| 22h, 23h, 24h, 25h | bomb, retarded bomb, shells, missile (`bomb1`, `retb1`, `shell`, `msmart1`) | 128B | [V] items |
| 26h | a projectile that has reached the ground (23AA:2184, starts smoke) | 128B | [C] |
| 27h | drop tank (`fuel1`) | 128B | [V] item |
| 28h | neutron bomb (`nbomb1`) | 1276: FM tone at 3D0h | [V] item |
| 29h, 2Ah, 2Bh | explosion debris (`rock01..08`, `las01..05`, `bomb01..10`) | 1312 / 160E: only the nearest sounds | [C] |
| 2Ch | a projectile counting down after impact (23AA:209D, 32h ticks) | 128B | [C] |
| 2Eh, 2Fh | telepod fired (`mytele`, 1000:F2D4), telepod landed (1000:F5A3) | 128B, 12B9 | [V] |
| 30h | fuel pod (`fuelpod`) | 128B | [V] item |
| 31h | something come to rest at y = FD80h (23AA:2E12; handler RET) | 12B9 | [C] |
| 32h | flare (`flare`, 23AA:3AC6) | 128B | [C] |

Type 33h, the exploding neutron bomb (PROGRAMS.md, "How a game ends"), is outside the
drivers' tables.

### Effects (18A8:000A) [V] for the scripts, [I] for the names

The game requests only effects 4..9, through the stubs at `1000:3541..3570`:

| effect | stub(s) | callers | script (BLASTER / PROAUDIO; ADLIB the same) |
|---|---|---|---|
| 1, 2, 3 | - | - | FM instrument 5/7, one note (ADLIB: all three = instrument 7) |
| 4 | 3556 | 3579, 9538, A820, A82C, C88B, C919, C9C4, CAE6, CB5C, E283 | instrument 8, note 3Eh, short: a click or bump: a collision too slow to destroy the vehicle (23AA:125B, 31E5 via E283; above 320h it is "DESTROYED IN VEHICULAR COLLISION"), a weapon slot chosen (CAE6), a cockpit toggle switched off (C9C4; on plays effect 5), the aircraft toggle +10Ch (C919), the counter +FCh stepped (C88B, probably flares [I]), selector steps (A820/A82C) and 3579, 9538, CB5C [I] |
| 5 | 3541, 3547, 3560, 3565 | 2B51; 22A2, 284D, 3170, 3359 (menu, HQ, equipment screens), A897, B9EB, ... B2BF | instrument 9, note 1Fh: the interface click [I] |
| 6 | 356A | 9BCE | instrument 12, note 41h, held: the missile lock cursor moving towards its target ([AFE6]/[AFE8]) [C] |
| 7 | 356F | 9BC8 | instrument 8, note 49h: missile lock achieved ([AFF0] = 9) [C] |
| 8 | 355B | E277 | instrument 13, note 30h repeated 7 times: the cockpit warning line changing to DAMAGE CRITICAL, UNDER ATTACK or MISSILE LOCK (23AA:49D5; DS:AF4F/AF5F/AF6F) [C] |
| 9 | 354C, 3551 | D847, CE10 | instrument 15 with a pitch sweep (opcode 8Ah): an aircraft touching down (D847 the fixed-wing landing; CE10 presumably the helicopter's) [C/I] |
| 10 | - | - | instrument 23, note 0Ch, loops until stopped |

All effects are FM (or MIDI on the Roland), also on the Sound Blaster: no effect script
plays a sample.

### Music [V]

Every driver has a song table with two entries: 0 = none and 1 = one song (header: tempo
8, 8 channels): **the intro's music**. FILM loads the same driver files (from ARMOUR's
archive) and starts song 1 for the intro (docs/formats/FILM.md). Requests above 1 stop all
sound. ARMOUR itself never writes a music request (the only writer, `1000:168D`, has no
callers in the discovered code or in a raw scan of near calls, and no pointer table holds
its address), so the game plays no music; in ARMOUR the song is reachable only through
script opcode 88h (start song N), which no effect uses.
The music data is inside each driver, in that driver's format; there are no separate music
files.

The song was played in the port by writing the request as 1000:168D would (the
`ag_headless` script key `P1`, on the main menu) and recorded with `AG_WAV` on the
ADLIB, BLASTER (FM) and ROLAND (CM-32L) drivers: all three play it, a piece of about
88 s that then loops, identified by ear as the intro's music. The PROAUDIO driver needs a Pro Audio Spectrum, which the port
does not emulate. [O]

## Sequencer byte code [V]

Each synthesizer channel has a record (ADLIB 2Bh bytes from 0DFBh, BLASTER/PROAUDIO 2Ch
bytes from 1640h, nine channels; the last 4 take effects, the first 5 the engine sounds).
A song header is: u8 tempo, u8 channel count, then per channel a pointer to a list of
pattern pointers (0 ends the list and loops it). A pattern / effect script is a byte stream:

| byte | meaning |
|---|---|
| 00..7F | note (plays for the current duration) |
| 80 | end of pattern: continue with the next pattern of the channel's list |
| 81 | rest (note off for one duration) |
| 82 | hold (extend the previous note) |
| 83 | stop all channels |
| 84 n | transpose |
| 85 | end of this channel |
| 86 n | volume |
| 87 | ADLIB: jump (u16 address); BLASTER/PROAUDIO: **play sample**: u8 sample number, u8 rate (SB time constant / PAS timer value) |
| 88 | ADLIB: pitch sweep (two u16); BLASTER/PROAUDIO: u8 n = request song n, then end the channel |
| 89 w | BLASTER/PROAUDIO: jump |
| 8A w w | BLASTER/PROAUDIO: pitch sweep |
| A0..DF | instrument 0..63 (ADLIB: 16-byte OPL2 voices at 1221h; BLASTER at 0B4Ch) |
| E0..FF | duration 1..32 ticks |

## Cards and hardware

| driver | card | hardware it touches [V] |
|---|---|---|
| ADLIB.ENC (7026 bytes) | AdLib / OPL2 | OPL2 at 388h/389h. Detection: OPL timer test (reg 4 = 60h, 80h; reg 2 = FFh; reg 4 = 21h; status & E0h = C0h). Write delays by polling PIT channel 2 (ports 42h, 43h, 61h). |
| BLASTER.ENC (7994 bytes) | Sound Blaster (SB Pro mixer used if found) | Base fixed at 220h: FM at 228h/229h (OPL timer test), DSP reset 226h, read 22Ah, write 22Ch, status 22Eh, mixer 224h/225h. IRQ probe: DSP F2h on IRQ 7, 5, 2, 3 (vectors hooked with int 21h 35h/25h, PIC 21h unmasked). SB Pro check: mixer register 2 written and read back; if found sets registers 26h, 04h, 22h, 02h, 06h. Speaker on (D1h). Samples: DMA channel 1 (8237 ports 0Ah mask, 0Ch flip-flop, 0Bh mode 49h, 02h address, 83h page, 03h count), DSP 40h time constant, 14h 8-bit single-cycle output of length - 1; looping by restarting at the IRQ. |
| PROAUDIO.ENC (8280 bytes) | Pro Audio Spectrum | Base fixed at 388h: FM at 388h and 38Ah (dual OPL), B89h interrupt status, B8Ah audio filter, B8Bh interrupt control, F8Ah cross channel, 1388h sample rate timer, 1389h sample count, 138Bh timer control. IRQ probe 7, 6, 5, 3. Samples on DMA channel 1 like the Blaster; the rate is a timer divisor (1193180 / value). |
| ROLAND.ENC (9359 bytes) | Roland LAPC-1 / MT-32 (MPU-401) | MPU-401 at 330h (data) / 331h (status/command): reset FFh (waits for the FEh acknowledge), UART mode 3Fh, then sends the setup messages listed at 1498h. Eight MIDI channels (records of 28h bytes from 0543h). No samples. |

The SB and PAS drivers call the EMS callbacks at the start and end of every tick (the
samples are in EMS).

## Engine sounds and samples (BLASTER / PROAUDIO) [V] for the code, [I] for the names

When an object of type 0..5 comes near (the vehicle types; its word 10h bit 7 = engine
running, word BEh / 2Ah = speed, see `docs/GAMEPLAY.md`), the driver starts a looping
sample whose rate follows the speed, or sample 1 (silence) when the engine is off. Objects
of types 41..43 start sample 9 once, at a random rate (explosions or impacts [I]).

| sample | used by (type) | rate in BLASTER (time constant tc, rate = 1000000 / (256 - tc)) | PROAUDIO (timer divisor) |
|---|---|---|---|
| 0 | - | - | - |
| 1 | engine off (types 0..5) | keeps the last rate | |
| 2 | type 5 | tc = (1A4h + 2 * speed) / 4: 6623 Hz at rest | (F0h - speed): 4972 Hz at rest |
| 3 | type 0 | tc = (1BCh + abs(speed) / 2) / 4: 6897 Hz | |
| 4 | type 1 | tc = (1F8h + abs(speed)) / 4: 7692 Hz | |
| 5 | not used by either driver | | |
| 6 | type 4 | tc = (min(speed, 17C0h) / 16 + 10h) / 4 | |
| 7 | type 3 (aircraft, uses word 2Ah) | tc from word 2Ah | |
| 8 | type 2 | tc = (180h + speed / 2) / 4: 6250 Hz | |
| 9 | types 41..43 (start) | tc random 46h..85h: 5376..8130 Hz | |
| 10 | - | - | |

The PAS driver sets the rate of the same events with different formulas (e.g. sample 2 at
rest plays at 4972 Hz there, 6623 Hz on the Blaster), so the two cards do not sound alike.

## SAMPLES.ENC [V]

56714 bytes after LZSS. No signature. The drivers address sample n at byte 8 * n (BLASTER
`07C7`, PROAUDIO `06DF`).

```
header: 11 entries of 8 bytes (the first data offset, 58h, / 8)
  +0 u16 offset of the data (from the start of the file)
  +2 u16 length in bytes
  +4 u16 loop start (absolute offset; 0 = none)
  +6 u16 loop length (0 = play once)
data:   8-bit unsigned mono PCM, 80h = silence
```

The driver plays `length` bytes from `offset`, then, if the loop length is not 0, repeats
`loop length` bytes from `loop start` until it is stopped.

| # | offset | length | loop | seconds at the BLASTER rate at rest |
|---|---|---|---|---|
| 0 | 0058 | 8 | - | silence |
| 1 | 0058 | 8 | - | silence (same data as 0) |
| 2 | 0060 | 10278 | 0062, 10276 | 1.55 at 6623 Hz |
| 3 | 4132 | 5512 | whole | 0.80 at 6897 Hz |
| 4 | 2886 | 6316 | whole | 0.82 at 7692 Hz |
| 5 | 56BA | 11646 | whole | unused |
| 6, 7, 8 | 8438 | 18694 | whole | 2.99 at 6250 Hz (one sample, three engines) |
| 9 | CD3E | 4168 | - | 0.65 at about 6450 Hz |
| 10 | DD86 | 4 | - | 4 bytes of 80h |

The data ends exactly at the end of the file (DD8Ah). The rates are not in the file;
`tools/samples.py` writes WAV files at the rates above (6500 Hz where none applies), with a
`smpl` loop chunk, and lists aliases once.

## Open questions

- None at the moment.
