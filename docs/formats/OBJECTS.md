# 3D objects (.C25 / .C16)

The 3D models of Armour-Geddon: 138 objects, each in two files, `NAME.C25` for the
256 colour (VGA) game and `NAME.C16` for the 16 colour (EGA) game. Both are members of
the SHADOW archive appended to `ARMOUR` (LZSS compressed, see `docs/RESOURCES.md`); the
decompressed files are in `build/data/armour/`.

Code addresses are Ghidra's (segment 1000 = run-time 0800, 23AA = run-time 1BAA,
DS = Ghidra 3E15 = run-time 3615). `tools/objview.py` parses and renders the format.

Status marks: **[V]** verified (read in the code and checked against all 276 files,
or observed in a memory dump of the running game), **[C]** read in the code but not
checked further, **[I]** inferred from the data only.

## Overview

All values are little-endian (unlike the map, which kept the Amiga byte order).

```
+0x00  u16[8]  offsets of the 8 draw-order lists (one per view octant)
+0x10  u16     offset of the vertex table
+0x12  u16     vertex count - 1
+0x14  u8      flags: bit 7 = 16-bit vertices, bit 6 = collision slices present
+0x15  u8      0xC0 (.C25) / 0x80 (.C16); bit 0 set at run time (colours converted)
+0x16  u32     bounding sphere radius
+0x1A  u32     collision box half-size (horizontal)
+0x1E  u32     draw range (multiplied by the detail level at run time)
+0x22  u32     height (y extent)
+0x26  u16     colour of the object as a dot / 2x2 block at long range
+0x28  u8[6]   FF FF FF FF FF FF in the files; +0x28 u32 = draw distance at run time
+0x2E  ...     if flag bit 6: u16 slice shift, then 16-byte collision slices
vertex table   (+0x10): n * (s16 x, s16 y, s16 z), or n * (s32 x, s32 y, s32 z)
face records   from the end of the vertex table up to the first list
draw lists     8 lists (they may share data), the last one ends the file
```

Coordinates: x right, **y down** (an object resting on the ground has its centre at
y = -height/2, 1000:E3FC), z forward; the same axes as camera space in the projection
`x' = x*[1B44]/z + [1B34]`, `y' = y*[1B46]/z + [1B36]` (1000:66CA). [V]

## Header fields

| off | type | meaning | evidence |
|---|---|---|---|
| 00 | u16[8] | Offsets of the draw-order lists 0..7. Objects that look the same from every side (rocks, smoke, roads) point all eight at one list. | [V] 1000:6520/6E38 pick `obj[entity+1A]` |
| 10 | u16 | Offset of the vertex table: 0x2E, or after the collision slices. | [V] 1000:653B |
| 12 | u16 | Vertex count - 1. | [V] 23AA:043D |
| 14 | u8 | Bit 7: vertices are 3 x s16 (6 bytes); clear: 3 x s32 (12 bytes), used by the large ground objects (roads, rivers, runways, `C*`). Bit 6: collision slices at +0x2E (set exactly when +0x10 != 0x2E). Values: 80, C0, 40, 00. | [V] 23AA:0447, 1000:663D/67D6/7D4F/7E9F/8094; bit 6 [V] by data, used through +0x2E at 23AA:610B |
| 15 | u8 | C0 in every .C25, 80 in every .C16. Bit 0 is set by the colour conversion (23AA:0438) so that it runs once per object; no other use of the byte found. | [V] |
| 16 | u32 | Bounding sphere radius: the largest vertex distance from the origin (all files, +-2). Used for visibility, frustum, LOD (below) and as a collision margin (23AA:60C3). | [V] |
| 1A | u32 | Collision box half-size: copied to the entity (+22/+24, 1000:4111, 23AA:390D, B9B1, ...) and used as `x +- r`, `z +- r` (23AA:0E8E). About radius x sqrt 2 for vehicles and buildings, radius / sqrt 2 for shadows, 0 for debris. | [C] |
| 1E | u32 | Draw range factor. When the detail level changes, 1000:A835 stores `+1E * k / 8` at +0x28 for every object, k = DS:B19E[level] = 40, 50, ... 120. Mostly 40 x radius (160 x radius for debris). | [V] (TANKB2: 0x71E8 * 60 / 8 = 0x3564C seen in memory at level 2) |
| 22 | u32 | Height: y extent of the vertices (all files, +-2). Half of it is the entity's height above ground (1000:4123, E3FC); also the top of the collision slices. | [V] |
| 26 | u16 | Long range colour: drawn as one pixel (1000:8641) or a 2x2 block (1000:878A) when the object is far away. Not converted by the loader, so VGA uses the low byte directly, e.g. FF88 -> 0x88. | [V] 1000:8673, 87BC |
| 28 | u32 | Run time: draw distance per axis (1000:57B8: the object is skipped if \|dx\|, \|dy\| or \|dz\| to the camera exceeds it). FFFFFFFF in the files. | [V] |
| 2C | u16 | FFFF in the files; never read or written: padding after the run-time draw distance. A scan of the whole image for disp8 2Ch operands finds only target and surface instances and DS records; the loader and 1000:A835 (which writes +28/+2A) do not touch it. | [V] |
| 2E | u16 | Only with flag bit 6: slice shift s. | [V] 23AA:610B |
| 30 | 16 bytes each | Only with flag bit 6: collision slices, ceil(height / 2^(s+4)) of them, slice k covering heights k*2^(s+4) .. above the base: `s32 x_min, s32 x_max, s32 z_min, s32 z_max`. | [V] count checked on all files; use [C] 23AA:6080..61AF |

The slices are the buildings' and mountains' collision shape (23AA:6080, the player's
vehicles against map objects): the height above ground (-y of the vehicle) selects
`slice = (h >> s) & ~15` (byte offset), and the vehicle collides when its x and z,
relative to the object and widened by the vehicle's own radius (+0x16), fall inside
the slice's box. A vehicle above `+0x22` passes. [C]

## Vertices

`+0x12 + 1` entries at `+0x10`, 6 bytes (`s16 x, y, z`) or, with flag bit 7 clear,
12 bytes (`s32 x, y, z`). Everywhere else (faces, lists, the transformed vertex buffer
DS:4DC0) a vertex is named by its **byte offset in 6-byte units** (`index * 6`), also
for 12-byte vertices (the transform doubles the offset, 1000:664E). [V]

## Face records

Faces follow the vertex table back to back, up to the first list (the lowest list
offset). [V on all files]

```
u16 n                 vertices - 1: 0 = dot, 1 = line, >= 2 = polygon of n + 1 vertices
u16 front colour      used when the projected polygon is clockwise (y down)
u16 back colour       used otherwise; a colour that converts to FFFF is not drawn
u16[n + 2]            vertex offsets (index * 6), closed: the first vertex is repeated
```

- **Polygons** (n >= 2) go to the rasterizer: from projected vertices through 1000:65B1,
  or with 3D clipping through 1000:73C9 (`docs/RENDERER.md`). The back-face test at
  1000:74DD takes the first three screen points: `c = (x1-x0)*(y2-y1) - (x2-x1)*(y1-y0)`;
  `c >= 0` selects the front colour (752A), otherwise the back colour (77E4). Two-sided
  faces give both colours, one-sided faces give the hidden side colour 0000 (VGA) or one
  that converts to FFFF. [V]
- **Lines** (n = 1, e.g. the radar mast, cables, the laser) and **dots** (n = 0, `DOT`)
  are drawn by 1000:803F -> 833A / 86E1 with the front colour. [V]
- Bits 14 and 15 of n are not usable on the PC, and no file sets them: the loader's
  conversion loop (23AA:045B) doubles n (`add bp, bp`), which drops bit 15, skips the
  back colour when the doubled word is negative (bit 14), and then advances by the same
  doubled word, so a set bit 14 would throw the walk 8000h bytes off. They look like
  flags of the original (Amiga) format that the PC files never use. [V]

### Colours and the EGA variant

At load time (23AA:041F) every face colour word is replaced by its converted value
(23AA:0485, chosen by `[196E]`): [V]

- **VGA (.C25)**: high byte 0 -> FFFF (not drawn), else the low byte is the palette
  index. The model colours are in the shaded ramps 0x80..0xFF (16 shades per hue:
  80-8F grey, 90-9F, A0-AF, B0-BF, C0-CF, D0-DF, F0-FF, E0-EF special colours such as
  ED yellow, EB dark blue water); explosion debris (`ROCKnn`, `BOMBnn`, `LASnn`) uses
  the user interface colours 04, 0B, 0C, 0D. The high byte is FF, or 0F on every debris
  colour (`ROCKnn`, `BOMBnn`, `LASnn`) and on 17 one-sided faces of LTANK2 and 2 of
  HOVER1F (grey ramp 8A..8F and CB): 397 of the 2,762 colour words. The converter
  (23AA:04C0) only tests the high byte for 0 and keeps the low byte, and nothing reads
  the original word afterwards, so 0F and FF draw the same on the PC; the 0F is a
  leftover of the authoring tool (an Amiga palette flag, probably). [V]
- **EGA (.C16)**: if `(w & C003) == 0` -> FFFF. Then by `w & 1C`:
  `0` -> one EGA colour `c = (w >> 10) & 15`, stored as the byte `c * 0x11`;
  `4` -> a dither byte `(w >> 5) & FF`; anything else -> FFFF.
  The EGA filler (1000:7BD2) draws dither byte `d` as alternating pixels of colour
  `d & 15` (left pixel) and `d >> 4`, shifted by one pixel on alternate rows (a
  checkerboard), from the table DS:5D2A + 4*d built by the video driver. [V: table
  read from a memory dump in mode 1]

The +0x26 long range colour is not converted: VGA draws its low byte; EGA draws
`table[[3C94]][15 - (c & 15)]` (1000:8728), a 4-bit colour through the per-mode
remap tables DS:3C64/3C74/3C84 (3C84 is the identity). [C]

A `.C16` file has the same structure as its `.C25` twin with byte +0x15 = 80 and EGA
colour words. 108 of the 138 pairs have identical geometry and lists; 30 differ: the
debris objects have fewer fragments (`ROCKnn` 15 instead of 24 vertices, `BOMBnn` 18
instead of 30, `LASnn` 12 instead of 15) and BOMBSKID, FIGHT2D, HELO1E, HOVER1F,
LTANK2, MYTELE and TANKB2 have different faces or lists. [V]

## Draw-order lists

Eight lists, each:

```
u16 vertex offsets (>= 0)     the vertices to transform for this view
s16 face references (< 0)     face address = address of the word after the reference + value
                              (self-relative, like a near jump displacement)
end                           the first word >= 0 after the references
```

The end word is normally 0000, but a list may run straight into the next one, whose
first vertex offset ends it (BLD1A, LTANK2, the mountains and 15 more do this). The
loader (23AA:0886) keeps the file up to the first 0000 after the first negative word of
**list 7**, so list 7 must be last and end with 0000 (true for all files). [V]

1000:6524 (3D clipped variant 6E3C) transforms the list's vertices into DS:4DC0
(6524 -> 6624/67CA), then draws the referenced faces **in list order** (6597 / 6EAF:
loop while the next word is negative); there is no depth sort, so each list is a
painter's order for one viewing direction, already without the faces that cannot be
seen from there (most lists hold only part of the faces). [V; objview renders all
lists correctly with this rule]

The list is chosen by the entity word +0x1A, a byte offset into the header (0, 2 ..
0E), set by the visibility code (1000:5AAB..5B74):

```
d = object position - camera position, in object space if the object is rotated
list = 4*(d.x >= 0) + 2*(d.y >= 0) + (d.z >= 0)          (bp = 8, 4, 2 bytes)
```

so list 7 is seen from above (y down) and from -x, -z; lists 0, 1, 4, 5 from below. [V]
Rotated objects (entity +0x18 != FFFF) get the camera offset rotated into object space
first (5AFB, matrix at [2304] + 0x40). [C]

Every face is in at least one list, except one face each in CLOAKER and NSIGHT (both
variants). [V]

## Rendering, visibility and level of detail

Per object instance (1000:5753..5B74, entity at [2300], object at [22F8]): [C]

1. Skip if \|dx\|, \|dy\| or \|dz\| > the run-time draw distance (+0x28), dx..dz being
   the entity minus the camera, 32-bit in [22CC], [22D0], [22D4] (57B8..583C). Every
   rejection goes to 1000:574C.
2. Scale, then rotate into camera space. 1000:6134 finds the smallest n for which
   \|dx\|, \|dy\|, \|dz\| and the radius, shifted right by n, are all below 4000h, shifts
   the four by n and keeps n in [22E8] (a scratch word other code reuses), so that the
   16-bit rotation cannot overflow; 62A1 then rotates with the matrix DS:48B6 (each
   result `v >> 14`, 16-bit). Skip if behind the camera: z + r < 0 (5878), r = radius (+0x16).
3. The view pyramid (5885..597D): x = \|x\|, y = \|y\|, margin m = (r + r/2) >> n
   (1.5 r, at the same scale as x, y, z). Skip if x - m > z: with [1B44] = [1B34] = 159 the screen edge is at x = z
   (a 45 degree half angle). Skip if y - m > e, e = z * [1B48] >> 14, [1B48] = 1914h
   (0.392, about 62/159 for [1B46] = [1B36] = 62): the pyramid is exactly the screen's.
   (Constants read from memory in the cockpit.)
4. Choose the polygon routine (597D..59D5): 1000:654C (projected vertices, no clipping)
   if x + m < z and y + m < e, the 1.5 r sphere entirely on screen; otherwise 1000:6E64
   (3D vertices, clipped by 1000:73C9). The routine is kept in [2300].
5. Level of detail by depth z, shifted back up by n (59DB) to the true depth, r =
   radius (+0x16):
   - z <= 16 r: the model (type table entry +0);
   - 16 r < z <= 80 r: the LOD model (type table entry +4, 1000:5A98);
   - 80 r < z <= 208 r: a 2x2 block of the +0x26 colour (1000:878A);
   - z > 208 r: one pixel of the +0x26 colour (1000:8641).
6. Draw list `obj[list]` as above.

Entity +0x18 = FFFF: the vertices are only translated (1000:6624 / 7D36); otherwise
rotated with the entity's matrix (67CA / 7E95): the 3x3 matrix at record + 0x40 (9
words, 4000h = 1.0), the record being [2304] = entity +0x18.

**Vertex scripts.** Before transforming, 67CA runs the model's vertex script from the
record's word +0x3E (1000:6ABB; FFFF = none, set at 1000:40D3), which rewrites vertices
of the loaded model in memory, so parts can move. Word opcodes, jump table 6AD2: 0..2
rotate vertices by an angle from a record word (sine table DS:6152; presumably turrets
and rotors [I]), 3 set n vertices to given x, y, z, 4 jump, 5 keep the position in
+0x3E and stop for this frame, 6 the same for +0x8E, 7 / 8 random jitter of vertices
around a centre (8 keeps y). [C]

**Shadows.** The third variant (1000:6515 -> 6358, or its clipped twin 6E2D) draws the
vehicle shadows; it is not a matrix per vertex. In the per-frame loop over the six roster
vehicles (1000:A555; records DS:2308, 134h apart), each vehicle of type 2..12 other than
6 gets its object type + 1 (the `...S` model) drawn at its x, y = 0 and z - y/2 (y is
negative upwards, so the shadow moves north as the vehicle climbs), 1000:A63D..A68A,
after a copy of the visibility code at 8E7E chose 6515 (on screen, 90EF) or 6E2D. 6358
is 67CA with the vehicle's matrix (record + 0x40, one for all vertices), except that it
runs the shadow's vertex script at +0x8E (set at 1000:40DA). [C]

## Object names and types

The loader 23AA:0813 walks the name table at DS:5A12 (pointers to names in segment
run-time 3544 = Ghidra 3D44, FFFE = skip, FFFF = end), appends `.c25` if `[196E]` (VGA)
else `.c16`, loads each file into its own memory block (shrunk to the size given by
list 7, see above) and replaces the pointer with the block's segment. 23AA:041F then
converts the colours. 139 entries, `fuel1` twice: [V]

```
  0 lnch_tnk   1 mine1     2 lnch_pln  3 lnch_chp  4 transf1   5 transf1b  6 nbomb1
  7 rad1k      8 resource  9 smoke1   10 smoke2   11 smoke3   12 smoke4   13 smoke5
 14 smoke6    15 smoke7   16 smoke8   17 shell    18 nsight   19 saucer2  20 mytele
 21 ltank2    22 ltank2s  23 fuel1    24 fight2b  25 bombskid 26 bombskis 27 inshaft2
 28 outshaf2  29 alfly2   30 lifttop  31 laser    32 fuelpod  33 bparts   34 gunet1
 35 helo1e    36 helo1es  37 hover1f  38 hover1fs 39 fight2d  40 fight2ds 41 tankb2
 42 tankbs2   43 bomb1    44 miss1b   45 las01 .. 49 las05    50 rock01 .. 57 rock08
 58 bomb01 .. 67 bomb10   68 flare    69 retb1    70 fuel1    71 cloaker  72 guneb1
 73 aagun1    74 msmart1  75 msmart1l 76 hatmnt1  77 hatmnt2  78 mount1b  79 mount2
 80 mount3    81 mount4   82 mount6b  83 mount7b  84 mount8   85 slantlft 86 slantrt
 87 bld1a     88 bld1b    89 bld1d    90 bld2b    91 bld2c    92 bld2d    93 brdg1d
 94 rwaybld1  95 rwaybld2 96 keep1b   97 tower1   98 w30m2k   99 w30m2kl 100 w2k30m
101 w2k30ml  102 w30m2trl 103 w30m2tlr 104 w30m2ltb 105 w30m2lbt 106 w30m1k
107 w30m1kl  108 w1k30m  109 w1k30ml  110 w30m1trl 111 w2k2k  112 w2kttlbr 113 w2kttrbl
114 w30m1tlr 115 w30m1ltb 116 w30m1lbt 117 r30m1k 118 r30m1kl 119 r1k30m 120 r1k30ml
121 r30m1trl 122 rl3m1trl 123 r30m1tlr 124 rl3m1tlr 125 runwbi2b 126 rwbig2l
127 runwbig3 128 rwbig3l  129 runwbig5 130 rwbig5l  131 c1k500m 132 c500m1k 133 c500mr
134 liftjoin 135 lrwbig2  136 lrwbig3  137 lrwbig4  138 dot
```

### Object types (DS:5852 + 8 * type)

Game code does not use the name table directly but **object types**, -77..55: the
8-byte entry at DS:5852 + 8 * type (that is DS:55EA + 8 * (type + 77)) holds
`seg model, seg model, seg LOD, seg LOD`. 23AA:04C9 builds it from the word list at
DS:54DE (one word per type, ended by 8000): a negative word -k gives model = LOD = name
k-1; a positive word k fills only one 4-byte half (unused in the shipped data). [V]

Types -77..-1 are the vehicles, weapons, effects and targets (-54 ltank2, -34 tankb2,
-40 helo1e, -51 fight2b, -3 guneb1, ...); 0..24 the static map objects (0 hatmnt1,
1 hatmnt2, 2 mount1b .. 8 mount8, 9 slantlft, 10 slantrt, 11 bld1a ... 23 keep1b,
24 tower1); 25..50 the ground surfaces (25 w30m2k ... 44..46 runways, 47..49 c*,
50 liftjoin); 51..53 lrwbig2..4; 54 guneb1, 55 dot. `tools/mapview.py` (class `Game`)
resolves them from the game image. Some types are placeholders that point at
`lnch_tnk` (the first name): -77, -57, -55, 14, 15, 19. [V]

### Variants

- **LOD models**: only the runways have one at run time: 1000:4737 (per mission,
  digits `[8C10]`) sets types 44..46 to `runwbi2b/runwbig3/runwbig5` with LOD
  `rwbig2l/rwbig3l/rwbig5l`, or to `lrwbig2/3/4` (no LOD). The other `...L` files
  (`w30m2kl`, `w2k30ml`, `w30m1kl`, `w1k30ml`, `r30m1kl`, `r1k30ml`, `rl3m1trl`,
  `rl3m1tlr`, `msmart1l`) are LOD models that were never wired up: they and the three
  runway LODs are exactly the 12 names the type list DS:54DE does not name (every
  type there is a negative word, model = LOD; the positive form that fills one half,
  which could set a LOD, is not used), and no code writes them into a type. Each is
  one line (2 vertices) with the same radius as its partner: the river or road strip
  `w30m2k` etc. reduced to its centre or edge line, and `msmart1` (14 faces) reduced
  to a 2-face silhouette. [V]
- **Shadows** (`...S`: `ltank2s`, `tankbs2`, `helo1es`, `hover1fs`, `fight2ds`,
  `bombskis`): flat (y = 0) black-ish (FF8F) outlines, drawn on the ground under the
  vehicle with type + 1 (1000:A643: `inc bx`, altitude replaced by 0). [V]
- **Debris**: `rock01..08`, `bomb01..10`, `las01..05` are explosion fragment clouds of
  growing size (frames of an explosion), in the debris colours above. [I]
- `smoke1..8`: flat billboard frames (z = 0). [I]
- `dot`: a single-vertex dot.

## Tools

```
tools/objview.py build/data/armour/TANKB2.C25 --sheet -o tank.png   # all 8 lists
tools/objview.py build/data/armour/TANKB2.C16 --list 7 --info       # dump the structure
tools/objview.py --gallery build/data/armour --ext C25 -o gallery.png
tools/objview.py --check build/data/armour                          # format invariants
```

VGA renders use the full palette at 2C65:0662 (unfaded). EGA renders use the 16-colour
set of the 3D view in daytime missions, DS:A512 (`--ega-palette` picks another). The
game chooses the set per mission at 1000:5325 from two tables indexed by the mission
number: DS:3D84 (A9DB, AA3D, A75E, A638, A512 for most missions, A78F, A8B5: daylight and
darker sets) and DS:3DB6 (green-only sets A328..A4E1), and puts it in `[3E64]`; in
command line mode 1 the cockpit loads it at the top of the frame and the panel's set
DS:A295 at line 8Ah (docs/formats/VIDEO_DRIVER.md).

`--check` verifies on every file: face area ends at the first list, list 7 gives the
file size, slice count, radius and height against the vertices, closed faces, every
list only uses vertices it transforms. Only the two unreferenced faces are reported.

## Open questions

- None at the moment.
