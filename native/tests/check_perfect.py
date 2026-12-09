#!/usr/bin/env python3
"""Compare the native mod's perfect-input check (build\\perfect_test.exe) with probe.py's perfect_input().

    python tests\\check_perfect.py [count]      (after build.bat test)
Random 16-frame histories, biased towards f / n / d / df and buttons 2 and 3 so that perfect inputs are common,
plus hand-written cases. Exit code 0 when every history gives the same bits for button 2 and button 3.
"""
import os
import random
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'mishima-pewgf'))
import probe  # noqa: E402

EXE = os.path.join(HERE, '..', 'build', 'perfect_test.exe')
B2, B3 = 0x8000, 0x1000
F, N, D, DF, B, DB = 0x8, 0x0, 0x2, 0xA, 0x4, 0x6

CASES = [  # newest first
    [DF | B2, N, F],               # f, n, df+2: perfect
    [DF | B2, D, F],               # f, d, df+2: perfect
    [DB | B2, N, B],               # mirrored (the check accepts it)
    [DF | B3, N, F],               # button 3
    [DF | B2 | B3, D, F],          # both buttons
    [DF | B2, DF, D, F],           # f, d, df, df+2: 2 one frame late
    [DF | B2, DF | B2, N, F],      # 2 held from the frame before
    [DF, DF | B2, N, F],           # pressed one frame ago
    [N, N, N, N, DF | B2, N, F],   # 4 frames ago: still inside the last 6
    [N] * 6 + [DF | B2, N, F],     # too old
    [DF | B2, N],                  # too short
    [DF | B2],
]


def random_history(rng):
    pool = [F, N, D, DF, B, DB, 0x1, 0x9]
    out = []
    for _ in range(rng.randint(1, 16)):
        w = rng.choice(pool) if rng.random() < 0.9 else rng.randrange(16)
        if rng.random() < 0.25:
            w |= B2
        if rng.random() < 0.15:
            w |= B3
        if rng.random() < 0.05:
            w |= rng.choice([0x10, 0x40, 0x2000, 0x4000])
        out.append(w)
    if rng.random() < 0.5:  # plant a (near-)perfect motion: f, n or d, df+button, sometimes slightly wrong
        motion = [rng.choice([DF, DF, DB, D]) | rng.choice([B2, B3, B2 | B3]), rng.choice([N, D, D | F, 0x1]),
                  rng.choice([F, F, B, DF])]
        if rng.random() < 0.3:
            motion.insert(1, rng.choice([DF, D, N]))   # one frame too slow
        if rng.random() < 0.2:
            motion[1] |= motion[0] & (B2 | B3)          # button already held the frame before
        at = rng.randint(0, 7)
        out = out[:at] + motion + out[at:]
        out = out[:16]
    return out


def main(argv):
    count = int(argv[1]) if len(argv) > 1 else 20000
    rng = random.Random(1234)
    histories = CASES + [random_history(rng) for _ in range(count)]
    text = ''.join(' '.join('%x' % w for w in h) + '\n' for h in histories)
    out = subprocess.run([EXE], input=text, capture_output=True, text=True, check=True).stdout.split('\n')
    bad = 0
    perfect = 0
    for h, line in zip(histories, out):
        got = tuple(int(x, 16) for x in line.split())
        want = (probe.perfect_input(h, B2), probe.perfect_input(h, B3))
        perfect += any(want)
        if got != want:
            bad += 1
            if bad <= 10:
                print('MISMATCH', ' '.join(probe.show(w) for w in h), 'native', got, 'probe', want)
    print('%d histories (%d with a perfect input): %d mismatches' % (len(histories), perfect, bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
