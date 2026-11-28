# ARMOUR: segment map

Run-time segments: the image loaded at 0800 (PSP at 07F0), as the recompiler and
the headless runner use them. Ghidra numbering = run-time + 0x800 (main code 1000,
data 3E15). Found from the 932 relocations (which segment values the image uses
and from where) and from the code the recompiler discovered (blocks per segment).

The image is 0x4E14 paragraphs (0800..5614); at start the game shrinks its memory
block to 0x3E24 paragraphs from the PSP (07F0..4614), so everything from 4614 on
is free memory, and the first block it allocates (the video driver) lands at 4615.

| segment | Ghidra | code blocks | role |
|---|---|---|---|
| 0800 | 1000 | 7139 | Main code: start (0800:1328), screens (each starts with `mov ss,cs:[12FC]; mov sp,194E`: 1339 start, 2021 main menu, 25E3/263A HQ, 2853 equipment, 941D vehicle, ...), input (keyboard ISR 01FF, mouse 11FE), the 2D and 3D rasterizers (65B1, 73C9, 7AE2, 833A, 86E1), resource loading (0C6A..0FE9, pictures 2006). Variables in the code segment: 12FC (DS), 1306/1308 (pages), 130C (video driver id), 1316.. (picture buffers). Also reached as 07F0:0100+ (the same bytes through the PSP segment). |
| 17AE, 17B5 | 1FAE, 1FB5 | 6 | the critical-error handler: 17AE:0046, called once from the start code (0800:1347), points int 24h at 17AE:0010, which drops DOS's frame and returns to the interrupted program with CF set (through 17AE:0058, an int 21h AH=19h to put DOS back in a stable state), so a disk error fails the DOS call instead of asking "Abort, Retry, Fail?". 17AE:0000 (a far call to 1BAA:C5E0) and 17AE:0006 (BX = 3E14h) have no callers. 17B5 (17AE:0070..) is data: the file names 2X2.ENC, 2X2.25Z, SAVBLOX.ENC, SAVBLOX.25Z. [C] |
| 17DF | 1FDF | 163 | file layer: the SHADOW archive's virtual open (17DF:04D9), reads, the DOS calls of the loader; called far from 0800 and 1BAA |
| 186C | 206C | - | data, referenced once from the start code |
| 18A8 | 20A8 | 1 (+ overlays) | the sound driver: a 3020h-byte stub in the image that the driver chosen by SOUND.CFG (ADLIB, BLASTER, PROAUDIO, ROLAND.ENC) is read over; 18A8:0004 init (SI=0 shuts down), 18A8:0000 the per-frame tick (docs/formats/SOUND.md). Recompiled as one overlay per driver, picked by its first 8 bytes |
| 1BAA | 23AA | 3716 | Second code segment: loading at start (0CFD, the object loader 0813, the packed-file loader 6A33, LZSS 7EEC), the world simulation and 3D object handling (visibility 60C3, point objects 5E36, posts 5E74), vehicles (boarding 5425..55D7, cockpit art 0D8E), the EDEN check (8050). |
| 2816 | 3016 | 133 | the serial link of the two-player "start multi" game ([372C] negative while linked, shown as MULTIPLE on the MISC screen, 0800:2388): an 8250 UART driver, COM port chosen at 2816:005A; 2816:008E queues the message byte AL for sending while the link is active ([372C]) |
| 2860 | 3060 | 16 | more of the serial link code, addressed 4Ah paragraphs further in (2860:06ED = 2816:0B8D) |
| 28E6, 2A45, 2AEC, 2AF3, 2C2C, 3018 | 30E6..3818 | - | data tables used by the 1BAA code |
| 3465 | 3C65 | 51 | palettes: the VGA palette (3465:0662), the 3D shading source (07CA), grey variants (0A0F), and the fade code (0962..0DE7) that builds the 8.8 copies (0D6D) |
| 3544 | 3D44 | - | the 3D object name table (`aagun1` ... `dot`) |
| 3586, 35A5, 35C6 | 3D86.. | - | data (35C6 is used by the serial link code at 2816) |
| 35D7 | 3DD7 | 1 | data, with one routine at 35D7:0320 |
| 3615 | 3E15 | - | DS, the main data segment (64 KB up to 4614): game state, the EMS cache table (0A1C), the stack (DS:194E down), the key table (0B9D), mode flags (196E), the EGA colour tables (5D30..6122), vehicles (3D4A), etc. |
| 3FEE, 4674 | 47EE, 4E74 | - | referenced only from the start code's memory setup |
| 4615 | 4E15 | (4773: 105) | the video driver (256.ENC or EGA.ENC), the first block allocated; its code runs at 4773:0000.. (the same memory) |

The header's SS:SP (4614:0000) is replaced at once by the game's own stack.
Blocks allocated after the driver (see `src/game/alloc_plan.c`) hold the 3D objects
(segments in DS:5A12 / DS:5852+8n), the unpacked pictures and the EGA screen buffer.
