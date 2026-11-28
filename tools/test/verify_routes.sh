#!/bin/bash
# Verifies natives on the menu, tank, firing, stores, fighter, helicopter, save and exit routes in VGA and EGA.
# usage: tools/test/verify_routes.sh <names|all> [calls per native]
cd "$(dirname "$0")/../.." || exit 1
# routes for verification: name|script|Minsns
TANK="20:31,90:M98/27,92:b1,93:b0,120:M165/5,122:b1,123:b0,135:M256/140,140:b1,145:M70/145,150:b0,160:M240/45,162:b1,163:b0,200:b3,202:b0,230:d1F,232:u1F,240:d0D,280:u0D"
FIGHTER="20:31,90:M98/27,92:b1,93:b0,120:M165/5,122:b1,123:b0,135:M271/88,140:b1,141:b0,148:b1,149:b0,156:b1,157:b0,164:b1,165:b0,172:M256/140,175:b1,180:M70/145,185:b0,195:M240/45,197:b1,198:b0,230:d1F,232:u1F,240:d0D,285:d150,300:u150,330:u0D"
HELI="20:31,90:M98/27,92:b1,93:b0,120:M165/5,122:b1,123:b0,135:M271/88,140:b1,141:b0,148:b1,149:b0,156:b1,157:b0,164:b1,165:b0,166:b1,167:b0,172:M256/140,175:b1,180:M70/145,185:b0,195:M240/45,197:b1,198:b0,230:d1F,232:u1F,240:d0D,330:u0D"
SAVE="20:31,90:M98/27,92:b1,93:b0,110:M15/5,112:b1,113:b0,125:M230/52,127:b1,128:b0,145:M70/170,147:b1,148:b0,165:14,167:12,169:1F,171:14,175:1C,190:M70/170,192:b1,193:b0"
EXIT="20:31,90:M225/62,92:b1,93:b0,105:11,107:17,109:31,111:1E,113:31,115:17,117:32"
COMBAT="$TANK,300:d10,302:u10,310:d1C,312:u1C,330:d1C,332:u1C,350:d1E,352:u1E,360:d1C,362:u1C,380:d2C,382:u2C,390:d1C,392:u1C,420:d39,422:u39"
STORES="20:31,90:M98/27,92:b1,93:b0,120:M212/5,122:b1,123:b0,140:M271/88,142:b1,143:b0,150:b1,151:b0,158:M206/88,160:b1,161:b0"
ROUTES=("demo|6:31,8:m0/0|600" "tank|$TANK|500" "combat|$COMBAT|900" "fighter|$FIGHTER|900" "heli|$HELI|900" "stores|$STORES|300" "save|$SAVE|300" "exit|$EXIT|300")
# usage: verify_routes <names> [calls]
verify_routes() {
  for r in "${ROUTES[@]}"; do IFS='|' read -r name script mins <<< "$r"; for m in 0 1; do
    rm -rf build/shots_mac/v; mkdir -p build/shots_mac/v
    out=$(AG_VERIFY=$1 AG_VERIFY_CALLS=${2:-200} ./build/cmake/ag_headless build/game build/unpacked/dosbox/ARMOUR $m $mins build/shots_mac/v "$script" 2>&1 | grep -E "^\[verify\]|^  (original|native|memory)" | sed 's/ matches the original//; s/\[verify\] //' | grep -v "calls checked" | sort | uniq -c | tr '\n' ' ')
    echo "$name $m: $out"; done; done; }
verify_routes "$@"
