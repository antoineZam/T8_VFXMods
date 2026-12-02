#!/usr/bin/env python3
"""Watch TEKKEN 8 and print the move numbers fighters go through (Windows, read only).

T8Mods rules need the game's move number of a move (`move = 1801`). This probe reads them
live from a running TEKKEN 8 (practice mode is easiest): every time a fighter starts a new
move it prints the move number, and flags the moves that started on a 13f EWGF input (the
same check T8Mods uses for Kazuya / Devil Jin and for `condition = ewgf_13f`, see ewgf_13f()).

To find a fighter's EWGF: start TEKKEN 8, then the probe, pick the fighter as player 1, do a few
13f EWGFs, then Ctrl+C. The summary lists the moves that started on a 13f input, most frequent
first. The game goes through a 1-frame move before the electric: the electric is the move it
lands on (Kazuya 1788 -> 1801).

Usage:
    python probe.py                 both sides, every move
    python probe.py --side 1        only player 1
    python probe.py --only-13f      only moves that started on a 13f input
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

# input word: low nibble = directions relative to the side the fighter faces, 0x8000 = button 2
UP, DOWN, BACK, FORWARD, BUTTON_2 = 0x1, 0x2, 0x4, 0x8, 0x8000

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


def ewgf_13f(history):
    """T8Mods' 13f EWGF check (the dll's own function, see tools/verify_patch.py) on a
    newest-first input history (-1 = no data).

    The 2 is pressed on frame N with down-forward, frame N-1 is neutral or down, frame N-2 is
    forward alone: f, n (or d), df+2 on three frames in a row, the press within the last 6 frames.
    (The dll also accepts the mirrored b, n, db+2; the game does not make an electric from it.)
    """
    n = len(history)
    i = 0
    while i < 6 and i + 2 < n:
        cur = history[i]
        if cur != -1 and cur & BUTTON_2:
            prev = history[i + 1]
            if prev == -1:
                return False
            if not prev & BUTTON_2:
                prev2 = history[i + 2]
                if prev2 == -1:
                    return False
                d0, d1, d2 = cur & 0xf, prev & 0xf, prev2 & 0xf
                first = {DOWN | FORWARD: FORWARD, DOWN | BACK: BACK}.get(d0)
                return first is not None and not d1 & ~DOWN and d2 == first
        i += 1
    return False


def show(word):
    d = word & 0xf
    dirs = ''.join(c for bit, c in ((UP, 'u'), (DOWN, 'd'), (BACK, 'b'), (FORWARD, 'f')) if d & bit) or 'n'
    buttons = word & ~0xf
    out = dirs + ('+2' if buttons & BUTTON_2 else '')
    rest = buttons & ~BUTTON_2
    return out + ('+%#x' % rest if rest else '')


def main(argv=None):
    ap = argparse.ArgumentParser(description='Print TEKKEN 8 move numbers live (read only).')
    ap.add_argument('--side', type=int, choices=(1, 2), help='only this player (1 = left at the start)')
    ap.add_argument('--only-13f', action='store_true', help='only moves that started on a 13f EWGF input')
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
    print('TEKKEN 8 build %s, root storage rva %#x, offsets from %s. Waiting for a match... (Ctrl+C to stop)'
          % (build or 'unknown', root_rva, 'T8Mods.game' if win64 and os.path.isfile(os.path.join(win64, 'T8Mods.game'))
             else 'the built-in defaults'))

    ctypes.WinDLL('winmm').timeBeginPeriod(1)
    sides = [args.side - 1] if args.side else [0, 1]
    history = {s: collections.deque(maxlen=16) for s in (0, 1)}
    last = {s: (None, None) for s in (0, 1)}       # (game frame, move)
    hits = {s: collections.Counter() for s in (0, 1)}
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
                    is_13f = ewgf_13f(list(history[s]))
                    if is_13f:
                        hits[s][move] += 1
                    if is_13f or not args.only_13f:
                        print('P%d frame %-8d %5s -> %-5d%s%s | inputs, newest first: %s'
                              % (s + 1, frame, last[s][1], move, '  13f' if is_13f else '     ',
                                 ' (frames skipped)' if skipped else '',
                                 ' '.join(show(w) for w in list(history[s])[:6])))
                last[s] = (frame, move)
            time.sleep(0.001)
    except KeyboardInterrupt:
        pass
    finally:
        ctypes.WinDLL('winmm').timeEndPeriod(1)
    print('\nMoves that started on a 13f EWGF input:')
    for s in sides:
        for move, count in hits[s].most_common():
            print('  P%d  move %d  x%d' % (s + 1, move, count))
        if not hits[s]:
            print('  P%d  none' % (s + 1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
