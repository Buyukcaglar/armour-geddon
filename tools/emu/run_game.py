"""Runs ARMOUR in the emulator and saves a screenshot whenever the screen changes.

usage: run_game.py [mode_digit] [million_instructions] [outdir] [keys]

keys: comma separated <million_instructions>:<scancode hex>, e.g. "5:31,9:1c"
"""
import hashlib
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
from pcemu import PC, Exit  # noqa: E402
from unicorn.x86_const import UC_X86_REG_CS, UC_X86_REG_IP  # noqa: E402

DS = PC.seg(0x3E15)              # ARMOUR data segment at run time
DIGIT_SCANCODE = {'1': 0x02, '2': 0x03, '3': 0x04, '4': 0x05, '5': 0x06, '6': 0x07, '7': 0x08,
                  '8': 0x09, '9': 0x0A, '0': 0x0B}


def eden_answer(pc):
    """The code the EDEN logon (23AA:8050) expects: 6 digits of CODELIST at [C8E2]."""
    seg = int.from_bytes(pc.mem(DS, 0x1952, 2), 'little')
    off = int.from_bytes(pc.mem(DS, 0xC8E2, 2), 'little')
    return pc.mem(seg, off, 6).decode('latin1')

INSTALL = os.path.join(ROOT, '_references', 'armour-geddon', 'dos', 'install-dosbox')


def game_dir():
    """A writable copy of the install (the game writes SOUND.CFG, saves, scores)."""
    d = os.path.join(ROOT, 'build', 'game')
    if not os.path.isdir(d):
        shutil.copytree(INSTALL, d)
    cfg = os.path.join(d, 'SOUND.CFG')
    if not os.path.exists(cfg):
        open(cfg, 'wb').write(b'\x00')
    return d


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else '0'
    budget = int(float(sys.argv[2]) * 1e6) if len(sys.argv) > 2 else 50_000_000
    out = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, 'build', 'shots')
    keys = []
    if len(sys.argv) > 4 and sys.argv[4]:
        for k in sys.argv[4].split(','):
            at, code = k.split(':')
            keys.append((int(float(at) * 1e6), int(code, 16)))
    os.makedirs(out, exist_ok=True)
    pc = PC(game_dir())
    if os.environ.get('AG_COVERAGE'):
        pc.enable_coverage()
    # the unpacked image, as the recompiled build runs it (falls back to the packed original)
    exe = os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'ARMOUR')
    pc.load_exe(exe if os.path.exists(exe) else os.path.join(pc.root, 'ARMOUR'), (' ' + mode).encode())
    state = {'last': None, 'n': 0, 'eden': 0}

    def on_slice(pc):
        while keys and pc.insns >= keys[0][0]:
            pc.press(keys.pop(0)[1])
        # answer the EDEN copy protection automatically
        if (pc.r(UC_X86_REG_CS), pc.r(UC_X86_REG_IP)) == (PC.seg(0x1000), 0x03BA) and not pc.keys:
            state['eden'] += 1
            if state['eden'] == 20:
                code = eden_answer(pc)
                print('[eden] typing code', code)
                for c in code:
                    pc.press(DIGIT_SCANCODE[c])
                pc.press(0x1C)
                state['eden'] = -10**9
        if pc.ticks % 25:
            return False
        h = hashlib.md5(bytes(pc.vga.dac) + b''.join(bytes(p) for p in pc.vga.planes)).digest()
        if h != state['last']:
            state['last'] = h
            path = os.path.join(out, 'shot_%04d_%dk.png' % (state['n'], pc.insns // 1000))
            pc.screenshot(path)
            print('[shot] %s' % path)
            state['n'] += 1
        return False

    try:
        pc.run(budget, on_slice=on_slice)
    except Exit as e:
        print('program exited with code', e.args[0])
    except Exception as e:  # keep the coverage gathered so far
        print('emulation stopped:', e)
    print('executed %d instructions' % pc.insns)
    if os.environ.get('AG_COVERAGE'):
        pc.save_coverage(os.environ['AG_COVERAGE'])
        print('coverage: %d blocks -> %s' % (len(pc.coverage), os.environ['AG_COVERAGE']))


if __name__ == '__main__':
    main()
