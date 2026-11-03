#!/usr/bin/env python3
"""Convert a Gens movie (.gmv, TEST9/TESTA, 3 bytes per frame) into an ares-cap input script.
usage: gmv2cap.py movie.gmv out.txt [--offset N]  (N frames added to every event, may be negative)"""
import sys
BITS = ['up', 'down', 'left', 'right', 'a', 'b', 'c', 'start']
XYZ1 = ['x', 'y', 'z', 'mode']           # byte 2, bits 0-3 (pad 1), 4-7 (pad 2)

def main():
    src, dst = sys.argv[1], sys.argv[2]
    off = 0
    if '--offset' in sys.argv: off = int(sys.argv[sys.argv.index('--offset') + 1])
    d = open(src, 'rb').read()
    assert d[:10] == b'Gens Movie', 'not a Gens movie'
    fr = d[0x40:]
    n = len(fr) // 3
    prev = {0: {}, 1: {}}
    out = []
    for i in range(n):
        b0, b1, b2 = fr[3*i], fr[3*i+1], fr[3*i+2]
        state = {0: {}, 1: {}}
        for bit, name in enumerate(BITS):
            state[0][name] = not (b0 >> bit) & 1
            state[1][name] = not (b1 >> bit) & 1
        for bit, name in enumerate(XYZ1):
            state[0][name] = not (b2 >> bit) & 1
            state[1][name] = not (b2 >> (bit + 4)) & 1
        for p in (0, 1):
            for name, v in state[p].items():
                if prev[p].get(name, False) != v:
                    f = i + off
                    if f >= 0: out.append(f'{f} {p+1} {name} {1 if v else 0}')
        prev = state
    open(dst, 'w').write('\n'.join(out) + '\n')
    print(f'{n} frames, {len(out)} events -> {dst}')

if __name__ == '__main__':
    main()
