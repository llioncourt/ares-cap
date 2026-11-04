#!/usr/bin/env python3
"""Convert a MAME 0.264 input recording (.inp) of Golden Axe (goldnaxeud) into an ares-cap
input script for the Golden Axe 32X port.
usage: inp2cap.py recording.inp out.txt [--offset N] [--active LOG] [--all-starts]
  --offset N      N frames added to every event (may be negative)
  --active LOG    the frames at which each player's slot turned on, from MAME playing the same
                  recording (tools/inp_active.lua): a Start press is kept only when it started
                  or continued a game (a slot turned on within 15 frames)
  --all-starts    keep every Start press
Start presses: on the arcade a Start with no credit, or while that player is in the game, does
nothing; on the port (free play) it would start a game, or pause it. Without --active a press is
kept when the coins inserted so far leave a credit for it (a press while playing is then kept
too: use --active).

The .inp: a 64-byte header ("MAMEINP"), then a zlib stream of 64 bytes per frame: the frame's
time (12 bytes), then each input port in MAME's order (DSW1, DSW2, P1, P2, SERVICE, UNUSED),
8 bytes each, the pressed bits in the second long. P1/P2: bit 7 left, 6 right, 5 up, 4 down,
2 button 2 (jump), 1 button 1 (attack), 0 button 3 (magic); SERVICE: bit 4 start 1, 5 start 2
(bits 0-1, the coins, are left out: the port is free play).
The pad buttons are the port's (src/port/m68k.s pad_to_arcade): A magic, B jump, C attack.

The events keep the arcade's frame numbers (plus the offset): the port starts the arcade
program later than MAME does and does not drop the same frames, so a fixed script may not
stay in step with the recorded game."""
import sys
import zlib

FRAME = 64
P1, P2, SERVICE = 16 + 2 * 8 + 4, 16 + 3 * 8 + 4, 16 + 4 * 8 + 4
PLAYER = [(7, 'left'), (6, 'right'), (5, 'up'), (4, 'down'), (2, 'b'), (1, 'c'), (0, 'a')]


def main():
    src, dst = sys.argv[1], sys.argv[2]
    off = 0
    if '--offset' in sys.argv: off = int(sys.argv[sys.argv.index('--offset') + 1])
    all_starts = '--all-starts' in sys.argv
    on = None
    if '--active' in sys.argv:
        on = {0: [], 1: []}
        last = (0, 0)
        for l in open(sys.argv[sys.argv.index('--active') + 1]):
            f, a, b = map(int, l.split())
            if a and not last[0]: on[0].append(f)
            if b and not last[1]: on[1].append(f)
            last = (a, b)
    d = open(src, 'rb').read()
    assert d[:8] == b'MAMEINP\0', 'not a MAME input recording'
    assert d[0x14:0x14 + 10] == b'goldnaxeud', 'not a goldnaxeud recording'
    body = zlib.decompress(d[64:])
    n = len(body) // FRAME
    prev = {0: {}, 1: {}}
    out = []
    credits = 0
    keep = {0: False, 1: False}             # the Start press under way is kept
    dropped = 0
    for i in range(n):
        fr = body[i * FRAME:(i + 1) * FRAME]
        state = {0: {}, 1: {}}
        for p, at in ((0, P1), (1, P2)):
            for bit, name in PLAYER:
                state[p][name] = bool(fr[at] >> bit & 1)
        state[0]['start'] = bool(fr[SERVICE] >> 4 & 1)
        state[1]['start'] = bool(fr[SERVICE] >> 5 & 1)
        if i and fr[SERVICE] & 3 and not body[(i - 1) * FRAME + SERVICE] & (fr[SERVICE] & 3):
            credits += 1                    # a coin
        for p in (0, 1):
            for name, v in state[p].items():
                if prev[p].get(name, False) != v:
                    if name == 'start' and not all_starts:
                        if v:
                            if on is not None:
                                keep[p] = any(i <= f <= i + 15 for f in on[p])
                            else:
                                keep[p] = credits > 0
                            if keep[p]: credits -= 1
                        if not keep[p]:
                            dropped += 1
                            continue
                    f = i + off
                    if f >= 0: out.append(f'{f} {p+1} {name} {1 if v else 0}')
        prev = state
    open(dst, 'w').write('\n'.join(out) + '\n')
    print(f'{n} frames, {len(out)} events -> {dst}' + (f' ({(dropped + 1) // 2} Start presses left out)' if dropped else ''))


if __name__ == '__main__':
    main()
