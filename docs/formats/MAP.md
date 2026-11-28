# World map (ARM_MAP.ENC)

`ARM_MAP.ENC` (17,952 bytes decompressed, `build/data/armour/`) describes the single
world the missions are played in: a flat 20 x 20 grid of cells with the power network,
the static scenery (mountains, buildings), the ground surfaces (roads, rivers, lakes,
runways) and the targets (buildings, guns, launchers, transformers ...). There is no
height field: the ground is the plane y = 0 and hills are objects (`MOUNTn`, `HATMNTn`,
`SLANTxx`).

Code addresses are Ghidra's (segment 1000 = run-time 0800, 23AA = run-time 1BAA,
DS = run-time 3615). `tools/mapview.py` parses and renders the format. Marks: **[V]**
verified (code read and checked against the file or a memory dump), **[C]** read in
the code only, **[I]** inferred from the data.

## Loading

1000:1FAC loads the file into the scratch segment `CS:[1300]` (the EGA frame buffer
segment, still free at that point), then 1000:1FC4.. parse it into DS tables: [V]

| routine | does |
|---|---|
| 1000:EBBF | header: network nodes and links, the per-cell network lists; relocates the cell table |
| 1000:F856 | targets (types 100..199) -> per-cell lists, index DS:D40E |
| 1000:E2E6 | statics (types 0..99) -> per-cell lists, index DS:B7D0 |
| 1000:ECDD | links each network node to the target standing on it |
| 1000:4746 | mission-dependent runway models (types 44..46) |
| 1000:47B5 | applies the template table to the static and surface indexes |
| 23AA:91B7 | ground surfaces (types 200..) -> per-cell lists, index DS:D06E |

## Byte order and units

Every word is **big-endian** (the parsers swap with `xchg ah, al`) - the Amiga layout
was kept. [V]

**North is +z, east is +x** (so `tools/mapview.py`, +x right and +z up, has north up,
as the intelligence screen's map does: its "up" button adds 8000h to the view's z at
DS:3AA6, "right" adds 6000h to its x at DS:3AA2). A vehicle's heading word +56h is 0 for
north and grows anticlockwise seen from above, 200h = west, 800h per turn: the heavy
tank starts on the base facing west (200h; the compass strip reads W) and drives towards
-x; turned to 38h (the compass reads N) it moved by (-89F1h, +313B9h), 9.9 degrees west
of north as 38h gives. [V]

Positions are 32-bit, horizontal only (x, z). A cell is 0x80000 units (19 bits), the
world 20 x 0x80000 = 0xA00000 units square. The cell of a point is
`(x >> 19) * 20 + (z >> 19)` (1000:ED0E, 23AA:4BC0) [V]. The ground surface models
suggest about 2^17 units per km (W2K30M, "2 km", is 262,400 units long), which makes a
cell about 4 km and the world about 80 km square. [I]

## Layout

```
0000  u16 N                                     55
0002  s16 rel[N]                                link target of node i is node i + rel[i]
0070  N * { s32 x, s32 z }                      network nodes (copied to DS:BED8)
0228  N * { u16 from*8, u16 to*8 }              network links (copied to DS:C0A0)
0304  400 cell network lists (variable)         per cell: nodes, links to draw there
16E8  400 * { u16 0, u16 offset }               cell record table
1D28  400 * { u16 static_src, u16 surface_src } template table
2368  object records (variable) .. 4620 (end of file)
```

The offsets in the left column are those of the shipped file; they follow from N and
the variable-length cell network lists.

### Power network

The nodes are the positions of the transformers: 32 `transf1` (target type 138), 22
`transf1b` (137) and one `bld1a` (124, apparently the power station) stand exactly on
the 55 node positions. Link i joins node i and node `i + rel[i]` (link words are byte
offsets: `from = 8 * i`, `to = 8 * (i + rel[i])`; node 0 links to itself). [V]

The links are the power cables. 23AA:4BAE draws, for the cell the player's vehicle is
in (`[vehicle+16]`), the nodes of that cell's network list (transformed at ground level
into DS:4DC0) and its links as 3D lines (1000:827A), in the colour of DS:C7D8 + link*2.
That colour is DS:BED6 (0xED, yellow) or 0 when the transformer at the link's node is
destroyed (1000:EB95: its energy word +1A reaches 0x2774). [C]

**Cell network lists** (DS:C194 = per-cell pointer into segment `CS:[E886]`, FFFF for
none): an empty cell is `FFFF FFFF`; otherwise a list of node offsets (`node * 8`)
ended by FFFF, then a list of link offsets (`link * 4`) ended by FFFF. 244 cells have
one; a cell's list holds the cables near enough to be seen from it. [V]

### Cell record table and templates

The record table has one 4-byte entry per cell, in cell order (`cell = x * 20 + z`):
the first word is 0 in every entry and never read (the relocation 1000:ECC9, the
parsers E34C, F8A3, 23AA:9206 read only the second word, 47B5 starts at the template
table, and a scan for the table pointer C18Ah finds no other reader): most likely the high
word of the Amiga's big-endian u32 offset [C; the u32 reading I]. The second word is the
offset of the cell's records from the start of the record area (0x2368). EBBF converts it
into a pointer in place (adds the area's address, keeping the byte order). [V]

The template table (read by 1000:47B5) gives, per cell, the cell whose **statics** and
the cell whose **ground surfaces** it shows: after the per-cell lists are built, the
two index tables are rewritten in place, in cell order, `B7D0[c] = B7D0[static_src[c]]`
and `D06E[c] = D06E[surface_src[c]]`. Because the rewrite is in place, a source cell
with a lower number has already been replaced. Many cells reuse the same template (cell
1 takes its statics from cell 265 and its surfaces from cell 207), which is why those
records hold cell-relative coordinates. The targets are not templated. [V]

### Object records

Each cell's records are a sequence of 10-byte entries, ended by a word with bit 15 set
(FFFF):

```
s16 type
u32 x
u32 z
```

The type selects one of three classes:

| type | class | coordinates | built by | instance |
|---|---|---|---|---|
| 0..99 | static object, object type = `type` (0 hatmnt1 .. 24 tower1, see OBJECTS.md) | cell-relative, the parser keeps the low 19 bits (`& 7` of the high word) | 1000:E371 | 16 bytes in `CS:[E2E4]`: +0 FFFF for the first in the cell else 0, +2 x, +6 y = -height/2, +A z, +E address of the type entry (DS:5852 + 8 t) |
| 100..199 | target: descriptor DS:F68E + 34*(type-100) | absolute | 1000:F8DE | in `CS:[F844]`, index DS:D40E |
| 200.. | ground surface: descriptor DS:D39A + 4*(type-200) | cell-relative (19 bits) | 23AA:9248 | 0x2E bytes in `[D402]`, index DS:D06E |

The y coordinate is never stored: objects stand on the ground (y = -height/2, +0x22 of
the object). [V]

**Target descriptors** (34 bytes, DS:F68E, read through SS by 1000:F8DE; the instance
is 30h bytes in `CS:[F844]`). Types: 100..102 and 124/125 bld1a, 103..108 aagun1,
109..116 guneb1, 117 mine1, 118..120 rad1k, 121..128 lnch_tnk, 129..131 lnch_pln,
132..136 bparts, 137 transf1b, 138 transf1, 139..141 lnch_chp, 142 bombskid, 143
lnch_tnk, 144 helo1e, 145 alfly2. [C]

| desc | type | to instance | meaning |
|---|---|---|---|
| +00 | s16 | +0E | object type |
| +02 | u8 | +10 | part number: 1..5 for `bparts` (132..136), else 0. Never read: the pickup finds the part by its position (23AA:BF39); 23AA:21B2 sets bit 2 of a vehicle's +10, not a target's [C] |
| +03 | u8 | +00 | **kind**: index into the action table 23AA:B424 (21h entries, below). Kind 20h is placed only in training mode (1000:F912 skips it when [3D46] = 0). A destroyed target gets +00 = FFFF and +0E = 37h (`dot`) [C] |
| +04 | u16 | +14 | action interval in ticks: 23AA:B380 counts +16 down and reloads it from +14 (0 = every tick, C8h for the launchers) [C] |
| +06 | u16 | +1A | strength: damage is subtracted at 23AA:2794, below 0 the target is destroyed (27D8); guns 2..0Ah, transformers and bparts 7D00h (so the 0x2774 above is a damage level) [C] |
| +08 | u8 | +11 bits 0..6 | **units the target may have out at once**. The target acts only while it is not 0 (23AA:B391). A launch takes one (23AA:BBF5 bld1a 124/125 -> `saucer2`; BD57 lnch_tnk -> `ltank2`; C096 lnch_chp -> `helo1e`); the unit keeps a far pointer to its target at +F8h (23AA:BA01, BC3C, BDB4, C0F7, C344) and gives the unit back when it is removed (23AA:9FCF, A3CF, A74B, B31C). 3 in every descriptor except type 102 (2; its kind never launches). A destroyed target turned into a `resource` pickup gets +11 \|= 1 (23AA:288B). Bit 7 of +11 = drawn this frame (set 1000:AB6B, tested 4BFB) [C] |
| +09 | u8 | - | always 0, not read |
| +0A | s32 | +06 | y offset, minus the model's height / 2; 0 in every descriptor [C] |
| +0E, +12, +16, +1A | s32 | +1C, +20, +24, +28 | x min, x max, z min, z max of a box around the target (e.g. -512000 .. 512000) [C] |
| +1E | u32 | - | **score**, packed BCD, low byte first, added to [B4A4] by 1000:E168 when the target is destroyed (23AA:27EC) or collected (23AA:BEB3). It is taken by kind, not by type (DS:F6AC + 22h * kind), so a type whose kind differs from its index scores another descriptor's value (type 102, kind 3, scores 0807); type 100 scores 1020 [C] |

Other instance fields: +02/+04 x, +0A/+0C z, +12 cell z, +13 cell x, +16 countdown,
+18 FFFF, +2C/+2E the model's collision half-size (+1A). [C]

The box is also the target's trigger zone: each tick 23AA:B322 checks, for the five
player vehicles, the targets of the vehicle's cell; when a vehicle is inside a box and
the target's countdown has run out, it sets the vehicle's +11 = 14h and calls the kind's
handler (kind 0, bld1a, for example, fires a laser shot, object type 1Eh, upwards). [C]

| kind | targets |
|---|---|
| 00, 01, 03, 0F, 10 | bld1a (types 100, 101, 102, 124, 125) |
| 04, 05 | aagun1 |
| 06..09 | guneb1 |
| 0A | mine1 |
| 0B | rad1k |
| 0C..0E, 11..13 | lnch_tnk |
| 14..16 | lnch_pln |
| 17 | bparts: picked up by a vehicle of type 0 or 3 on the ground; scores and sets the part's bit in [AFD0] (positions table 23AA:BF39) |
| 18 | transformers |
| 19..1C | only at run time: a destroyed target may become a `resource` pickup (object type -69) of a random kind 19..1C (23AA:2840); picking it up (23AA:BF52..BF9F) adds A0h to the stock of TRITINIUM, XELINIUM, MAXINIUM or OUTINIUM (item records DS:7230/727E/72CC/731A, word +16h) |
| 1D..1F | lnch_chp |
| 20 | types 142..145 (bombskid, lnch_tnk, helo1e, alfly2; 26 records, e.g. near x 98000h, z 19D47Ah): placed only with TRAINING MODE on, and the handler is a plain RET: inert vehicle models standing as practice targets [C; "practice" I] |

**A launch-limit bug in gun emplacements and plane launchers.** A unit's word +F2
points into a list of follow-up routines at DS:FCE0.., each setting the unit's next
state, the last one (23AA:B313) removing the unit and giving its place back to the
target (`inc byte es:[target+11h]`, no upper bound). A gun emplacement (kinds 06..09,
23AA:B856..B936) raises a `gunet1` (unit type 1Dh, list DS:FCE8: 11h, 18h, 1Ah, then
removed); a plane launcher (kinds 14..16, 23AA:C26B..) sends an `alfly2` (type 19h,
list DS:FCEA: 18h, 1Ah, removed). Neither takes a place when it launches (only the
bld1a, `lnch_tnk` and `lnch_chp` handlers do), so every unit that ends its course
raises the target's +11. Bit 7 of +11 is set once the target has been drawn and never
cleared (only 1000:4BFB tests it), so after 125 such units the low seven bits wrap to
0 and the target never acts again (23AA:B391): a gun emplacement or plane launcher
that has sent out 125 units falls silent for the rest of the game. Guns act every 20..50
ticks and plane launchers every 50..100 (descriptor +04) while a player vehicle is in
their box. Read in the code; not reproduced in a run. [C]

The port fixes it in both modes (`src/game/fixes.c`): probes just before the four
increments (1BAA:9FCF, A3C7, A73C, B313) keep bits 0..6 from going past 7Fh. Targets
that take places never get near that, so nothing else changes. Checked in a run: the
probe at A3C7 met a `lnch_tnk` target (kind 0Ch, +11 = 2) when its tank was removed. The
headless script key `W<offset>=<word>` (writes a word in DS) put the heavy tank next to
the gun emplacement at (19C51Eh, 31CA3Dh) for that test.

**Surface descriptors** (4 bytes, DS:D39A): u16 surface class, u16 object type - 0x19.
Types 200..214 are water (`W*`: rivers 30 m wide and lakes, class 0..4), 215..218 roads
(`R*`, class 6..8), 219..221 runways (class 6, 6, 9), 222..224 `C1K500M`, `C500M1K`,
`C500MR` (class 5, flat grey areas), 225 `LIFTJOIN`. The surfaces are objects with
32-bit vertices (flag bit 7 clear); 23AA:9317 stores the x, z of their first four
vertices, offset by the position, as a quad in the instance (+0E..+2C). [C]

The class (instance +0, stored at 23AA:92BB) is read only by the ground test 23AA:88D4
(from 23AA:4065): for each player vehicle on the ground it sets the vehicle's +90 =
1FFFh (rough ground) and +9C = 0, walks the surfaces of the vehicle's cell and jumps
through the table 23AA:896C by class: [C]

| class | handler | test | result | types |
|---|---|---|---|---|
| 0 | 8D1C | box around the quad | **water**: +9C = 1 and the speed (+BC) halved (23AA:91AA) | 200, 201, 206, 207, 209 (straight strips, `W2K2K`) |
| 1..4 | 8E90, 8D7D, 8F95, 909A | the four diagonal half-cells of the corner pieces | water | 1: 202, 208, 211; 2: 203, 210, 212; 3: 205, 214; 4: 204, 213 |
| 5 | 894C | none | nothing | 222..224 (`C1K500M`, `C500M1K`, `C500MR`) |
| 6 | 8A91 | box | **road / runway**: +90 = 0 | 215, 216, 219, 220, 225 (straight roads, runways 2 and 3, `LIFTJOIN`) |
| 7, 8 | 8C11, 8AF8 | road corners | road | 217 `R30M1TRL`, 218 `R30M1TLR` |
| 9 | 8980 | rotated rectangle from the quad | road | 221 `RUNWBIG5` (the diagonal runway) |

In water (+9C != 0) the speed cannot be changed (1000:AF0B/AF5C). Off the road (+90 !=
0) the vehicle gets random jolts (`rand & +90`, 1000:9D67), more drag (1000:D2F7/D9B0)
and half speed (1000:AF82). [C]

The vehicle word +2A is its **forward speed**: 1000:D274 rotates the velocity into the
vehicle's axes (DE4E) and keeps the forward part there (D28D), and 23AA:9D7E turns it
back into the world velocity (+2E..+38). The VEL readout shows about +2A * 4 / 25 mph
(the heavy tank at full throttle: +2A = 190h, its limit at 1000:D1D4, shown as 64). [V]

For the two fixed-wing aircraft on the ground (object types 3 and 4: the fighter [V]
and presumably the bomber [I]; handlers D154 / D11E in DS:B1B4, while their +100 "on
the ground" is set), 1000:D644 then checks the speed: [C]

- In water and +2A > DCh (about 35 mph): 1000:DDFF logs "<vehicle> (<n>) HAS SUNK"
  (DS:8F22, message routine 1000:BE86), halves the velocity and makes the vehicle a
  wreck (type 0Bh, +E8 = 0).
- Off the road and +2A > 36Dh (about 140 mph): 1000:D68F -> E1A9 -> 1BAA:533B logs
  "<vehicle> (<n>) UNDERCARRIAGE COLLAPSED" (DS:8F4A) and sets type 0Dh. Checked: the
  fighter at full throttle leaving the runway at +2A = 374h became type 0Dh, the HQ
  message log showed "FIGHTER () UNDERCARRIAGE COLLAPSED", and the record was later
  freed (type FFFF). [V]

So an aircraft must take off from a runway or road. Tanks are not affected by these two
checks. A flying aircraft touching down (1000:D7FD..D834, CDD1..CE0D) logs "<vehicle>
(<n>) CRASH LANDED" (DS:8F34) and becomes type 0Bh when +2A > 528h (about 210 mph) or
its pitch (+54, 1Ch..78Dh) or roll (+58, 71h..78Dh) is out of range. Otherwise 1000:D837
reads and clears the sink rate (+34, y down): above 64h the landing is too hard, and
1000:D844 -> E1A3 -> 1BAA:5343 logs "<vehicle> (<n>) DESTROYED AFTER HEAVY LANDING"
(DS:8F6B) and sets type 0Dh, as for the collapsed undercarriage; else the aircraft lands
(1000:354C, +100 = 1). [C]

**Wrecks.** Every wreck state puffs smoke at the vehicle each tick (1000:EEA9, a ring of
50 sprites at [C9B0]:[C9AE]), so it trails smoke: [C]

- Type 0Bh (1000:BF37; sunk, crash landed): tumbles (pitch +54 += FAh, roll +58 += 1Eh
  per tick), throws debris every 6th tick (1000:C17E: `rock01` or `las01` objects in the
  10 records at DS:EA7A) and slides to a stop (x and z velocity -50h per tick). Sinking
  is not shown: the wreck stays on the surface.
- Type 0Dh (1000:C07D; undercarriage collapsed, heavy landing): lies level and spins
  slowly (heading +56 += 5 per tick), slowing by 23h per tick, without debris.
- Type 8 (1000:BFDE): the airborne wreck: tumbles and falls (+34 += 14h per tick),
  bounces on the ground, throws debris.
- All three become type 0Ch when stopped (1000:C119), which levels pitch and roll by 50h
  per tick and then frees the record (1000:C1D0 -> 1BAA:C5E0: type FFFF, [3BA4] = 1 so
  the roster boxes are redrawn [I]). C5E0 first leaves a smoking wreck on the map: the
  model, matrix and position go to one of two wreck records (DS:FD70, used in turn by
  [FFE4]; +0 = 4) that smoke every 6 ticks (1BAA:8220) until cleared (1000:FAB2). An
  aircraft (+14 = 203h) that stops within BB8h of one of the six base lift tops
  (CS:[E45A], from DS:BB24) leaves no wreck, so the lifts stay usable.

Seen in a run: the fighter off the runway became type 0Dh; the view switched from the
cockpit to an outside view of a long grey smoke trail with "VEHICLE DESTROYED" across
the bottom, then the headquarters screen returned with "FIGHTER () UNDERCARRIAGE
COLLAPSED" in its message log, and the record was free. [V]

Only the classes and counts below occur in the shipped map (records of the record
table, before templating): statics 156 (mostly mountains), targets 365, surfaces 339
(roads 221, water 93, runways 10, `C*` 7, `LIFTJOIN` 8). [V]

### Extra objects of the home base

When E2E6 builds the statics of cell 43 (x 2, z 3, the home base where the player
starts; vehicle seen at x 0x1511BA, z 0x1C6D6B), it first adds the records at DS:BAFE
in the game image (same 10-byte big-endian format: three `guneb1`, type 54). [V]

## How the game indexes it

- Cell of a position: `(x >> 19) * 20 + (z >> 19)`; vehicles keep theirs at +0x16.
- Per-cell lists: DS:B7D0 (statics), DS:D06E (surfaces), DS:D40E (targets), DS:C194
  (power network); each a word per cell, FFFF for none. 1000:4A09 (drawing, by cell
  row [22CC] and column [22D0]) walks D06E then B7D0; 23AA:6080 (collision) uses the
  same lists through DS:B7D0 - 0x4830 indexing.
- Instance positions of statics and surfaces are cell-relative, so a template list can
  serve several cells; the renderer adds the cell origin.

## Tool

```
tools/mapview.py -o arm_map.png --labels     # top view, +x right, +z up
tools/mapview.py --dump                       # every record, per cell
```

It draws the surfaces, then the statics (both through the template table), then the
targets (red circles, names with `--labels`), each object as seen from above with its
VGA colours, and the power cables in yellow.

## Types outside the tables

- They are not checked by the parsers: statics only test
  `type < 100` (1000:E3A0; 56..99 would index past the object type table), targets
  accept 100..199 though the descriptors end at 145 (DS:FCAA; 146 would read object type
  2818h), surfaces accept every type >= 200 (226 would read DS:D402 as its descriptor).
  None occur in the shipped map: unsupported, not reserved. [C]

## Open questions

- None at the moment.
