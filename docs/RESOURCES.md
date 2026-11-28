# Resources

All offsets refer to the **unpacked** retail executables (`build/unpacked/`),
with the image loaded at segment 0. Ghidra loads the image at segment 0x1000,
so add 0x1000 to segment values when looking at the Ghidra project.

## Files of the retail install

| file | packer | role |
|---|---|---|
| `ARMOUR.EXE` | PKLITE 1.15 | loader / launcher (6.9 KB) |
| `ARMOUR` | PKLITE 1.15 (extra) | the game: ~320 KB image + SHADOW archive (617 KB) |
| `FILM` | PKLITE 1.15 | film player + SHADOW archive with the intro and ending films |
| `PSYG` | LZEXE 0.91 | Psygnosis logo |
| `SOUND.EXE` | LZEXE 0.91 | sound card setup, writes `SOUND.CFG` (1 byte) |
| `RUN.BAT` | - | `sound` then `armour` |

The game is hand-written 8086 assembly (no compiler runtime), ported from the Amiga.

## SHADOW archive

The archive is appended to `ARMOUR` and `FILM`. It's read by the virtual
file-open routine at `0FDF:04D9`, which falls back to a real file on disk
when the name isn't in the archive.

```
header (12 bytes):  u16 count, u16 key, "SHADOW", u16 entry_size (26)
directory:          count * 26 bytes, XOR stream: b ^= k_lo; k_lo += k_hi
entry:              +0 u8 ?, +1 u16 DOS date, +3 u16 DOS time,
                    +5 u32 offset (from archive start), +9 u32 size,
                    +13 char[13] name
```

## Loading a file (`23AA:6A33`)

The loader of every packed resource (src/game/loader.c). The caller sets the name
(`DS:013C`) and the destination (`DS:0134`:`0136`). A file on disk wins: `1000:0E17` is a
plain DOS open, so a loose, LZSS-packed member placed in the game folder replaces the
archive's. Only if that fails does the virtual open `0FDF:04D7` look in the archive. The
first kilobyte goes into the input buffer at `23AA:6AD2`, LZSS unpacks the file, and then
the file is closed and the floppy motor stopped (`1000:0EB0`). The unpacked size is
returned in AX and `DS:BE42`. In the general file buffer (segment `DS:1952`, where 163 of
the 165 loads of a 600M-instruction run land) two zero words follow the data as an end mark.

## The resource cache and pictures (`1000:0F4A`, `1000:0C6A`)

ARMOUR keeps what it has unpacked in EMS, so a screen it returns to doesn't read the
disk again (src/game/cache.c). The table at `DS:0A1E` holds 10-byte entries (id, segment
or FFFFh for EMS, size, EMS handle, pages), ended by FFFFh, with `[0A1C]` pointing past the
last one. The id is the address of the file's descriptor (`[0324]`). The ids at `DS:0466`
are never cached, and nothing is cached without an EMS 3.0+ driver (`1000:109B` sets
`[0B7D]`). In a 600M-instruction VGA run, 4 of 21 cached loads hit. Before reading a floppy,
`1000:1061` waits until the drive answers (INT 13h verify). A load that fails ends the game
(`1000:00D7`). The EMS goes back at exit (`1000:1105`, from 0162).

Pictures (src/game/pictures.c): a descriptor holds the EGA and VGA file names (in segment
17B5) and two words for the video driver. `1000:0C7B` clears the 64 KB picture buffer
(`CS:1300`), loads the file there through the cache, and has the driver unpack it
(`1000:07F8`, slot `CS:0494`, request at `CS:0AF8`). `1000:0CFD` loads the six pictures every
screen uses, and `1000:0D8E` a vehicle's three cockpit pictures.

## LZSS (`23AA:7EEC`)

Every archive member is compressed with LZSS:
- a 4 KB ring buffer, zero-filled, with writing starting at 0xFEE;
- flag bits are read LSB first, and a 1 bit means a literal byte;
- a back-reference is 2 bytes: a 12-bit position and a 4-bit length (plus 3);
- `00 00 00` ends the stream.

## Archive contents (ARMOUR, 334 members)

| ext | count | content |
|---|---|---|
| `.25Z` | 32 | 256 colour pictures and sprite sheets (SPGR, 8 bit planes) |
| `.ENC` (pictures) | 17 | EGA versions of the same screens (4 bit planes), **different artwork** |
| `.C25` / `.C16` | 138 + 138 | 3D objects, 256 colour / EGA variants (docs/formats/OBJECTS.md) |
| `256.ENC`, `EGA.ENC` | 2 | video drivers (raw code, far-call table at +0x22; docs/formats/VIDEO_DRIVER.md) |
| `ADLIB/BLASTER/ROLAND/PROAUDIO.ENC` | 4 | sound drivers (raw code; docs/formats/SOUND.md) |
| `SAMPLES.ENC` | 1 | digitised samples (docs/formats/SOUND.md, tools/samples.py) |
| `ARM_MAP.ENC` | 1 | world map (docs/formats/MAP.md) |
| `CODELIST.ENC` | 1 | copy protection codes (ASCII digits) |

FILM contains: `01..07.ENZ` (intro), `ARMEND.ENZ` (ending) and `FAIL.ENZ` (failure ending).
Its members are LZHUF compressed, not LZSS, and are Autodesk Animator FLI files
(docs/formats/FILM.md). FILM 1 plays FAIL.ENZ, FILM 2 ARMEND.ENZ.

## SPGR pictures

```
"SPGR", u16 8, u16 0x14, u16 0, u32 data_size, u16 image_count, "DATA"
per image: u16 height, u16 width_in_bytes, then per row: all bit planes
           in turn (width_in_bytes each), MSB = leftmost pixel
```
A single EGA `.ENC` picture has no SPGR header, just `u16 height,
u16 width_in_bytes` followed by 4-plane rows.

## Palettes

`set_palette(DS:SI)` (`0000:0735`) calls video driver slot 0x0D (set 256 DAC entries).

| mode | palette | notes |
|---|---|---|
| VGA 256 colour (`[196E]=1`) | `2C65:0662`, 768 bytes | full palette; UI uses 0..119, 3D uses 120..255 |
| 16 colour (EGA art via VGA DAC) | `DS:A295` (DS=2E15), 48 bytes | further 16-colour sets follow (world variants, pointer in `[3E64]`, chosen by `[8C13]`) |
| 3D shading source | `2C65:07CA`, 136 triplets for 120..255 | faded into 8.8 fixed-point copies (`2C65:0D6D`) |
| greyscale variants | `2C65:0A0F` (256 grey entries) and others | derived; purpose TBD |

## Launcher (ARMOUR.EXE) and command line

`ARMOUR.EXE` (PKLITE, then two EXEPACK layers) checks for a 286 and VGA, shows
a menu (keys 1-4, Esc) and runs `psy`, `film` and `armour`. It passes a digit
on the command line, which `ARMOUR` parses at `0000:1376`:

| digit | flags | video driver (`CS:[130C]`) |
|---|---|---|
| 0 | `[196E]=1` (256 colour mode) | 0 = `256.ENC` |
| 1 | `[D067]=1`, `[D068]=1` | 1 = `EGA.ENC` |
| 2 | `[0B9B]=1` | 1 |
| 3 | `[D067]=0`, `[D068]=1` | 1 |

A `#` after the digit is followed by 4 more characters, copied to `DS:195C`.
ARMOUR.EXE's menu names them (docs/formats/PROGRAMS.md): 1 "VGA hi-performance" (EGA
art, with the cockpit's second palette), 2 "EGA 16 colours" (a real EGA card), 3 "VGA
(older cards & LCD)", 0 "VGA 256 colours". The copy protection codes: docs/formats/CODELIST.md.

## 3D objects (.C25 / .C16)

See `docs/formats/OBJECTS.md` (header, vertices, faces, the eight draw-order lists,
colours of both variants, object names and types). The world map `ARM_MAP.ENC` is
described in `docs/formats/MAP.md`.
