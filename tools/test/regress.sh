#!/bin/bash
# Regression for the hand-written functions: AG_VERIFY=all in VGA, EGA and on the way into
# a tank, two identical runs, the EGA/VGA switch there and back, and loading TEST.SAV
# (made by the save script in docs/PROGRESS.md). Exit status 0 if all pass.
# usage: tools/test/regress.sh   (from anywhere; needs build/cmake and build/game)
cd "$(dirname "$0")/../.." || exit 1
H=./build/cmake/ag_headless; G=build/game; A=build/unpacked/dosbox/ARMOUR; O=build/shots_mac
TANK="20:31,90:M98/27,92:b1,93:b0,120:M165/5,122:b1,123:b0,135:M256/140,140:b1,145:M70/145,150:b0,160:M240/45,162:b1,163:b0,200:b3,202:b0"
fail=0
mkdir -p $O/va $O/sw $O/ld4
for m in 0 1; do n=$(AG_VERIFY=all $H $G $A $m 600 $O/va "6:31,8:m0/0" 2>&1 | grep -c MISMATCH); echo "verify mode $m: $n mismatches"; [ $n = 0 ] || fail=1; done
n=$(AG_VERIFY=all $H $G $A 0 340 $O/va "$TANK" 2>&1 | grep -c MISMATCH); echo "verify tank: $n mismatches"; [ $n = 0 ] || fail=1
rm -rf $O/g1 $O/g2; mkdir -p $O/g1 $O/g2
for d in g1 g2; do $H $G $A 0 600 $O/$d "6:31" >/dev/null 2>&1; done
diff -rq $O/g1 $O/g2 >/dev/null && echo "deterministic" || { echo "NOT deterministic"; fail=1; }
n=$(AG_REALTIME=20000000 $H $G $A 0 400 $O/sw "20:31,30:m0/0,95:S,250:S" 2>&1 | grep -c "modeswitch\] now"); echo "mode switches: $n/2"; [ $n = 2 ] || fail=1
# (from 96 s: the credits' 3D ships, drawn with their real slopes since the line drawer's
# patched immediates are read from memory, take longer)
LOAD="20:31,96:M225/24,98:b1,99:b0,116:M70/170,118:b1,119:b0,136:M80/27,138:b1,139:b0,151:M70/170,153:b1,154:b0"
# verification runs without interrupts, which moves the game against the script: the load
# itself is checked without it
n=$($H $G $A 0 260 $O/ld4 "$LOAD" 2>&1 | grep -c "open TEST.SAV"); echo "load game: $n (want 1)"; [ $n = 1 ] || fail=1
n=$(AG_VERIFY=all $H $G $A 0 260 $O/ld4 "$LOAD" 2>&1 | grep -c MISMATCH); echo "verify load: $n mismatches"; [ $n = 0 ] || fail=1
echo "frames: $(ls $O/g1 | wc -l)"
exit $fail
