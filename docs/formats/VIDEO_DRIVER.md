# Video drivers: 256.ENC (VGA) and EGA.ENC

The two video drivers are archive members of `ARMOUR` (LZSS packed, see `docs/RESOURCES.md`).
Each is a raw block of 8086 code with no header, loaded at offset 0 of a memory block and
called far. The game's own messages call them the "Overlay" (`Overlay out of date!`,
`Error loading Overlay!`).

Addresses: game code is given in Ghidra numbering (`1000:xxxx` = run-time `0800:xxxx`,
DS = run-time 3615 / Ghidra 3E15). Driver offsets are offsets into the decompressed file
(`build/data/armour/256.enc`, `ega.enc`), which equal the run-time offsets in the driver
segment (4615 at run time, the first block the game allocates).

Status marks: **[V]** verified (read in the code, or seen at run time), **[I]** inferred
(from the code's shape and the callers, not traced through).

## Loading and the call table

`1000:14B7` [V]:

1. allocates 10000 bytes (`1000:02CC` takes a byte count) -> segment in `DS:19A8` (and the
   far pointer `DS:19A6` = seg:0000);
2. loads `256.enc` or `ega.enc` (name pointer from `DS:19AA + 2 * CS:[130C]`, i.e. the video
   driver id: 0 = VGA, 1 = EGA) through the archive loader `23AA:6A33`;
3. far-calls offset 0 of the driver (init, below);
4. checks that the driver returned CX = 4Ch (38 slots), else prints `Overlay out of date!`;
5. copies the 38 offsets from driver DS:SI into the far-pointer table at **CS:047C** of the
   game code (slot n at CS:047C + 4n, segment = the driver's segment).

Before the copy every slot points to `0800:0476` (`mov ds,cs:[12FC]; ret`).

### Init (offset 0000) [V]

| reg in | value the game passes | VGA keeps it at | EGA keeps it at |
|---|---|---|---|
| AX | `049C`, DS offset of the 8x8 font (8 bytes per character) | CS:001C | CS:002E |
| BX | `0E2E`, DS offset of the EGA buffer row table (40 bytes per row) | CS:001E | CS:0030 |
| CX | `0C9E`, DS offset of the screen row table (word per row) | CS:0020 | CS:0032 |
| DL | `[0B9B]` (command line digit 2) | - | CS:0C50 |
| DH | `[D067]` (command line digit 1) | - | CS:0C51 |

Out: SI = offset of the slot table (VGA `0022`, EGA `0034`), CX = `004C` (table size in
bytes), AX = `B800` (stored at CS:12FE by the game): the colour text-mode screen segment. The
game's string printer (1000:02EA/0301) writes to it directly when [0132] = 0, i.e. while
the screen is still in text mode. [V]

VGA init also builds a 256-byte bit-reverse table at CS:0071 (used with `xlat` to turn a
1-bit-per-pixel byte into two VGA map masks). EGA init sets the colour of slot 21h's marker
at CS:1366: 0Eh when DL != 0 (mode 2), else 0Bh.

## Display model

| | VGA (256.ENC) | EGA (EGA.ENC) |
|---|---|---|
| mode | 13h, then unchained ("mode X" style: sequencer 4 chain-4 off, CRTC 14h dword off, CRTC 17h byte mode) | 0Dh (320x200, 16 colours, 4 planes) |
| bytes per row | 80 (4 pixels per byte address, plane = x mod 4) | 40 (8 pixels per byte, 4 bit planes) |
| page 0 / page 1 | A000:0000 / A400:0000 | A000:0000 / A200:0000 |
| display start | 0000 / 4000h (CRTC 0Ch/0Dh, port from BIOS 40:63) | 0000 / 2000h (CRTC 0Ch only) |
| draw segment | CS:006E | CS:0080 |
| draw page number | CS:0070 | CS:0082 |
| palette | 256 DAC entries | 16 DAC entries (modes 1/3); none in mode 2 |

**Pages and flipping** [V]: the driver has a "draw page" (segment in CS:006E / CS:0080) and
shows a page by setting the CRTC start address. A frame ends with (game code at 218F..219D):
slot 0Ah (put the mouse pointer on the draw page), slot 05h (show the draw page), slot 0Ch
(wait for vertical retrace), slot 00h (switch drawing to the other page). The game keeps
the page number at CS:12FA and the draw segment at CS:1306; when `[195A]` is set it also
puts it in CS:1308 (the segment the polygon fillers write to) and DS:1958. In EGA 3D views
CS:1308 is a RAM buffer instead (4 planes of 40x200 bytes, 1F40h apart) that slot 0Eh copies
to the screen (see `docs/RENDERER.md`).

**Full-screen buffers** [V]: pictures kept in RAM (CS:1300 work buffer, CS:1316 picture
buffer) use the driver's own layout: VGA stores each row as 4 planes of 80 bytes one after
another (320 bytes per row, 200 rows); EGA stores 4 whole planes of 8000 bytes (40 bytes per
row) one after another.

**Palette** [V]: slot 0Dh. On VGA it writes 256 entries (6-bit) after waiting for retrace.
On EGA the first call programs the attribute controller to the identity map (int 10h
AX=1000h for registers 0..15), then writes DAC entries 0..15 from DS:SI. In mode 2 (DL=1 at
init) slot 0Dh does nothing and mode 2 colours go through the remap table at CS:0AF6
instead: mode 2 is for real EGA cards, modes 1 and 3 run the EGA art on VGA hardware.

**Raster split** [V]: the drivers do not split the screen (they only write CRTC 0Ch/0Dh, 14h,
17h and attribute register 11h). The split is in the game: `1000:F6A6` is a timer interrupt
handler that runs a list of events per frame. `23AA:8506` measures each event's line with
the retrace bit of `[D038]+6` (3DAh), and every event re-arms PIT channel 0 (mode 2) for
the next one. The table at DS:D03E has 2 events: line FCh -> `1000:F76B`, which runs the
sound tick (`1000:3C73` -> `23AA:0000`) and other per-frame work, and line 8Ah ->
`1000:F78D`. When `[D066]` is set, the two events load different 16-colour palettes
through `23AA:8749`: the 3D view's set (`[3E64]`, chosen per mission, copied to DS:3E66)
at the frame start and the panel's set DS:A295 at line 8Ah [V: a real-time screenshot of
the EGA cockpit shows the blue sky above line 8Ah and the panel's colours below]. The DAC writes happen only when `[D067]` = 1, i.e.
command line mode 1. Mode 3 is the same EGA art without the mid-frame palette change [I].

## Driver memory layout

256.ENC (file size 4978 bytes, the game allocates 10000):

| offset | content |
|---|---|
| 0000 | init (stores AX/BX/CX, builds the bit-reverse table, returns SI/CX/AX) |
| 001C, 001E, 0020 | init's AX, BX, CX (font, EGA row table, screen row table offsets in the game's DS) |
| 0022..006D | slot table: 38 words |
| 006E | u16 draw segment (A000/A400) |
| 0070 | u8 draw page (0/1) |
| 0071..0170 | bit-reverse table (built at init) |
| 0172 | table builder |
| 0498, 049A, 049C | text cursor of slot 01h: x (bytes), row offset (multiple of 280h = 8 rows), extra lines |
| 04A0, 04A1 | text colour, text mode (0Bh transparent, 0Ch opaque) |
| 07DC..0806 | slot 06h state: row size, the copied 1Ch-byte parameter block at 07E4 |
| 0807 | one converted row of chunky pixels (320 bytes) |
| 0947 | the same row in unchained plane order |
| 0A87 | slot 06h key colour |
| 0CEC, 0CF6 | mouse pointer records, one per page: +0 drawn flag, +1 map mask, +2 screen offset, +4 save buffer offset, +6 y, +8 x |
| 0D00 | segment of the pointer save buffers (allocated by slot 1Ah) |
| 0D02 | save buffer offsets |
| 0D08 | the driver's row offset table (200 words, row * 80), built by slot 1Ah |
| 0F5A, 0F5B | map mask / shift scratch |

EGA.ENC (5298 bytes): init stores at 002E/0030/0032 and 0C50/0C51; slot table 0034..007F;
draw segment 0080; page 0082; 16-colour palette cache 0083 (48 bytes); text cursor
0492/0494/0496; text colour 049A, text mode 049B; palette state 0620..0623; slot 06h
parameter block 0836; mode 2 colour remap table 0AF6; pointer records 0D4C/0D56, pointer
buffer segment 0D60; marker colour 1366.

## Slots

"Wrapper" is the game routine (segment 1000, Ghidra) that loads the registers and calls the
slot through CS:047C + 4n. Each slot has exactly one wrapper. Callers come from the
recompiler's discovered code plus a raw scan of near calls in segment 0800 (the raw scan can
find code the discovery missed; first few listed). "row" means a screen row number that the
wrapper turns into an offset through the row table DS:0C9E (or DS:0E2E for the EGA buffer).

| slot | VGA | EGA | wrapper | callers | in | purpose |
|---|---|---|---|---|---|---|
| 00 | 063C | 0705 | 0784 | 25 (12A9, 1EBB, 219D, 21CB, ...) | - | **switch drawing to the other page**. Out AL = page, BX = draw segment. [V] |
| 01 | 04A2 | 049C | 07AA | 02F6 (the string printer at 02DC, string in DS:BP) | AL = character, DS:BP = string position | **print one character** of an 8x8 text stream. Codes: 0Ah new line, 0Bh transparent, 0Ch opaque (cell cleared first), 0Dh carriage return, 0Eh CR+LF, 10h c = colour, 11h r c = move to text row r, column c (8x8 cells). Others draw the glyph from the font (init AX). [V] |
| 02 | 0621 | 06EA | 07A3 | 07D3, 1EF2 | - | **reset to page 0**: draw page 0, display start 0. Out AL, BX as slot 00. [V] |
| 03 | 05F8 | 06B4 | 07F2 | 94F3, 9733, BC11, C830, C84D, E076 | - | **copy the draw page to the other page** through the latches (VGA: bit mask 0, 3E80h bytes; EGA: write mode 1, 1F40h bytes). [V] |
| 04 | 01CE | 0115 | 0815 | EE53, EE8F | AH = colour | **set the border (overscan) colour** (attribute register 11h). [V] |
| 05 | 05D3 | 069E | 080F | 20 (1E56, 2192, 21C0, ...) | - | **show the draw page** (CRTC start address). [V] |
| 06 | 0A88 | 08FA | 07F8 | 0CEF (picture loading) | AL = CS:[12F9] (key colour), DS:SI = 0800:0AF8 (1Ch-byte parameter block, below) | **convert a loaded SPGR image list** (8 bit planes, `docs/RESOURCES.md`) into the driver's format: VGA unchained 4-plane rows, EGA 4 planes through colour tables. With +0 set it builds a 1-bit mask where pixels equal the key colour. [V] |
| 07 | 065C | 0725 | 07BB | 223C | DS = CS:[1300] | **copy a full-screen buffer DS:0000 to the draw page**. [V] |
| 08 | 069F | 075F | 07B0 | 9440 | ES = CS:[1300] | **read the draw page into a full-screen buffer ES:0000** (read map select). [V] |
| 09 | 047E | 0479 | 07D5, 07E9 | 07D8, 07E0, 07EC (wrapper routines called from 21D7, 222E, 24E1, ...) | - | **clear the draw page**. [V] |
| 0A | 0EFA | 0FCE | 0764 | 19 (1E53, 218F, 21BD, ...) | AX = x, BX = y ([0B90], [0B92]); skipped when [3C04] = 1 or [0B84] = 0 | **draw the mouse pointer** on the draw page, saving what is under it (one record per page). [V] |
| 0B | 10BA | 112C | 0752 | 20 (12A6, 1E64, 21A0, ...) | skipped when [3C04] = 1 | **remove the mouse pointer** from the draw page. [V] |
| 0C | 01BE | 0105 | 074C | 27 (0975, 0995, 0F42, 1669, ...) | - | **wait for vertical retrace** (3DAh bit 3 low, then high). [V] |
| 0D | 05B7 | 0625 | 0735 | 1EAA, 202F, 24E7, 250E | DS:SI = palette (wrapper uses 3465:0662 when [196E] = 1) | **set the palette**: VGA 256 entries after retrace; EGA 16 entries, not in mode 2. [V] |
| 0E | 03DA | 03CB | 0705 (DS = CS:[1300]), 071D (DS = CS:[1316]), via 06E2 in EGA | 15 + 16 (2161, 35AE, 3731, 22C3, 41E5, ...) | SI = first row, DI = its screen offset, CX = rows, AX = x (pixels), DX = width (VGA words of 4 pixels, EGA bytes; 28h = full width takes a faster path) | **copy rows of a full-screen buffer to the draw page**. EGA 3D views use it to show the RAM buffer. [V] |
| 0F | 1202 (retf) | 1319 | 06E2 (EGA only, [130C] = 1) | 9 (3594, 36DE, 36ED, ...) | DS = CS:[1316], ES = CS:[1300], DI = row (DS:0E2E table), AX = x, DX = width in bytes, CX = rows | EGA: **copy a rectangle between two 4-plane buffers** (picture -> work buffer). VGA: no-op. [V] |
| 10 | 0B5A | 0B06 | 067E | 345C, 353A | AL = character (font DS:049C), DI = row [3B96], AX = column [3B98] (8-pixel cells, incremented), BL = background (0Fh = transparent), BH = foreground | **draw an 8x8 character**. [V] |
| 11 | 0BC2 | 0B95 | 06A5 | 455C, 4637, 464B | AL = character (font DS:07DC, 6 bytes per character), DI = row [3C5A], AX = column [3C54] (4-pixel cells), BL, BH as slot 10 | **draw a 4x6 character** (small font). [V] |
| 12 | 018D (retf) | 00B3 | 06DC | 0A01 | DS:SI = 16 RGB triplets | EGA: **set the 16-colour palette** if it differs from the cached copy. VGA: no-op. [V] |
| 13 | 0C0F | 0C52 | 06D0 | 03D1 | - | **detect the adapter**: VGA writes DAC entry 0 and reads the write index back (nonzero: VGA); EGA int 10h AH=12h BL=10h. Result in the flags. [V] |
| 14 | 0C28 | 0C5C | 06D6 | 03DF | - | **set the video mode** (VGA: 13h unchained, 64 KB cleared; EGA: 0Dh). [V] |
| 15 | 0C69 | 0C62 | 0678 | 3AAB | ES:SI = sprite data, CX = count, AH = colour | **recolour a sprite**: VGA sets every nonzero byte of CX blocks of 2 + 16 bytes to AH; EGA fills the 4 plane blocks of 20h bytes by the bits of AH. [I] |
| 16 | 0C81 | 0C9F | 0661 | 8 (2038, 264B, 2864, 2E35, ...) | DS = CS:[1316], SI = DI = 0 (wrapper removes the pointer first, slot 0Bh) | **copy the full-screen picture to the draw page**. [V] |
| 17 | 0CC0 | 0CD5 | 064A | 210E | ES = CS:[1308], DI = row 100, CX = 49 | **clear CX rows** at ES:DI (EGA: in the 4-plane RAM buffer format). [V] |
| 18 | 01FC | 0146 | 0624 (CX = 0), 0628 (CX = 1) | B941; 2170, 3AC1, 9C5D, ... | DX:SI = image (u16 H rows, u16 W in 8-pixel units, data), AX = x, DI = row offset (negative: BP rows clipped at the top), CX = 0 copy / 1 masked | **draw a sprite**: CX=1 clears the pixels of its 1-bit mask, then ORs the image in. Data, VGA: per row 4 planes x 2W bytes; a masked sprite has before each row a W-byte mask, so a row is 9W bytes. EGA: blocks of H x W bytes, the mask (masked sprites only) and then planes 0..3. [V] |
| 19 | 0CD6 | 0D0F | 060E | 267F, 26C6 | ES = CS:[1308], DI = row 16, AX = 104 rows | **clear AX rows** at ES:DI. [V] |
| 1A | 0E98 | 0F06 | 0608 | 0ADA | - | **pointer init**: allocates the pointer save buffers with int 21h AH=48h (VGA 3 x 120h bytes, EGA 10 x F0h) and builds the driver's row table. CF = failure. [V] |
| 1B | 0EDF | 0F4D | 05ED | 1EFB, 1F2E, 2969, ... | DS = CS:[1312], SI = CS:[0B1C + 2 * [01CA]] | **set the mouse pointer shape** (copied into the save buffer segment). [I] |
| 1C | 1149 | 119B | 05DF | 25 (2092, 26A0, 2734, ...) | - | **copy the draw page to the other page keeping the pointer right**: draws the pointer, copies (slot 03), removes it, copies the background record. [V] |
| 1D | 11A0 | 11F3 | 05C7 | 4D31, 52D8, 52E0 | AL = colour, BX = x, DI = row | **plot a pixel**. [V] |
| 1E | 11C4 | 1247 | 05D3 | E26E | AL = colour, BX = x, DI = row | **plot a pixel where the screen is 0** (behind other drawing). [V] |
| 1F | 1201 (retf) | 12B1 | 05C1 | 471B | DS:DI = table | EGA: **build the dither table**: 256 entries of 4 plane bytes, colour = high nibble * 16 + low nibble, the two 16-colour values in a AAAAh/5555h checkerboard (the table at DS:5D2A that the polygon filler uses). VGA: no-op. [V] |
| 20 | 1203 | 1355 | 059C | 96FE, BBE4, E02E | DI = [0E1C], CX = 9 | **clear CX rows** of the draw page at DI. [V] |
| 21 | 121E | 1367 | 05A9 | B8B4 | BL = x (VGA: x / 2 bytes), BH = row, CX = AX, DL = [3BE5] | **draw a cockpit status light** (4 x 2 pixels): colour 0Bh (EGA: CS:1366) if CL != 0 and (CX >= 0 or DL != 0), else 0. 1000:B882..B8BB draws seven of them from the vehicle fields +D2, +CE, +D4, +6E, +7A, +86, +D0 (field list CS:B8C0, positions CS:B8DC); a negative field flashes with [3BE5]. [V] |
| 22 | 124F | 13C6 | 058B | E14E, E165 | AX = x, DI = [0DF6], CX = 24 - BP rows | **clear the top of a cockpit bar** (4 pixels wide, CX rows): the fuel bar (1000:E13A, from [AF98]) and the shield bar (1000:E151, [AFB0] = vehicle +C1 x 2). The warning messages that go with them come from 1BAA:4968. [V] |
| 23 | 1282 | 140F | 0556 | B8BD | DS = CS:[131A], SI = strip by heading (vehicle +56h, table CS:0C22), DI = [0E1A], AX = offset | **draw the compass strip**: 7 rows of 64 pixels. [V] |
| 24 | 12E4 | 144D | 0521 (SI = DS:B6EC, BX = [AFF6]), 054D (SI = DS:B6F2, BX = [AFF4]) | 9606, 965F, E2A7 | ES = CS:[1308], DI = row offset, AX = x, DS:SI = list {u16 rows, u16 bitmap, u16 row advance}, ended by a negative advance; skipped when [B044] = 6 | **draw a cockpit readout box** (32 x 11, 1-bit, colour 0Fh): wrapper 054D the speed (VEL) box from [AF9C] (set by 1BAA:1A5E), wrapper 0521 the selected weapon's name (1BAA:1ACB). [V] |
| 25 | 1332 | 1496 | 0514 | E2B6 | DI = [0DB0], CX = 46 rows, DS:SI = bitmap (8 bytes per row) | **draw radar static** (64 pixels wide, 1-bit, colour 0Fh on black) from random data at DS:98FC, called by 1BAA:4DAA when the radar is destroyed, has no picture, or flickers. [V] |

Notes:
- Slots 0Fh, 12h and 1Fh exist only for EGA (`retf` in VGA); slot 0Eh is also the EGA way to
  show the 3D view from the RAM buffer.
- The game calls the EGA-only slot 0Fh only when CS:130C = 1 (wrapper 06E2), and falls back
  to slot 0Eh otherwise.
- Slot 06h parameter block (CS:0AF8 in the game, filled at 1000:0AA5..0AD3 and
  0C7B..0D8A; the picture descriptors are listed at [0324], +0 the EGA file name, +2 the
  VGA one): [V]

  | offset | size | meaning |
  |---|---|---|
  | +0 | u8 | 1 = make a 1-bit mask from the key colour CS:[12F9] |
  | +1 | u8 | 1 = write each image's header and offset record (record pointer at +10h) |
  | +2 | u16 | source plane count (4; 8 for VGA pictures) |
  | +4 | far | source: CS:[1300]:0 |
  | +8 | far | destination |
  | +0Ch | far | colour table 3E15:0 (passed but not used) |
  | +10h | far | offset records (CS:0C5C, 0B1C, 0B18, 0C46, 0C22, 0BFC by picture) |
  | +14h | far | EGA mode 2 dither table (picture descriptor +6) |
  | +18h | far | EGA mode 3 table (picture descriptor +8) |

- In mode 2 (EGA card) the EGA driver maps colours through CS:0AF6 in slots 10h, 11h, 15h,
  1Dh, 1Eh. The EGA slot 06h also reads `[C51]` (DH = `[D067]`): with DL = 0 and DH = 0
  (mode 3) it applies one more colour table from the parameter block (+18h). [I]

## Command line modes and the EGA driver

| digit | flags | driver | DL / DH at init | meaning (from the driver code) |
|---|---|---|---|---|
| 0 | `[196E]=1` | 256.ENC | - | VGA 256 colours |
| 1 | `[D067]=1`, `[D068]=1` | EGA.ENC | 0 / 1 | 16-colour art on VGA hardware, DAC palettes, palette split per frame |
| 2 | `[0B9B]=1` | EGA.ENC | 1 / 0 | real EGA: no DAC writes, colours remapped through CS:0AF6, marker colour 0Eh |
| 3 | `[D067]=0`, `[D068]=1` | EGA.ENC | 0 / 0 | 16-colour art on VGA hardware without the palette split, extra colour table in slot 06h |

Mode 1 / 3 / 2 meanings are inferred from what the flags switch [I].

## Open questions

- None at the moment.
