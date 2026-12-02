#!/usr/bin/env python3
"""Watch TEKKEN 8 and print the move numbers fighters go through.

T8Mods rules need the game's move number of a move (`move = 1801`). This probe
reads them live, read-only, from a running TEKKEN 8 (practice mode is easiest):
every time a fighter starts a new move it prints the move number, and flags the
moves that started on a 13f EWGF input (f, n or d, df+2 on three frames in a row:
the same check T8Mods uses for Kazuya / Devil Jin and `condition = ewgf_13f`).

To find a fighter's EWGF: pick the fighter, do a few 13f EWGFs, then Ctrl+C.
The summary lists the moves that started on a 13f input, most frequent first:
that is the electric's move number.

Usage:
    python probe.py                 both sides, every move
    python probe.py --side 1        only player 1
    python probe.py --only-13f      only moves that started on a 13f input
Positions come from T8Mods.game (offsets) and the TEKKEN builds it knows.
"""
import argparse
import collections
import ctypes
import ctypes.wintypes as wt
import struct
import sys
import time

EXE = 'Polaris-Win64-Shipping.exe'
# exe compile stamp + image size -> (build, rva of the battle root storage), from T8Mods.game
BUILDS = {
    (0x6af749a0, 0xa79b000): ('26651490', 0x9be1ba8),   # v3.03.02, 2026-11-20
    (0x6adb1ad5, 0xa79b000): ('20261111', 0x9be1ba8),   # patch of 2026-11-11
}
PLAYER_SLOTS = 0x30    # root + 0x30 + side * 8 = player
MOVE_STATE = 0x550     # player + 0x550 = current move number
GAME_FRAME = 0x15C8    # player + 0x15C8 = game frame counter
INPUT_WORD = 0x2964    # player + 0x2964 = held buttons / directions

# input word: low nibble = directions on screen (2 = down, 4 = right, 8 = left), 0x8000 = button 2
UP, DOWN, RIGHT, LEFT, BUTTON_2 = 0x1, 0x2, 0x4, 0x8, 0x8000

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
TH32CS_SNAPPROCESS, TH32CS_SNAPMODULE, TH32CS_SNAPMODULE32 = 0x2, 0x8, 0x10
PROCESS_QUERY_INFORMATION, PROCESS_VM_READ = 0x400, 0x10


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [('dwSize', wt.DWORD), ('cntUsage', wt.DWORD), ('th32ProcessID', wt.DWORD),
                ('th32DefaultHeapID', ctypes.c_void_p), ('th32ModuleID', wt.DWORD), ('cntThreads', wt.DWORD),
                ('th32ParentProcessID', wt.DWORD), ('pcPriClassBase', ctypes.c_long), ('dwFlags', wt.DWORD),
                ('szExeFile', ctypes.c_wchar * 260)]


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [('dwSize', wt.DWORD), ('th32ModuleID', wt.DWORD), ('th32ProcessID', wt.DWORD),
                ('GlblcntUsage', wt.DWORD), ('ProccntUsage', wt.DWORD), ('modBaseAddr', ctypes.c_void_p),
                ('modBaseSize', wt.DWORD), ('hModule', wt.HMODULE), ('szModule', ctypes.c_wchar * 256),
                ('szExePath', ctypes.c_wchar * 260)]


k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.OpenProcess.restype = wt.HANDLE
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                  ctypes.POINTER(ctypes.c_size_t)]


def find_game():
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    entry = PROCESSENTRY32W(dwSize=ctypes.sizeof(PROCESSENTRY32W))
    pid = None
    ok = k32.Process32FirstW(snap, ctypes.byref(entry))
    while ok:
        if entry.szExeFile.lower() == EXE.lower():
            pid = entry.th32ProcessID
            break
        ok = k32.Process32NextW(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    if pid is None:
        return None, None
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    mod = MODULEENTRY32W(dwSize=ctypes.sizeof(MODULEENTRY32W))
    base = mod.modBaseAddr if k32.Module32FirstW(snap, ctypes.byref(mod)) else None
    k32.CloseHandle(snap)
    return pid, base


class Game:
    def __init__(self, pid, base):
        self.h = k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, False, pid)
        if not self.h:
            raise OSError('cannot open %s (error %d)' % (EXE, ctypes.get_last_error()))
        self.base = base
        self.buf = ctypes.create_string_buffer(8)

    def read(self, addr, size):
        if not addr or addr < 0x10000:
            return None
        got = ctypes.c_size_t()
        if not k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), self.buf, size, ctypes.byref(got)):
            return None
        return self.buf.raw[:size]

    def u64(self, addr):
        raw = self.read(addr, 8)
        return struct.unpack('<Q', raw)[0] if raw else 0

    def u32(self, addr):
        raw = self.read(addr, 4)
        return struct.unpack('<I', raw)[0] if raw else None

    def build(self):
        pe = self.u32(self.base + 0x3c)
        stamp = self.u32(self.base + pe + 8)
        image_size = self.u32(self.base + pe + 24 + 56)
        return stamp, image_size

    def players(self, root_rva):
        """Player pointers of the current match, or None outside a match."""
        storage = self.u64(self.base + root_rva)
        for root in (storage, self.u64(storage)):
            ps = [self.u64(root + PLAYER_SLOTS + side * 8) for side in (0, 1)]
            if all(ps) and all(self.u32(p + MOVE_STATE) is not None and self.u32(p + MOVE_STATE) < 0x10000
                               for p in ps):
                return ps
        return None


def ewgf_13f(history):
    """T8Mods' 13f EWGF check (dll 0x75ab0) on a newest-first input history (-1 = no data).

    The 2 is pressed on frame 0 with df (down + the forward side), frame 1 is n or d,
    frame 2 is the forward side alone: f, n, df+2 on three frames in a row.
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
                forward = {DOWN | RIGHT: RIGHT, DOWN | LEFT: LEFT}.get(d0)
                return forward is not None and not d1 & ~DOWN and d2 == forward
        i += 1
    return False


def show(word):
    d = word & 0xf
    dirs = ''.join(c for bit, c in ((UP, 'u'), (DOWN, 'd'), (LEFT, '<'), (RIGHT, '>')) if d & bit) or 'n'
    buttons = word & ~0xf
    out = dirs + ('+2' if buttons & BUTTON_2 else '')
    rest = buttons & ~BUTTON_2
    return out + ('+%#x' % rest if rest else '')


def main(argv=None):
    ap = argparse.ArgumentParser(description='Print TEKKEN 8 move numbers live.')
    ap.add_argument('--side', type=int, choices=(1, 2), help='only this player (1 = left at the start)')
    ap.add_argument('--only-13f', action='store_true', help='only moves that started on a 13f EWGF input')
    ap.add_argument('--root-rva', type=lambda s: int(s, 0), help='battle root storage rva for an unknown build')
    args = ap.parse_args(argv)

    pid, base = find_game()
    if not pid:
        print('%s is not running' % EXE)
        return 1
    game = Game(pid, base)
    stamp, size = game.build()
    build, root_rva = BUILDS.get((stamp, size), (None, args.root_rva))
    if not root_rva:
        print('unknown TEKKEN build (stamp %#x, image size %#x): pass --root-rva' % (stamp, size))
        return 1
    print('TEKKEN 8 build %s, root storage rva %#x. Waiting for a match... (Ctrl+C to stop)'
          % (build or 'unknown', root_rva))

    ctypes.WinDLL('winmm').timeBeginPeriod(1)
    sides = [args.side - 1] if args.side else [0, 1]
    history = {s: collections.deque(maxlen=16) for s in (0, 1)}
    last = {s: (None, None) for s in (0, 1)}       # (game frame, move)
    hits = {s: collections.Counter() for s in (0, 1)}
    in_match = False
    try:
        while True:
            players = game.players(root_rva)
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
                frame = game.u32(p + GAME_FRAME)
                if frame is None or frame == last[s][0]:
                    continue
                move, word = game.u32(p + MOVE_STATE), game.u32(p + INPUT_WORD)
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
    print('\nMoves that started on a 13f EWGF input:')
    for s in sides:
        for move, count in hits[s].most_common():
            print('  P%d  move %d  x%d' % (s + 1, move, count))
        if not hits[s]:
            print('  P%d  none' % (s + 1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
