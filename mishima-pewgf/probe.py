#!/usr/bin/env python3
"""Watch TEKKEN 8 and print the move numbers fighters go through (Windows, read only).

T8Mods rules need the game's move number of a move (`move = 1801`). This probe reads them
live from a running TEKKEN 8 (practice mode is easiest): every time a fighter starts a new
move it prints the move number, and flags the moves that started on a perfect electric input
made with the button you test: f, n (or d), df+<button> on three frames in a row. With
button 2 (the default) that is the 13f EWGF, the same check T8Mods uses for Kazuya /
Devil Jin and for `condition = ewgf_13f` (see ewgf_13f()).

To find a fighter's EWGF: start TEKKEN 8, then the probe, pick the fighter as player 1, do a few
13f EWGFs, then Ctrl+C. The summary lists the moves that started on a perfect input, most
frequent first. The game goes through a 1-frame move before the electric: the electric is the
move it lands on (Kazuya 1788 -> 1801).

Another button (a cd1 or cd4): only the bits of buttons 2 and 3 in the input word are known
(BUTTON_BITS; 3 was measured on Reina's f,n,d,df:3). Run with --button any and do a few perfect inputs with that button: the
summary gives, for each move, the bit of the button that made it. Then test it with
--button 0x<bit>, or write it in BUTTON_BITS to use --button <number>.

Usage:
    python probe.py                       both sides, every move, perfect inputs on button 2 flagged
    python probe.py --side 1              only player 1
    python probe.py --only-perfect        only moves that started on a perfect input (or --only-13f)
    python probe.py --button 1|2|3|4      the button the perfect input is made with (default 2)
    python probe.py --button any          any button: the summary says which bit it was
    python probe.py --button 0x8000       a button given by its bit in the input word
Memory layout: [offsets] of the installed T8Mods.game when found, else the 2026-11 values.
"""
import argparse
import collections
import ctypes
import ctypes.wintypes as wt
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import t8env  # noqa: E402

# exe compile stamp + image size -> (TEKKEN build, rva of the battle root storage), from T8Mods.game notes
BUILDS = {
    (0x6af749a0, 0xa79b000): ('26651490', 0x9be1ba8),   # v3.03.02, 2026-11-20
    (0x6adb1ad5, 0xa79b000): ('20261111', 0x9be1ba8),   # patch of 2026-11-11
}

# input word: low nibble = directions relative to the side the fighter faces, buttons above it
UP, DOWN, BACK, FORWARD = 0x1, 0x2, 0x4, 0x8
DIRECTIONS = 0xf
# bit of each button in the input word. None = not measured yet: find it with --button any,
# then write it here so that --button <number> works.
BUTTON_BITS = {'1': None, '2': 0x8000, '3': 0x1000, '4': None}   # 3: measured on Reina's f,n,d,df:3
BUTTON_2 = BUTTON_BITS['2']
ANY_BUTTON = 0xffffffff & ~DIRECTIONS          # every bit of the word but the directions

PROCESS_QUERY_INFORMATION, PROCESS_VM_READ = 0x400, 0x10


class Game:
    """Read-only handle on the running game."""

    def __init__(self, pid, base):
        self.k32 = ctypes.WinDLL('kernel32', use_last_error=True)
        self.k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
        self.k32.OpenProcess.restype = ctypes.c_void_p
        self.k32.ReadProcessMemory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                               ctypes.POINTER(ctypes.c_size_t)]
        self.k32.ReadProcessMemory.restype = wt.BOOL
        self.k32.CloseHandle.argtypes = [ctypes.c_void_p]
        self.h = self.k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, False, pid)
        if not self.h:
            raise OSError('cannot open %s for reading (error %d)' % (t8env.GAME_EXE, ctypes.get_last_error()))
        self.base = base

    def close(self):
        if self.h:
            self.k32.CloseHandle(self.h)
            self.h = None

    def read(self, addr, size):
        if not addr or addr < 0x10000:
            return None
        buf = ctypes.create_string_buffer(size)
        got = ctypes.c_size_t()
        if not self.k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)) \
                or got.value != size:
            return None
        return buf.raw

    def u64(self, addr):
        raw = self.read(addr, 8)
        return struct.unpack('<Q', raw)[0] if raw else 0

    def u32(self, addr):
        raw = self.read(addr, 4)
        return struct.unpack('<I', raw)[0] if raw else None

    def build(self):
        """(compile stamp, image size) of the game exe, or (None, None)."""
        pe = self.u32(self.base + 0x3c)
        if pe is None:
            return None, None
        return self.u32(self.base + pe + 8), self.u32(self.base + pe + 24 + 56)

    def players(self, root_rva, off):
        """Player pointers of the current match, or None outside a match."""
        storage = self.u64(self.base + root_rva)
        for root in (storage, self.u64(storage)):
            ps = [self.u64(root + off['player_slots'] + side * 8) for side in (0, 1)]
            moves = [self.u32(p + off['move_state']) if p else None for p in ps]
            if all(m is not None and m < 0x10000 for m in moves):
                return ps
        return None


def perfect_input(history, button):
    """The bit(s) of button newly pressed on a perfect electric input, else 0.

    history: input words, newest first (-1 = no data). button: the bit(s) to test, one button
    or several (ANY_BUTTON). T8Mods' 13f check (the dll's own function, see tools/verify_patch.py)
    with the button as a parameter: within the last 6 frames, the frame N where button is pressed
    (held on N, not on N-1) is down-forward, N-1 is neutral or down, N-2 is forward alone:
    f, n (or d), df+button on three frames in a row. Missing data on N-1 or N-2 = no.
    (The check also accepts the mirrored b, n, db+button; the game makes no electric from it.)
    """
    n = len(history)
    i = 0
    while i < 6 and i + 2 < n:
        cur = history[i]
        if cur != -1 and cur & button:
            prev = history[i + 1]
            if prev == -1:
                return 0
            pressed = cur & ~prev & button
            if pressed:
                prev2 = history[i + 2]
                if prev2 == -1:
                    return 0
                d0, d1, d2 = cur & DIRECTIONS, prev & DIRECTIONS, prev2 & DIRECTIONS
                first = {DOWN | FORWARD: FORWARD, DOWN | BACK: BACK}.get(d0)
                return pressed if first is not None and not d1 & ~DOWN and d2 == first else 0
        i += 1
    return 0


def ewgf_13f(history):
    """T8Mods' 13f EWGF check: a perfect input on button 2 (f, n or d, df+2 on three frames in a row).
    tools/verify_patch.py checks the dll's own function against this one."""
    return bool(perfect_input(history, BUTTON_2))


def button_name(bits):
    """'2' for a known button bit, else the bits in hex."""
    for name, bit in BUTTON_BITS.items():
        if bit is not None and bits == bit:
            return name
    return '%#x' % bits


def parse_button(text):
    """--button value -> (label, bit mask)."""
    text = text.strip().lower()
    if text == 'any':
        return 'any button', ANY_BUTTON
    if text in BUTTON_BITS:
        if BUTTON_BITS[text] is None:
            raise argparse.ArgumentTypeError(
                'the bit of button %s in the input word is not known yet: run with --button any, do a few '
                'perfect inputs with button %s, Ctrl+C, and the summary gives its bit; then pass --button 0x<bit> '
                '(or write it in BUTTON_BITS in probe.py)' % (text, text))
        return 'button ' + text, BUTTON_BITS[text]
    try:
        mask = int(text, 0)
    except ValueError:
        raise argparse.ArgumentTypeError('%r: give 1, 2, 3, 4, any, or a bit mask such as 0x8000' % text)
    if not 0 < mask <= 0xffffffff or mask & DIRECTIONS:
        raise argparse.ArgumentTypeError('%#x: a button bit mask is above the direction bits (0x10 to 0xffffffff)'
                                         % mask)
    return 'button ' + button_name(mask), mask


def show(word):
    d = word & DIRECTIONS
    dirs = ''.join(c for bit, c in ((UP, 'u'), (DOWN, 'd'), (BACK, 'b'), (FORWARD, 'f')) if d & bit) or 'n'
    rest = word & ~DIRECTIONS
    out = dirs
    for name, bit in BUTTON_BITS.items():
        if bit is not None and rest & bit:
            out += '+' + name
            rest &= ~bit
    return out + ('+%#x' % rest if rest else '')


def main(argv=None):
    ap = argparse.ArgumentParser(description='Print TEKKEN 8 move numbers live (read only).')
    ap.add_argument('--side', type=int, choices=(1, 2), help='only this player (1 = left at the start)')
    ap.add_argument('--button', type=parse_button, default=parse_button('2'), metavar='1|2|3|4|any|0xBIT',
                    help='the button of the perfect input to test: f, n (or d), df+<button> on three frames '
                         'in a row (default 2, the 13f EWGF); any = every button, the summary says which bit')
    ap.add_argument('--only-perfect', '--only-13f', dest='only_perfect', action='store_true',
                    help='only moves that started on a perfect input with that button')
    ap.add_argument('--root-rva', type=lambda s: int(s, 0), help='battle root storage rva (overrides the known builds)')
    ap.add_argument('--game', help='TEKKEN 8 folder, to read T8Mods.game from (default: found through Steam)')
    args = ap.parse_args(argv)

    try:
        pid, base = t8env.find_process(t8env.GAME_EXE)
    except OSError as e:
        print('error: %s' % e)
        return 2
    if not pid:
        print('%s is not running: start TEKKEN 8 first' % t8env.GAME_EXE)
        return 1
    if not base:
        print('cannot read the modules of %s (run this from a 64-bit Python with the same rights as the game)'
              % t8env.GAME_EXE)
        return 2
    try:
        game = Game(pid, base)
    except OSError as e:
        print('error: %s' % e)
        return 2
    try:
        return watch(game, args)
    finally:
        game.close()


def watch(game, args):
    stamp, size = game.build()
    build, root_rva = BUILDS.get((stamp, size), (None, None))
    root_rva = args.root_rva or root_rva
    if not root_rva:
        print('unknown TEKKEN build (stamp %s, image size %s): pass --root-rva'
              % (hex(stamp) if stamp is not None else '?', hex(size) if size is not None else '?'))
        return 1
    win64 = t8env.find_win64(args.game)
    off = t8env.game_offsets(win64)
    label, button = args.button
    print('TEKKEN 8 build %s, root storage rva %#x, offsets from %s.'
          % (build or 'unknown', root_rva, 'T8Mods.game' if win64 and os.path.isfile(os.path.join(win64, 'T8Mods.game'))
             else 'the built-in defaults'))
    print('Perfect input tested: f, n (or d), df + %s on three frames in a row. Waiting for a match... '
          '(Ctrl+C to stop)' % label)

    ctypes.WinDLL('winmm').timeBeginPeriod(1)
    sides = [args.side - 1] if args.side else [0, 1]
    history = {s: collections.deque(maxlen=16) for s in (0, 1)}
    last = {s: (None, None) for s in (0, 1)}       # (game frame, move)
    hits = {s: collections.Counter() for s in (0, 1)}   # (move, button bits) -> count
    in_match = False
    try:
        while True:
            players = game.players(root_rva, off)
            if not players:
                if in_match:
                    print('-- out of the match')
                in_match = False
                time.sleep(0.25)
                continue
            if not in_match:
                print('-- match found')
                for s in (0, 1):
                    history[s].clear()
                    last[s] = (None, None)
                in_match = True
            for s in sides:
                p = players[s]
                frame = game.u32(p + off['game_frame'])
                if frame is None or frame == last[s][0]:
                    continue
                move, word = game.u32(p + off['move_state']), game.u32(p + off['input_word'])
                if move is None or word is None:
                    continue
                skipped = last[s][0] is not None and frame - last[s][0] > 1
                history[s].appendleft(word)
                if move != last[s][1] and last[s][1] is not None:
                    pressed = perfect_input(list(history[s]), button)
                    if pressed:
                        hits[s][move, pressed] += 1
                    if pressed or not args.only_perfect:
                        print('P%d frame %-8d %5s -> %-5d%-18s%s | inputs, newest first: %s'
                              % (s + 1, frame, last[s][1], move,
                                 '  perfect:' + button_name(pressed) if pressed else '',
                                 ' (frames skipped)' if skipped else '',
                                 ' '.join(show(w) for w in list(history[s])[:6])))
                last[s] = (frame, move)
            time.sleep(0.001)
    except KeyboardInterrupt:
        pass
    finally:
        ctypes.WinDLL('winmm').timeEndPeriod(1)
    print('\nMoves that started on a perfect input (f, n or d, df + %s):' % label)
    new_bits = set()
    for s in sides:
        for (move, bits), count in hits[s].most_common():
            name = button_name(bits)
            print('  P%d  move %d  x%d  button %s' % (s + 1, move, count, name))
            if name.startswith('0x'):
                new_bits.add(name)
        if not hits[s]:
            print('  P%d  none' % (s + 1))
    if new_bits:
        print('Not in BUTTON_BITS yet: %s. A single bit is the button you pressed (several bits: buttons '
              'pressed together): test it with --button <bit>, or write it in BUTTON_BITS in probe.py.'
              % ', '.join(sorted(new_bits)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
