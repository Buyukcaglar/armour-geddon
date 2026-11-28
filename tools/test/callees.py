"""Most-called routines of segment 0800 that have no native yet (from the lifted code).
usage: .venv/bin/python tools/test/callees.py [n]"""
import re, sys, collections
cur = None
calls = collections.Counter()
for line in open('build/recomp/armour_blocks.c'):
    m = re.match(r'static void \w+_([0-9A-F]{4})_([0-9A-F]{4})\(', line)
    if m:
        cur = m.group(1)
        continue
    m = re.search(r'push16\(0x[0-9A-F]+\); cpu.ip = 0x([0-9A-F]+);', line)
    if m and cur == '0800':
        calls[m.group(1)] += 1
done = set(re.findall(r'(?:SEG_MAIN|0x0800) << 16 \| 0x([0-9A-F]+)', open('src/game/natives.c').read()))
n = int(sys.argv[1]) if len(sys.argv) > 1 else 60
todo = [(a, c) for a, c in calls.most_common() if a not in done][:n]
print(' '.join(f'{a}:{c}' for a, c in todo))
