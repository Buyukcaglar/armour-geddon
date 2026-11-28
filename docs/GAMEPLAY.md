# Playing (and test-driving) the game

What has been worked out so far from the code, for testing the port. Coordinates are
the game's pointer position in 320x200 pixels ([DS:0B90], [DS:0B92]).

## Input

- The menus need the mouse: the pointer moves only by mouse motion (INT 33h AX=0Bh,
  1000:11FE). In the window build, click into the window to capture the mouse,
  Ctrl+Shift+M releases it. The control setting on the main menu ("AUTO KEY") picks
  the mouse when a driver is present ([3728] = 3).
- Buttons: left = [0B8A], right = [0B8C], middle = [0B8E]; 1000:3D24 turns them into
  [3BAA] (bit 1 left, bit 0 right). 1000:3B9E waits for a release before the next click.
- A screen's click regions are a table at [0B98] of (y, x, height, width) words ended by
  FFFF; 1000:12AC finds the region under the pointer and the screen's code jumps
  through its own handler table (1000:3577).
- Keys during play go through 1000:B266 with the table at [AE6C] (one handler per scan
  code). The keyboard ISR (1000:01FF) maps E0-prefixed arrows to codes 5C..5F.

## From the main menu into a vehicle

1. Main menu: answer N to "use analogue joystick?", then "start single" (98, 27). The
   "training mode" button (28, 34) toggles ON/OFF.
2. Headquarters: the tabs along the top are misc, r+d, intel, equip (165, 5), stores (212, 5),
   headquarters.
3. Equipment: the "accessory graphic" box (208..305, 109..174) shows the vehicle or
   weapon in stock (arrows at (206, 88) and (271, 88) choose; the number is the stock).
   Drag it (hold the left button) into the "vehicle graphic" box (0..155, 113..178): the
   vehicle goes into the selected roster slot (slots at (48/96, 32/56/80)), and the
   accessory box then offers weapons for it (shells for the heavy tank).
4. "pilot vehicle" (240, 45) puts you in the vehicle's cockpit.

## Winning and losing

The game is won by dropping a neutron bomb (the NEUTRON BOMB store item) on the enemy
keep, map cell x 17, z 16; it is lost when the percentage counter reaches 80 %. To see
the endings without playing: MISC, "init/hardware", then type WINANIM (winning film) or
LOSEANIM (failure film) on the "CHOOSE...." screen. Details in formats/PROGRAMS.md, "How a
game ends".

## In the vehicle

| Key | Effect |
|---|---|
| keypad 7 8 9 4 5 6 1 2 3 | look in that direction from the cockpit |
| keypad 0 | satellite view |
| keypad . (Del) | external view |
| 1..9 | select a navigation beacon (shown on the dashboard) |
| F1..F6 | switch to roster vehicle 1..6 (an empty slot returns to the equipment screen) |

| S | engine on/off (toggles bit 7 of the vehicle's word 10h; the vehicle leaves the lift once it runs) |
| = / - | throttle up / down while held ([22E8] by 4; with Shift, straight to the vehicle's limit); a helicopter's collective |
| arrows | stick (keyboard control): down pulls the nose up, up pushes it down, left/right turn |
| , / . | helicopter yaw (tail rotor) while held: [B0B4] = +8 / -8 (0800:3E3A), copied each tick to [B0C4] (0800:CC64); the helicopter handler (0800:CD80) adds it to the heading +56, less the speed, abs(+2A) >> 5, so it turns on the spot and not at all from speed 100h (0800:CEC9). In a link game the state goes to the other machine (message 5 / 45h / 85h, 0800:95AD) |
| Ctrl / Tab | gun elevation up / down ([vehicle+3Ah] by 8, 1000:C931 / C956; Caps Lock as Ctrl) |
| Enter | fire the chosen weapon (keyboard control: [3BAA] bit 1, as the left mouse button; 1000:CC83). Without a weapon chosen it only clicks |
| Space | as the right mouse button ([3BAA] bit 0) |
| Q A Z | choose weapon slot 0, 1, 2 (1000:B991): needed before firing |
| M | mouse control ([3728] = 3, 1000:CBE2): the mouse moves the cockpit pointer |
| K | keyboard control (1000:CBF6; mouse control instead if the stick-steering flag [3C02] is clear and Shift is not held) |
| Shift+Ins | sets the stick-steering flag [3C02] (1000:BBC0, 3D15; from the code, did not take effect in a test) |
| L | for aircraft (vehicle type 203h, 1000:C3BB; from the code, not tried) |

The keyboard ISR keeps a held-key table at [0B9D + scan code] (E0 arrows as 5C..5F);
1000:3DD6 reads it once per frame. How the stick is read depends on the control setting
[3728] (the "control" button on the main menu): 0 keyboard (arrows), 1 joystick, 3 mouse
(the pointer position is the stick, centre 160, 100; the left button fires, 1000:3F31). The default
"AUTO KEY" gives 0; M and K in the vehicle change it. The routine is hand-written C now:
`src/game/controls.c`.

Weapons: drag the ammunition (e.g. shells, after the tank) from the accessory box onto
the vehicle box in the equipment screen. In the vehicle's record ([3D4A]) word 60h is the
chosen slot, and the slots start at 64h: type (24h shells), count. Checked: Q then Enter
three times takes the tank's shells from 60 to 57.

Checked: the tank drives off the base (S, then =, about 60-80 mph); the fighter takes off
with = held and the down arrow from about 130 mph (steering without stick back runs it off
the runway: "undercarriage collapses"); the helicopter climbs straight up on the throttle.
VGA and EGA, with enhanced mode.

## Test scripts

Saving and loading go through the plain file layer (src/game/files.c): SAVE GAME asks for a
name and writes `<name>.SAV` (61 KB) into the game folder; LOAD GAME lists the `.SAV` files
there (INT 21h find first/next) and needs STAND-BY (no game running).

`ag_headless` key scripts take `M<x>/<y>` (move the pointer there), `b1`/`b0` (left
button down/up), `d<sc>`/`u<sc>` (hold/release a key; `d150` = E0 50, the down arrow), `S`
(switch EGA/VGA), `G` (enhanced mode on/off; `0:G` starts in original mode) and `P<n>`
(ask the sound driver for song n; song 1 is the intro's music, which ARMOUR never starts; `AG_WAV=<file>`
records it), `W<offset>=<word>` (write a word in ARMOUR's DS, hex: e.g. the player vehicle's position, DS:2308 +2/+4 x, +A/+C z, +16 cell). With
`AG_ENHANCED` set, the last picture is also written as `final_hd.bmp`. From the menu to the tank cockpit:

    20:31,90:M98/27,92:b1,93:b0,120:M165/5,122:b1,123:b0,135:M256/140,140:b1,145:M70/145,150:b0,160:M240/45,162:b1,163:b0

Equipment: each click on the accessory box's right arrow (271, 88) goes to the next vehicle:
heavy tank, bomber (none in stock at the start), fighter, helicopter. The fighter, then
engine, throttle and stick back:

    20:31,90:M98/27,92:b1,93:b0,120:M165/5,122:b1,123:b0,135:M271/88,140:b1,141:b0,148:b1,149:b0,156:b1,157:b0,164:b1,165:b0,172:M256/140,175:b1,180:M70/145,185:b0,195:M240/45,197:b1,198:b0,230:d1F,232:u1F,240:d0D,285:d150,300:u150,330:u0D

One click more (166:b1,167:b0) gives the helicopter.
