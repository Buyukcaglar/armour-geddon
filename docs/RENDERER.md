# The 3D renderer and the enhanced mode

Addresses are Ghidra's (segment 1000 = run-time 0800; DS = Ghidra 3E15, run-time 3615).

## Polygon pipeline (ARMOUR, segment 1000)

Objects are transformed by several routines that write the vertex table at DS:4DC0
(4EB5, 6358, 6624, 67CA, 7D36, 7E95, 8090). The 3D ones write 6-byte entries (x, y, z);
6358/6624/67CA write projected 4-byte entries (x, y). A polygon is a list of vertex
indices reached through the far pointer [22F4] (count, then indices), followed by two
colour words (front, back; FFFF = side not drawn).

- **73C9**: polygon from 3D vertices. Four clip passes (6FD4, 6EC9, 70DA, 71CD) alternate
  between the vertex buffers DS:5018 and DS:5090 (pointers [22F8]/[22FC], counts
  [22CC]/[22E8]). At 748C the clipped vertices are in DS:5090 (AX = count - 1); 732F
  projects each:
  `x = x*[1B44]/z + [1B34]`, `y = y*[1B46]/z + [1B36]`, clamped to x [1B3C]..[1B3E],
  y [1B38]..[1B3A]. Consecutive equal points are dropped; the result is at DS:5018.
- **65B1**: polygon from already projected vertices (DS:4DC0, 4-byte entries), deduplicated
  into DS:5018, then joins 73C9 at 74DD.
- **74DD**: back-face test (cross product of the first three points). Front: colour word 0
  at 752A; back: colour word 1 at 77E4 (jumps there from 751A). AL = colour, [22CC] + 1
  vertices at DS:5018 (x, y words).
- **759E..7ADD**: edge walking into the span list at DS:4902: one (x left, x right) pair
  per row from the top row ([488C]) down, ended by a negative x. A polygon on one row
  takes the short path 756C..759B to 7ADF.
- **7AE2**: span dispatch. Video page segment [CS:1308], row address table [CS:130A]
  (DS offsets, one word per row), filler by [CS:130C]: 0 = 7B08 (VGA), 1 = 7BD2 (EGA).
- **7B19** (VGA, unchained 256 colours, 80 bytes per row): map mask through 3C4/3C5 per
  partial byte (masks at CS:7B9E), `rep stosw` for the middle; solid colour [488E].
  The list pointer and row address are self-modified immediates (CS:7B1A, CS:7B28).
  Returns to 7B15.
- **7C11** (EGA planar, 40 bytes per row): colours are dithered; 7BD2 loads the four plane
  bytes of colour [488E] from DS:5D2A + colour * 4 and a copy rotated by one bit for
  alternate rows (DS:511A..5121). Returns to 7C10.

Lines (e.g. the control tower's struts), dots and the sky/ground are drawn elsewhere and
are not polygons.

## Enhanced mode (src/game/enhanced.c)

Probes (natives of kind `RET_PROBE`, which observe and let the original continue) at
73C9/65B1 (start), 748C (clipped 3D points) and 752A/77E4 record the polygon; at 7AE2 it
is drawn again into a buffer at the output resolution kept for its video page, each pixel
tagged with the polygon's serial number.

The original fills inclusively, from the left edge pixel to the right edge pixel, so a
polygon covers the pixel squares of its vertices and everything between. It is redrawn as
the convex hull of those squares, which keeps one-pixel polygons (distant objects, road
markings) visible.

While the filler runs, the VGA model counts its writes as 3D (`vga_3d`); for every other
write it records, per pixel, the colour written and the polygon serial at the time
(`vga_bg`, `vga_last2d`), counting only the pixels a write changes: the video driver
ORs bitmaps such as the main menu's logo over the 3D view a whole rectangle at a time
(256.ENC at 037B), and the model flying behind the logo must stay at the output
resolution. An output pixel shows its high resolution polygon colour if that
polygon was drawn after the last 2D write to the 320x200 pixel under it and after its page
was last on screen (page flips are noticed at the next fill); otherwise the 2D colour. So
sky, ground, HUD, sprites and cockpit stay at the original resolution, under or over the
polygons as in the original.

Because only changed pixels count, three things hide shapes that are no longer on screen:
- A latch copy (write mode 1, or any write mode with bit mask 0, as 256.ENC copies its
  draw page to the page on screen at 05F8, and the mouse pointer's background) copies the
  source pixel's records and its high resolution shapes to the destination (`vga_copied`).
  Without it, the intelligence map, drawn on one page and copied to the other, showed the
  HQ grid wherever both were black.
- Filling a whole page (probes at 0661 picture, 07BB buffer, 07D8/07E0/07EC clear; the
  page is 256.ENC's draw segment at CS:006E) hides everything drawn on it before.
- Each screen start and each boarding (the switch probes in `modeswitch.c`) hides every
  shape drawn before (`enhanced_new_screen`).

Polygons from 73C9 are redrawn from their clipped 3D points, taken at 748C and projected
like 732F but without rounding, so they move smoothly; 65B1's polygons only exist as
whole pixels and are redrawn from the pixel centres. Points are in 320x200 units (pixel i
spans [i, i + 1)), and the hull is taken over squares of one pixel around them.

**EGA.** The game draws the EGA picture into a buffer in RAM (four planes of 40 x 200
bytes, 0x1F40 apart; segment [CS:1308]). 1000:0705 has the video driver copy rows
DI..DI+CX of it ([CS:1300]) to the screen: the whole 3D view (rows 0..191) or only a
band of it, and not in step with the page flips at 1000:0784. The runtime watches writes
to the buffer (`rt_watch`) and keeps the same per-pixel records for it, counting only
the bits a write changed. When rows are copied (probe at 0705, columns AX..AX + 8 * DX)
their records and their high resolution shapes are kept; a copy's frame starts at the
previous copy of the same columns, unless nothing was drawn into the buffer since then
(the equipment screen copies its model box again without redrawing it).

The copy goes to the page being drawn, which is shown after a flip or copied to the page
on screen (R&D), and a row can be copied in parts (the cockpit copies some instruments on
their own). So four copies are kept per row, two per column range, and each output pixel
uses the copy that covers it and best matches the screen row: at least nine in ten of
its pixels must equal what was copied. With one set of records, a frame's shapes met the
previous frame's pixels (the HQ grid showed as broken low resolution pieces), and a part
copied on its own put stale colours across the rest of its row (a green patch on the
cockpit panel). Polygons store their colour number (9 bits, bit 8 = solid); at output it
is dithered as 7BD2/7C11 do (plane bytes from DS:5D2A + colour * 4, rotated right by
one on odd rows), so the dither keeps the original's scale. Screen pixels that differ
from the copied rows (drawn directly on the screen) show as they are.

**Lines.** All lines pass 1000:833A with endpoints ([22D4], [22D0]) and ([22D8], [22E8])
and colour [22E4] (EGA: through the table at [3C94]); 3D lines (827A) are clipped to
DS:5090 first, and taken there at 830F for sub-pixel endpoints. They are drawn by
83A0..8500 and redrawn as the hull of the pixel squares at their ends. The EGA drawer
(8423) patches its own plane instructions per colour (84B8 writes `and es:[di+n],ah` or
`or es:[di+n],al` into the loops at 846E and 84A3); the recompiler lifts both forms of
those instructions (`VARIANTS` in `tools/recomp/lift.py`) and picks one by the bytes in
memory. Before that every EGA line drew in black: no HQ grid.

Which writes are 3D is decided by the writer's address: the fillers 7B08..7D35, the
line drawers 83A0..8500 and the dot drawer 86E1..8789, while the shape being drawn was redrawn. Sub-pixel points are
used only when they span the same box as the game's pixels (to 1.5 pixels): DS:5090
keeps old points when nothing was clipped.

**Dots.** Dots pass 1000:86E1 with the point ([22D4], [22D0]) and colour [22E4] (EGA:
through the table at [3C94], 8728) and are drawn by 8703..8787. They come from shapes of
one vertex (8073) and from point objects (23AA:5E0C), which project themselves at 5E36
(x = [22CC] * [1B44] / [22D4] + [1B34], y = [22E0] * [1B46] / [22E4] + [1B36]); the probe
there keeps the unrounded point. Posts (23AA:5E74, a vertical line through 833A) are
taken the same way. A dot is redrawn as one 320x200 pixel square, so it stays visible,
placed at its sub-pixel point when there is one. The writer range 86E1..8789 counts as
3D.
