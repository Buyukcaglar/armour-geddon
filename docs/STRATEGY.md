# Decompilation strategy

ARMOUR is ~320 KB of hand-written 8086/286 assembly. It doesn't follow compiler
calling conventions, keeps variables in code segments, passes arguments in
registers, and calls the video driver through far-pointer tables. Ghidra's
decompiler alone gives poor C for this kind of code. The plan has three layers,
each verified against the original running in the emulator.

## 1. Ground truth: the emulation harness (`tools/emu`)
- The original game runs unmodified under unicorn with Python DOS/BIOS/EMS/VGA/timer/keyboard.
- It provides screenshots, palette and memory snapshots, and **coverage**: every
  executed instruction address, which completes static control-flow discovery.
- Later it will run single original routines with given inputs, so they can be
  compared against the C versions (differential testing).

## 2. Faithful C: static recompilation
- A lifter translates every reachable instruction into portable C that operates
  on an explicit CPU state (registers, flags) and a 1 MB memory array, so it
  behaves exactly like the original.
- Code is found by Ghidra analysis plus emulator coverage. Indirect jumps and
  calls go through a dispatch table of all known entry addresses.
- DOS/BIOS/VGA/ports are provided by a C platform layer (the same model as
  `pcemu.py`) on top of SDL2. This gives a **running native port early** and
  makes the game buildable on Windows and macOS from the same source.

## 3. Readable C: function-by-function rewrite
- Each lifted function is replaced by hand-annotated, idiomatic C with named
  structures, documented in place.
- Every rewritten function is checked against the lifted version (same inputs,
  same memory and register effects) before the lifted one is removed.
- Order: data and resource loading → 2D UI → game logic → the 3D pipeline.

## Graphics modes and Enhanced mode
- Both original graphics modes are kept: VGA 256 colour (`256.ENC` + .25Z/.C25)
  and 16 colour (`EGA.ENC` + .ENC/.C16), switchable on the fly.
- The two video drivers are game code too: they're recompiled/rewritten the same way.
- **Enhanced mode** needs the 3D pipeline in readable C first. The renderer is then
  split into transform/clip (kept, in higher precision) and rasterisation (replaced
  by a native-resolution rasteriser). The 2D UI stays at 320x200 and is scaled.
- Ctrl+Shift+G toggles Original/Enhanced; mode state lives in the platform layer.
