#!/bin/sh
# Switch matrix: per screen, start in VGA/EGA x original/enhanced, then S (graphics),
# G (enhanced), SG (both), SS (graphics there and back); plus each state native.
# Each run's last picture is <outroot>/<screen>/<mode><enhanced>_<action>/final_hd.bmp;
# tools/test/switch_sheet.py <outroot> <screen> puts them side by side.
# usage: tools/test/switch_matrix.sh <game dir> <outroot> [screen names...]
# The game dir needs SOUND.CFG = 0 (no sound) for speed.
G=$1; R=$2; shift 2
H=$(dirname "$0")/../../build/cmake/ag_headless.exe
BASE="20:31,90:M98/27,92:b1,93:b0"
# name|script up to the screen|action time|end
SCREENS="
title|20:31|60|110
hq|$BASE|120|170
misc|$BASE,120:M23/5,122:b1,123:b0|150|200
rnd|$BASE,120:M70/5,122:b1,123:b0|150|200
intel|$BASE,120:M120/5,122:b1,123:b0|150|200
equip|$BASE,120:M165/5,122:b1,123:b0|150|200
stores|$BASE,120:M215/5,122:b1,123:b0|150|200
tank|$BASE,120:M165/5,122:b1,123:b0,135:M256/140,140:b1,145:M70/145,150:b0,160:M240/45,162:b1,163:b0|230|280
"
mkdir -p $R
echo "$SCREENS" | while IFS='|' read name s at end; do
  [ -z "$name" ] && continue
  if [ $# -gt 0 ]; then case " $* " in *" $name "*) ;; *) continue ;; esac; fi
  for d in 0 1; do
    for e in 1 0; do
      off=""; [ $e = 0 ] && off="0:G,"
      for act in nat S G SG SS; do
        case $act in
          nat) sc="$off$s" ;;
          S) sc="$off$s,$at:S" ;;
          G) sc="$off$s,$at:G" ;;
          SG) sc="$off$s,$at:S,$at:G" ;;
          SS) sc="$off$s,$at:S,$((at + 15)):S" ;;
        esac
        dir=$R/$name/${d}${e}_$act; rm -rf $dir; mkdir -p $dir
        AG_ENHANCED=960x600 AG_REALTIME=8000000 $H $G $G/ARMOUR $d $((end + 15)) $dir "$sc" > $dir/log.txt 2>&1 &
      done
    done
  done
  wait
done
