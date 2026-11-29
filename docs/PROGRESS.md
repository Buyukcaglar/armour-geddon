# Progress log

## 2026-10-29
- Compared the PCW and retail versions; chose retail (install-dosbox).
- Set up the tooling: Python venv (unicorn, capstone, pillow, numpy), Ghidra 12.2 + JDK 25.
- Unpacked all executables (PKLITE/LZEXE, then EXEPACK layers); imported ARMOUR into Ghidra
  (`build/ghidra`); exported the listing and decompiled C (`tools/ghidra_scripts/ExportAll.java`
  -> `build/export`).
- Decoded the SHADOW archive, LZSS, SPGR pictures and the palettes per graphics mode (see RESOURCES.md).
- `tools/extract_all.py` extracts everything, including 288 PNG pictures.
- **Emulation harness** `tools/emu/pcemu.py`: unicorn plus Python DOS/BIOS/EMS/VGA/PIT/keyboard.
  - PSP at 0x07F0, so the image is at 0x0800 and runtime segment = Ghidra segment - 0x0800 (`PC.seg()`).
  - `tools/emu/run_game.py <mode> <Minsns> <outdir> <keys>` answers the EDEN copy protection
    automatically and saves a PNG on every screen change. It loads the unpacked image.
  - The unicorn access violation after ~190M instructions is fixed by flushing the translation
    cache every 10M instructions (a 400M run completes).
  - Coverage (`AG_COVERAGE=<file>`) records the bytes of every executed block, which exposes code
    that is loaded or modified at run time.
- **Application icon** for all platforms in `assets/icon/` (`tools/make_icons.py`).
- **Static recompiler** (`tools/recomp/`):
  - `discover.py` finds basic blocks from the entry point, Ghidra's functions and emulator coverage.
  - `lift.py` translates every block to C against `src/recomp/rt.h`.
    - Video drivers (256.ENC, EGA.ENC, loaded at Ghidra 4E15) and sound drivers (ADLIB, BLASTER,
      PROAUDIO, ROLAND, loaded at Ghidra 20A8) are lifted as overlays. The dispatcher picks one by
      the signature bytes currently in the buffer.
    - Self-modifying code: the renderer (0800:7B19-8414, 1BAA:5015) and the 256 driver patch
      immediates through `CS:[const]`; such immediates are read from memory at run time.
      The EGA line drawer (0800:8423) patches whole instructions through `CS:[bp+n]`; those are
      lifted in each known form (`VARIANTS`) and chosen by the bytes in memory.
  - About 9,700 blocks plus 2,300 overlay blocks; one unsupported instruction, in dead unpacker code.
- **Native build** (CMake + MSVC/Ninja; generated C stays in `build/`):
  - `src/recomp/rt.c` is the runtime: dispatcher, interrupts, BIOS stubs, string and arithmetic helpers.
  - `src/platform/pc.c` and `vga.c` port pcemu's DOS, BIOS, EMS and VGA.
  - Slice mode reproduces the emulator. `tools/emu/trace_diff.py` compares registers block by block:
    no divergence over the first 3M instructions.
  - Real-time mode: a virtual clock drives the PIT, PIC and VGA beam. The game's timer is a raster
    interrupt that reprograms the PIT per screen band and changes the palette mid-frame. The VGA
    records the DAC per pixel row to reproduce this.
  - `ag_headless` runs deterministically and takes screenshots. 150M instructions take 9 s;
    the Python emulator needs most of an hour for the same.
  - `armour-geddon` is the SDL3 window build (SDL 3.4.18 fetched by CMake): the game runs through
    EDEN, the menus, the credits and the 3D demo in real time.
- **Sound**: AdLib music through ymfm (OPL2, BSD-3-Clause, pinned commit). Ports 0x388/0x389 feed the
  chip on the virtual clock; the SDL build streams it, `AG_WAV=<file>` records it headless.
- Recompiler fixes: `jmp/call word ptr cs:[reg+table]` jump tables are followed (the EGA/VGA
  dispatch at 1BAA:4374); runs of code pointers in driver images seed discovery; overlay
  signatures are 8 bytes (driver variables follow); self-modification patches come from trusted
  discovery only.
- **EGA**: modes 0 (VGA) and 1 (EGA) both run 1.2G instructions in real time (menus, credits,
  3D demo, cockpit) with no missing block.
- **Fallback interpreter** (`src/recomp/interp.c`): when no recompiled block exists, the dispatcher
  executes single instructions until it reaches a block again, and reports the address
  (`[interp] ...`) so coverage can be extended. It uses the same flag helpers as the generated
  code. `AG_INTERP_ONLY=1` interprets everything: its trace is identical to the recompiled code's
  over 3M instructions, and it runs 400M instructions (~13M instructions/s). `AG_STRICT=1` stops at
  a missing block instead.
- **Sound Blaster** (`src/platform/sb.c`): DSP (reset, F2h IRQ test, time constant, 8-bit
  single-cycle DMA, speaker), 8237 DMA registers, OPL at 2x0h/2x8h; IRQ 7 at the end of each
  transfer. With `SOUND.CFG` = 2 the game detects it and plays SAMPLES.ENC through EMS
  (EMS functions 47h/48h added), mixed with the music. SOUND.CFG values: 0 AdLib, 1 AdLib
  Gold, 2 Sound Blaster, 3 Pro Audio Spectrum, 4 Roland, 5 detect, 6 none.
- Real-time timing closer to the hardware: each port access costs ~1 us (ISA bus), an
  iteration of a `loop $` delay loop costs 15 instructions, and PIT channel 2 counts.
  BLASTER.ENC's OPL detection waits only 1000 LOOPs, which fails on fast CPUs (as it does on
  real Pentiums).

- **All three programs** are recompiled: `lift.py --program film|psyg` (seeded from the entry
  and coverage), one `Program` table each, chosen by executable name. The native fallback
  interpreter writes coverage (`AG_COVERAGE`), so new code paths are found without the slow
  Python emulator.
- **Launcher** (`src/launcher.c`): the order of the original `ARMOUR.EXE` (PSYG, FILM 0,
  PSYG, ARMOUR, then FILM 1/2 for an ending), the command tail `" <digit>#"` + far pointer to
  its 10-byte mailbox (kept at 0040:00F0), and `pc_exec`, which starts the next program while
  the screen and the clock carry over. FILM draws in the mode 13h that PSYG leaves set; PSYG
  checks for VGA by reading back the DAC write index (3C8h, now emulated; pcemu too).
  The SDL build runs the whole sequence: logo, intro film (about 47 s), EDEN, game.
- Checked: the ending films FILM 1 (FAIL.ENZ, the failure, ~24 s) and FILM 2 (ARMEND.ENZ, the win, ~11 s) play fully
  recompiled; ARMOUR in modes 2 (standard EGA palette) and 3 (remapped palette) runs 1.2G
  instructions with menus, 3D and high scores and no interpreted code.

- Tools for reading the code: a block profiler (`AG_PROFILE`, summed per function by
  `tools/recomp/profile_funcs.py`), `tools/xref.py` (uses of a constant) and
  `tools/disasm.py`. In the 3D demo the game spends 44% waiting for the next frame and 24%
  in the video driver's retrace wait; the span filler is the busiest real work.
- **Enhanced mode, first version** (docs/RENDERER.md): every filled polygon passes one
  rasterizer; probes (observer natives, `RET_PROBE`) record each one and draw it again at
  the window's resolution per video page, and the VGA model tracks which pixels 2D code
  wrote after it, so the sky, HUD, sprites and cockpit stay as they were. Ctrl+Shift+G in
  the window build; `AG_ENHANCED=<w>x<h>` for headless screenshots. Polygons of the 3D path
  use their clipped 3D points projected without rounding (sub-pixel). EGA works too: its
  off-screen RAM buffer is watched through the runtime's `rt_watch`, frozen at each flip,
  and polygons are dithered as the original does.
  Lines (all through 1000:833A) are redrawn too. EGA's buffer reaches the screen by row
  copies (1000:0705), not at the flips, so the records are kept per copied row.
  Dots (1000:86E1, point objects at 23AA:5E36) and posts (23AA:5E74) are redrawn too.

- Mouse: an INT 33h driver in pc.c; the window build captures the mouse on a click.
- Enhanced mode is on by default and the choice is remembered (settings.ini).
- Enhanced mode checked on the main menu (the model behind the logo: VGA writes now count
  as 2D only where they change a pixel), headquarters, the equipment screen (EGA: a row
  copied again without drawing keeps its frame) and the tank's cockpit, look, external and
  satellite views in VGA and EGA. docs/GAMEPLAY.md records how to get there.
- Real-time PIT: a count loaded by the timer interrupt takes effect at once; the EGA
  cockpit's raster palette split no longer drifts.

- **EGA/VGA switching on the fly** (Ctrl+Shift+V, `src/game/modeswitch.c`). Every DOS
  block lies at the same segment in both modes (`alloc_plan.c`). The first switch to a mode
  starts that version on a machine of its own up to its first menu frame (the window build
  parks the running machine meanwhile; no child process, so it works on iOS too) and keeps
  it. A switch copies from it the memory the mode sets up at start (`mode_map.c`, 632
  ranges found by `tools/mode_map.py`), its EMS file cache and its video mode, then sends the
  game back to the start of the screen it is on (each screen resets the stack first), so it
  loads that screen's files again in the new mode. In a vehicle it boards the vehicle again
  (loads the cockpit, sets the EGA raster split). Checked: main menu, HQ, equipment and the
  tank's cockpit both ways, with enhanced mode on; the game's state (time, selections,
  vehicle) is kept.
  Switch matrix (headless `S`/`G` script keys): title, HQ, misc, R&D, intelligence,
  equipment, stores and the tank's cockpit, each started in VGA or EGA, original or
  enhanced, then the graphics switch, the enhanced toggle, both, and the graphics switch
  there and back, against each final state started natively (160 runs), plus switching
  while driving. Fixed from it: EGA lines (self-modifying line drawer), EGA enhanced
  records per page and per copied part, VGA latch copies carrying the enhanced records,
  stale shapes after a screen change.

- **Vehicle controls found** (docs/GAMEPLAY.md): S engine, = / - throttle, arrows as the
  stick in keyboard control (the default), Ctrl/Tab gun elevation. The tank drives off the
  base, the fighter takes off and climbs, the helicopter lifts off, in VGA and EGA with
  enhanced mode. `ag_headless` scripts take E0-prefixed keys (`d150` = down arrow).

- **Runs from the original game folder**: PSYG, FILM and ARMOUR load as shipped (LZEXE,
  PKLITE, EXEPACK); `rt_interpret_until` runs their unpacking code up to the entry known
  from the unpacked files, then the machine is set up as for the unpacked program (the
  images match byte for byte). A missing SOUND.CFG is written for the Sound Blaster.
- **Windows package**: GUI executable (no console), static MSVC runtime and SDL, zip with
  `docs/PLAYING.txt` (`--target package`). Copied into the game folder it starts with no
  arguments; the mode played last is remembered.
- **Portability check before the Mac**: a clang build (LLVM 23 here, the GNU-style driver
  as on macOS) compiles everything, the generated code included, with no warnings beyond
  -Wall's defaults, and runs identically to the MSVC build: same memory after 260M
  instructions of menus and driving, same 50 screenshots including enhanced mode.

- **Readable C, first game routine**: the vehicle controls (0800:3DD6: throttle, turn,
  stick or cockpit pointer from keyboard, joystick or mouse, fire button) are hand-written
  C in `src/game/controls.c`, with every register and flag left as the original leaves
  them. `AG_VERIFY=read_controls` (with `AG_VERIFY_CALLS=100000`) found no difference over
  the fighter's take-off (VGA) and the tank driven with the arrows, Shift+throttle, the
  turn keys and fire (EGA). Mouse control (M in the vehicle) moving the pointer matched as well; its stick branch did not run.

- **FILM's intro music plays**: the sound drivers FILM loads to 0D2F are lifted as
  overlays (the stub's own blocks ran before), and programs start with interrupts enabled
  as under DOS (FILM probes the Sound Blaster's IRQ before any STI). Recorded through the
  launcher with AdLib and Sound Blaster.
- **Formats documented** (docs/formats/): 3D objects, the world map, the video and sound
  drivers, SAMPLES.ENC, the films (LZHUF-packed FLI), the copy protection codes, the
  programs; tools objview, mapview, samples, enzview, codelist.

- **Roland LAPC-I / MT-32**: an MPU-401 at 330h (UART mode) with Munt's mt32emu behind
  it, on the virtual clock and mixed into the same stream; ROMs supplied by the player
  (CM-32L preferred, MT-32 accepted). With SOUND.CFG = 4 the intro's music and the
  game's effects play; the driver's 45 SysEx messages (reset, patches, 256-byte timbre
  uploads) and its notes are parsed as sent (`AG_MT32_LOG`). The MSVC and clang builds
  give the same output. Each machine of the EGA/VGA switch has its own synth. Checked by
  ear (2026-10-29): sounds right.

## 2026-10-30
- **Endings**: the win (a neutron bomb on the enemy keep), the loss (the counter at
  [C18E] reaching 80 %) and the WINANIM / LOSEANIM test codes (PROGRAMS.md). Both films
  play through the launcher, also with an EGA card (digit 2); the endings are silent.
- **Intro music with the film**: FILM's unpacking (0800:04D1) runs as a native that takes
  no emulated time (src/game/film.c, `rt_run_original`), so the song starts with the first
  frame, as in DOSBox, and not over the Psygnosis logo.
- **Fix of an original bug, in both modes**: gun emplacements and plane launchers no
  longer fall silent after 125 units (the launch count wrapped; src/game/fixes.c,
  MAP.md "A launch-limit bug"). Tested in VGA and EGA, original and enhanced.
- **DOS / BIOS gaps closed**: COM1/COM2 answer as ports with nothing plugged in (the link
  code saw FFh before), int 11h (equipment) and int 21h AH=58h (allocation strategy).
  Launcher runs now log no unhandled calls.
- **Research closed**: song 1 is the intro's music (WAVs per driver), the sound object
  types and effect events, map north, the target descriptor fields, wrecks and landings,
  the visibility test and scale shift, the video driver's slots 06h, 18h, 21h..25h and its
  B800h, the score in the mailbox, TRAINING MODE ([3D46]) and the MISC mode field,
  helicopter yaw (, and .), the int 24h handler segment. Every "Open questions" list in
  docs/formats is empty.
- Headless test keys `P<n>` (request a song) and `W<offset>=<word>` (write ARMOUR's DS).

- **macOS build** (Mac mini M4, macOS 26, Apple clang): the sources build unchanged
  (no errors or warnings), arm64. CMake changes: SDL 3 always fetched and static on
  Apple (a Homebrew SDL made the app depend on /opt/homebrew), bundle name, identifier
  and version in Info.plist, the version in `project()`. `extract_all.py` now writes
  `build/unpacked/dosbox`, where the lifter and the other tools read. Checked:
  `AG_VERIFY=all` (read_controls, lzss_decompress match), runs are deterministic, VGA
  reaches the 3D demo and EGA the HQ menu headless (600M instructions, 0.1M of them
  interpreted after lifting with coverage from the native build), the window build plays
  the logo and the intro full screen at 2560x1600 in original and enhanced mode, the
  CPack zip holds the .app with mt32emu in Contents/Frameworks.
  `tools/emu/trace_diff.py` no longer lines up with the native build from block 0: the
  native start sets IF and calls 17AE:0046 (int 24h vector) where the emulator doesn't;
  not Mac-specific.
- **Readable C: the packed-file loader** (1BAA:6A33, src/game/loader.c), the routine
  every resource goes through: disk first, then the archive, LZSS, close, motor off, the
  end mark in the file buffer. Its calls (0800:0E17/0EB0 through the 0800:E265 far
  bridge, 17DF:04D7, LZSS) go through the new `rt_call`, which uses a callee's native if
  it has one and the original otherwise; a nested native doesn't start a second
  comparison while one runs (verify_native's buffers hold one). `AG_VERIFY=load_packed`
  matches in VGA and EGA, from the archive and with loose packed members in the folder
  (build/game_loose: ARM_MAP.ENC, CODELIST.ENC, the drivers, pictures);
  `AG_VERIFY=lzss_decompress` still matches on its own.
- **Readable C: the plain file layer** (0800:0DE0..0EC4, src/game/files.c): load, save,
  create, open, write, read, close and the floppy motor, with the error codes in [0B62]
  (1 open, 2 read, 3 close, 4 create, 5 write). The loader now does the 0800:E265 bridge's
  `call ax` itself, so its open and motor-off reach these natives. All eight match:
  loading from the archive and loose files, and a scripted SAVE GAME / LOAD GAME round
  trip (below) for create, write, read and close.
- **Saved games can be loaded** (all platforms): INT 21h AH=4Eh/4Fh (find first/next)
  always answered "no more files", so the LOAD GAME list was empty and a save could
  never be loaded back. pc.c now searches the game folder (sorted, 8.3 names, upper
  case), keeping the search in the DTA's reserved bytes as DOS does.
- **Verification with files**: the state restored between the original's run and the
  native's now closes the files the original opened and reopens the ones it closed
  (pc_state_load), so handle numbers repeat; before, `file_open` mismatched by one.
  The host path of each handle is kept, and parked with the machine on an EGA/VGA switch.
- Headless test scripts, for the record: the switch (`S`) happens only with
  `AG_REALTIME` set; save to TEST.SAV from a running game and load it back from STAND-BY:

      20:31,90:M98/27,92:b1,93:b0,110:M15/5,112:b1,113:b0,125:M230/52,127:b1,128:b0,145:M70/170,147:b1,148:b0,165:14,167:12,169:1F,171:14,175:1C,190:M70/170,192:b1,193:b0
      20:31,90:M225/24,92:b1,93:b0,110:M70/170,112:b1,113:b0,130:M80/27,132:b1,133:b0,145:M70/170,147:b1,148:b0
- **Readable C: the resource cache and picture loading** (src/game/cache.c,
  src/game/pictures.c; 0800:0C6A..0DDF, 0F1E, 0F4A..113D): 15 routines. All match:
  VGA and EGA, loose files, a tank's cockpit art, cache hits from EMS, and the exit
  (WINANIM, for cache_free). A native whose callee doesn't return (cached_load ending
  the game at 0800:00D7) stops there too.
- **Verification with EMS**: the restored state now frees EMS handles the original
  allocated and allocates the ones it freed again (blank), as for files.
- **Readable C: start-up helpers** (src/game/hardware.c): the screen row tables
  (0800:0EC5), the floppy count from INT 11h (1042) and the mouse reset (113E) match.
  Left as recompiled: 0F2D (no callers) and 0F31 ("Not enough memory", not reachable in
  a test). Rule kept since: a native must not cover a probed address (natives.c), or the
  probe would never fire.
- **Readable C: the fire buttons** (src/game/buttons.c, 0800:1156..11DF): joystick and
  mouse buttons into [0B8A]/[0B8C]/[0B8E]. 11E0 (wait until released) stays recompiled:
  a native's own C runs without interrupts, so a wait loop must not be one. The verification state
  now includes the mouse (function 5 clears the press counts it reports).
  `tools/test/regress.sh` runs the whole regression (all natives verified in VGA, EGA and
  into a tank, determinism, the EGA/VGA switch, loading a save).
- **Readable C: the pointer** (src/game/pointer.c, 0800:123E..12E5): moving it by the
  mouse's motion within the screen, and the click-region hit test every screen uses
  (12 callers). Verified with moves past both edges in VGA and EGA.
- **Readable C: the video-driver wrappers** (src/game/driver.c, 0800:0514..081A): 34
  wrappers that set a driver slot's registers from the game's variables and call it
  (print, page copies and flips, the pointer, sprites, the cockpit's compass, bars and
  readouts, radar static). All verified in VGA or EGA (the cockpit ones on the tank,
  fighter and helicopter routes). Left as recompiled: the retrace and palette waits
  (074C, 0735), the probed ones (0661, 0705, 07BB, 07CB..07F1), and 0815 (the border
  colour, only called by a bordered message no test reaches). The verification state now
  includes DOS memory blocks (slot 1Ah allocates the pointer's save buffers).
- **Interrupts inside natives**: a native that runs the original through `rt_call` (a
  picture load is about 14M instructions) used to hold back the timer until it returned,
  so the game ran late against the clock (and against headless scripts: loading a save
  stopped working). `rt_run_original` now delivers interrupts and calls the platform's
  `rt_deadline_hook` when the current slice ends (pc.c in real time, a tick per slice in
  headless), as the original would see them. Comparisons still run without interrupts,
  which moves the game against a script, so regress.sh checks the load without
  verification and the verification on the same route separately. `AG_SKIP=<names>`
  turns natives off, to bisect.
- **Readable C: text** (src/game/text.c): the 8x8-font printer (0800:344A) and the
  small-font one (454A, 4552, and the colour byte 4653), with their control bytes for
  moves, new lines, positions, numbers and colours; also 12A3 (hide the pointer and
  flip, twice) and 09F7 (the palette-done flag). `tools/test/verify_routes.sh <names>`
  verifies natives on six routes in both modes.
- **Readable C: start-up memory and messages** (src/game/console.c, 0800:02CC..033B):
  allocating BX bytes (the "Not enough memory" exit if DOS has none), and printing a
  string at SS:BP to the text screen, or through the video driver once in graphics.
- **Readable C: sound requests** (src/game/sound.c): loading and starting the sound
  driver (0800:16A2), its service call (1679), and effect requests (16F0 and the
  helpers 3547..3556). The effect helpers reached only by a weapon lock or damage stay
  recompiled. verify_routes.sh gained a route that fires the tank's weapons.
- **Readable C: equipment records and input state** (src/game/equipment.c): item and
  vehicle record pointers (0800:364A, 3658) and the stores screen's item details
  (3666); the fresh-press latch (3B9E, buttons.c) and stick steering off/on (3D09,
  3D15, pointer.c). verify_routes.sh gained the stores screen (tab at 212, 5).
- **Readable C: screen helpers** (src/game/screens.c): the 3D projection presets
  (0800:170C, 1714, 172E), showing a picture unless it is already up (2006), the item
  sprite (3AB1) and 4545; clearing vehicle records (40C4, equipment.c) and the control
  mode from the menu setting (44E1, 44F6, controls.c).
- **Readable C: vector maths** (src/game/vector.c): the 3x3 fixed-point matrix times
  the working vector at DS:22CC (0800:62A1, DE4E, and transposed DF02), and
  normalising it by its largest component (5F3F, 67A5), reducing it with a fourth value
  (6134), the z axis (DEA9), and building rotation matrices from angles (1B19, 193D,
  DFDA). Each checked over 1000 calls per route.
- **Readable C: the object list's pending calls** (src/game/objects.c, 0800:573C,
  574C, 5F08) and the signed 32-bit division (D61C, vector.c).
- **Readable C: the mission clock** (src/game/clock.c, 0800:3FD1): the "DD HH:MM"
  text at DS:8C14 counted on each minute, with the hour and day steps. Verified with
  the clock set to 23:59 (`W8C13=3935,W8C10=3332`), which rolls over to the next day.
- **Readable C: the time of day's colours** (src/game/daylight.c, 0800:5325..54CB):
  the hour's day and night colour sets, the dawn and dusk steps by the minute, the set
  in use for the player's vehicle, the sky index, and the per-frame sky update and
  flash flag.

- **Readable C: calls into the loader segment** (src/game/bridges.c): the far calls
  from 0800 into 1BAA (E24E, E254, E25A, E454, CCD3, FA5D, FA93, FA99, FAA5, FAAB,
  FAE0; the rest of FA63..FA9F is reached by no test and stays recompiled) and the far
  callers' bridges through [B4A8] and BP (E260, E268); the y/z matrix products and
  clip interpolation (6998, 6A33, 72D7, vector.c); limiting and easing a rate
  (D23C); the key still held (B252, controls.c); the two spare vehicle records at
  DS:FD70 (FAB2, FACC, FAD7, equipment.c).
  The bridge through AX (E265) stays recompiled: the loader enters game code through
  it that runs a whole screen before returning, and as a native that ran nested, out
  of reach of the main loop, so the demo hung (found by switching the natives on one
  at a time with `AG_SKIP`).

- **Readable C: projecting a clipped point** (0800:732F, vector.c): x * [1B44] / z and
  y * [1B46] / z about the view's centre, clamped to its edges; with the keyboard
  handler's removal (01DF, console.c), the block at DS:D73A (F846, FA54, equipment.c)
  and the loader call F83E.

- **Readable C: turning towards an angle and two-digit readouts**: A185 (vector.c)
  turns an angle towards another by an eighth of the shorter way round, snapping
  when close; B912 (driver.c) draws a number below 100 as two digits of the compass
  art through the sprite slot.

- **Readable C: clipping to the view** (src/game/clip.c, 0800:6FD4, 6EC9, 70DA, 71CD):
  the four passes of 73C9 against x = z, x = -z, y = z and y = -z, one routine with
  the side as a parameter; together the hottest code left after the fillers. Checked
  over 1000 calls each per route. `AG_VERIFY_TIME=1` now also reports natives whose
  instruction count differs from the original's (the clock in real-time mode runs on
  it); the passes and the other natives of 2026-11-03 match exactly, and alloc_bytes
  (02CC) was one short. Older natives that still differ: read_controls, print_string,
  sound_load, load_packed, ems_detect.

## 2026-11-12
- **iOS** (iPhone and iPad, iOS 15+): CMake makes an Xcode project (`-G Xcode
  -DCMAKE_SYSTEM_NAME=iOS`, see README); SDL3 and mt32emu static, the icon as an asset
  catalog, `src/platform/ios/Info.plist.in` (landscape, full screen, file sharing). The
  game folder is the app's Documents folder (or a folder in it), filled through the
  Files app or the Finder. Checked in the simulator (iPad Air 11", iPhone 18 Pro): the
  logo, the intro and the game run, at the screen's resolution in enhanced mode.
- **Touch controls** (`src/touch_sdl.c`): the finger moves ARMOUR's pointer ([0B90],
  [0B92]) to itself through mouse motion, then holds the left button; on-screen
  buttons for the vehicle's keys, beside the picture (the picture shrinks between them
  on a 4:3 tablet, KEYS hides them). Checked on the Mac with the new `AG_SCRIPT`
  finger actions (T, D, U): from the main menu into the tank's cockpit by taps and a
  drag only. Real fingers on a device are still to be tried.
- `pc_mouse_idle()` (pc.c): whether the program has read the last motion.
- The regression (`tools/test/regress.sh`) passes unchanged.
- **Android project** (`src/platform/android`, see README): SDL's activity and Java
  classes, the icon's mipmaps, CMake building the game as libmain.so with SDL3 and
  mt32emu shared; the game folder is the app's external files folder. Not built yet:
  JDK 21 and the SDK command-line tools are installed (Homebrew), but the SDK's
  licences have to be accepted by the user before the NDK and platform can be fetched.

- **Controllers** (`src/gamepad_sdl.c`): any SDL gamepad as keys and the mouse (README);
  keyboards on iOS through SDL as on the desktop. The first key or pad button hides the
  touch buttons. Not tried with a real pad yet.
- **build/cmake** builds again with Make: `make` is taken through /Applications/Xcode.app
  (the real path, on "External Apps", has a space that broke the recursive make).
- Installed on an iPhone 17 Pro Max (signed for the development team, `devicectl`
  install and copy, see README): it starts.
- **Lines in standard mode** (all platforms, not only iOS): with enhanced mode off and
  the real-time clock, 3D models were missing and the HQ map was drawn in white
  staircases. The VGA line drawer (0800:83A0..8422) is reached only through a jump
  table (`jmp cs:[bx-7C64h]`, 8396), so `code_patches` (lift.py) did not count it as
  code and compiled the slope (83D2) and colours (83E2, 841C) its caller writes into it
  as their first values, 1234h and FFh (steep lines wobbled, shallow ones lost their
  colour). The patchable code now includes every discovered block; writers found only
  through jump tables (the drawer's own setup at 83EB, the routine at 7B08) may patch
  only immediate operands. The regression's load script starts 6 s later: the credits'
  3D ships, drawn properly, take longer. Enhanced mode had hidden
  it by redrawing the 3D itself. Checked headless (real-time, VGA, HQ) and on the
  iPhone; also `vga_port_in` reads back the sequencer, graphics and CRTC index
  registers. iOS: `UIApplicationSupportsIndirectInputEvents` for a paired mouse.
- **HD switch on a phone**: the touch buttons keep to the window's safe area (the HD
  button was in the iPhone's rounded corner), HD is lit while enhanced mode is on and
  each switch shows "HD ON" / "HD OFF"; a controller switches it with Back + Start or
  Share / the touchpad. The `AG_SCRIPT` finger actions now reach the HD and VGA buttons,
  and P captures the buttons too. Checked on the iPhone: HD's button turns it off and on.
- **Models in enhanced mode** (all platforms): the aircraft, vehicles and buildings of
  the 3D view (the attract demo, the game) were missing with HD on. A native that draws
  an object runs the original polygon routine through `step_original` (rt.c), which
  skipped the probes, so enhanced mode never saw those polygons while their pixels still
  counted as 3D, and the ground behind showed instead. Probes now run there too (not
  while AG_VERIFY compares, where the original runs twice). Checked headless and on the
  iPhone; the regression passes.

## 2026-11-15
- **The game built in** (Windows): ARMOUR, FILM and PSYG of the 1992 retail install are
  compiled into the executable (`cmake/embed_game.cmake` writes `game_files.c`;
  `AG_GAME_FILES` names the folder, empty builds without them). The emulated DOS's
  files go through `src/platform/gamefiles.c`: a file in the game directory comes
  first, else the built-in one is read from memory; one the game writes to is copied
  to the game directory first; find-first lists both. Without arguments the game
  directory is `Game` in the preference directory (on iOS/Android the documents
  folder), where saved games and SOUND.CFG go. ARMOUR.EXE, SOUND.EXE and RUN.BAT are not
  shipped. Checked: a run from an empty folder gives the same frames and DOS calls as
  one from the install; saving to TEST.SAV and loading it back, and the EGA/VGA switch
  both ways, from an empty folder; the window build started alone reaches the joystick
  question; the regression passes, the load test too now that build/game has TEST.SAV.
- Lifting ARMOUR with `build/coverage_vga.txt` as well (an old coverage file) lifts
  0800:606C, which is self-modified, as unsupported, and the game stops there
  ("unsupported instruction #8") on the way to the save screen. The coverage files to
  lift with are `cov_v0.txt` and `cov_e1.txt`, as in the README.

### Next (on the Mac mini)
The Windows side is complete. What follows is done on the Mac mini M4:
1. Android from the same sources (CMake, SDL3, mt32emu); macOS and iOS are done.
2. Readable C, function by function: the controls and LZSS are done, each new one checked
   with `AG_VERIFY`. Routines the mode switch or enhanced mode probe (0800:11FE, the
   rasterizers) need their probes moved into the C first.
3. At the very end: a mission played through by a person, with enhanced mode, in both
   graphics modes.

Not planned: Pro Audio Spectrum (the same FM effects and engine samples as the Sound
Blaster); AdLib Gold's driver is not in any release.

## 2026-11-28
- **Repositories split**: the private one is now `armour-geddon-dev` (everything, with
  `_references/` and, new, `gen/`: the recompiled programs and the coverage lists they were
  lifted with; CMake uses `gen/recomp` when `build/recomp` has none). The new public
  `armour-geddon` has the same without the game and what is derived from it
  (`tools/export_public.sh`; its README, `.gitignore`, screenshots and installer workflow
  are in `public/`). First public release v1.0: `armour-geddon-Windows.zip`, built by
  `tools/build_release.cmd` without the game built in.
- **Launcher support**, as in the other recompilation projects: `recomplauncher.json`
  (RecompLauncher: game folder checked for ARMOUR, `--game-dir`, settings for full screen,
  graphics mode, enhanced mode, the saves folder, exit codes), `launcher/launcher.json` and
  `launcher/setup.ps1` (sp00nznet's recomp-launcher; the installer is built by the public
  repository's workflow on each `v*` tag). New options `--game-dir DIR`, `--fullscreen`,
  `--mode N`, `--enhanced on|off`; exit code 1 when the game is not found, 3 on a run-time
  error (SIGABRT). With `--game-dir` or a folder chosen at the first start, the player's
  folder is only read: its files are loaded like built-in ones (`game_files_load_dir`) and
  the game writes to `Save` next to the program (else `Game` in the preference directory);
  the player's own SOUND.CFG and saved games are seen. Checked with the release zip: a
  missing folder ends with exit code 1; a run from a copy of the install reaches the
  menus, a heavy tank, the enhanced-mode toggle and the EGA switch, and leaves the copy
  byte-identical.
- `AG_SCRIPT` in the window build takes `M<x>/<y>` and `b<n>` (the mouse, as ag_headless);
  `tools/winshot.ps1` takes the README's screenshots with the window's frame.
- **Window menu, About box, aspect and scanlines** (as in Civ64, the user's Civilization
  port): the system menu has Full screen, Enhanced 3D view, 16-colour EGA version, "4:3
  aspect ratio for 320 x 200 screens", "CRT scanlines" and "About Armour-Geddon 64bit..."
  (`src/platform/win/host_win.c`: the SDL window subclassed, commands queued for the main
  loop; light or dark as the system). The About box is Civ64's: icon, credit lines, the
  repository's link, the MIT licence and the licences of SDL 3 (zlib), ymfm (BSD-3) and
  mt32emu (its authors and the LGPL 2.1), from RCDATA 3..6 that `licenses.rc` (generated by
  CMake, with the version block, 1.0) embeds. The aspect ratio off shows 320x200 with
  square pixels (16:10; the enhanced mode renders at that size). The scanlines are Civ64's
  `crt.c` (DOSBox Pure's CRT shader, "only scanlines", normal gaps, sharpest), ported to
  `src/crt.c`: per output row a scan weight in linear light and the shader's tonal curve,
  400 double-scanned lines spaced as over the full-screen picture's height, the two-row
  grid where the period has no clear gap; in the original mode the 320x200 frame is scaled
  on the CPU first (nearest). Options `--aspect on|off`, `--scanlines on|off`; settings
  `aspect=`, `crt=`; AG_SCRIPT actions `A`, `C`. Checked in the window: the menu's items,
  the About box opened by its command and closed by OK, the film and a heavy tank with the
  scanlines in 4:3 and 16:10, enhanced and original.
- **No installer**: the release has one file per platform (`armour-geddon-Windows.zip`),
  nothing else. The installer workflow (`ArmourGeddon-Installer-windows-x64.exe`,
  `SHA256SUMS.txt` on each `v*` tag) is removed and its files are off the v1.0 release;
  sp00nznet's recomp-launcher still works from a checkout (`launcher/setup.ps1`, which checks
  the download against the digest GitHub lists for it).
