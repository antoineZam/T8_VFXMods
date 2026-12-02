"""TEKKEN 8 / T8Mods environment shared by install.py and probe.py (Windows only, stdlib only).

  * find_win64()        the game's Polaris\\Binaries\\Win64 folder (Steam libraries, or a given path)
  * process_running()   is a program running (TEKKEN 8, T8VFX)
  * find_process()      its pid and main module base address
  * game_offsets()      the [offsets] T8Mods.game gives for the current TEKKEN patch
"""
import ctypes
import ctypes.wintypes as wt
import os
import re

GAME_EXE = 'Polaris-Win64-Shipping.exe'
T8VFX_EXE = 'T8VFX.exe'
WIN64 = os.path.join('Polaris', 'Binaries', 'Win64')

# player memory layout of the TEKKEN patch of 2026-11-11 and later, used when T8Mods.game is absent
DEFAULT_OFFSETS = dict(player_slots=0x30, move_state=0x550, game_frame=0x15C8, input_word=0x2964, move_frame=0x3B4)


def steam_libraries():
    roots = []
    try:
        import winreg
    except ImportError:
        return roots
    for hive, key, value in ((winreg.HKEY_CURRENT_USER, r'Software\Valve\Steam', 'SteamPath'),
                             (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\WOW6432Node\Valve\Steam', 'InstallPath')):
        try:
            with winreg.OpenKey(hive, key) as k:
                roots.append(winreg.QueryValueEx(k, value)[0])
        except OSError:
            pass
    libs = []
    for root in roots:
        libs.append(root)
        try:
            with open(os.path.join(root, 'steamapps', 'libraryfolders.vdf'), encoding='utf-8') as f:
                libs += [p.replace('\\\\', '\\') for p in re.findall(r'"path"\s+"([^"]+)"', f.read())]
        except OSError:
            pass
    return libs


def find_win64(game=None):
    """The folder holding the game exe (T8Mods lives there), or None."""
    candidates = [game, os.path.join(game, WIN64)] if game else \
        [os.path.join(lib, 'steamapps', 'common', 'TEKKEN 8', WIN64) for lib in steam_libraries()]
    for path in candidates:
        if os.path.isfile(os.path.join(path, GAME_EXE)):
            return os.path.normpath(path)
    return None


def game_offsets(win64):
    """[offsets] of T8Mods.game (player memory layout for this TEKKEN patch), else the defaults."""
    offsets = dict(DEFAULT_OFFSETS)
    try:
        with open(os.path.join(win64, 'T8Mods.game'), encoding='utf-8', errors='replace') as f:
            text = f.read()
    except (OSError, TypeError):
        return offsets
    section = re.search(r'^\[offsets\]\s*$(.*?)(?=^\[|\Z)', text, flags=re.M | re.S)
    if section:
        for key, value in re.findall(r'^\s*(\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+)', section.group(1), flags=re.M):
            offsets[key] = int(value, 0)
    return offsets


# ---- processes -------------------------------------------------------------------------------
TH32CS_SNAPPROCESS, TH32CS_SNAPMODULE, TH32CS_SNAPMODULE32 = 0x2, 0x8, 0x10
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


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


def _kernel32():
    k32 = ctypes.WinDLL('kernel32', use_last_error=True)
    k32.CreateToolhelp32Snapshot.argtypes = [wt.DWORD, wt.DWORD]
    k32.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
    for name, entry in (('Process32FirstW', PROCESSENTRY32W), ('Process32NextW', PROCESSENTRY32W),
                        ('Module32FirstW', MODULEENTRY32W)):
        getattr(k32, name).argtypes = [ctypes.c_void_p, ctypes.POINTER(entry)]
        getattr(k32, name).restype = wt.BOOL
    k32.CloseHandle.argtypes = [ctypes.c_void_p]
    k32.CloseHandle.restype = wt.BOOL
    return k32


def _snapshot(k32, flags, pid=0):
    handle = k32.CreateToolhelp32Snapshot(flags, pid)
    if not handle or handle == INVALID_HANDLE_VALUE:
        raise OSError('process list unavailable (error %d)' % ctypes.get_last_error())
    return handle


def find_pid(exe):
    """pid of the first process named exe, or None."""
    k32 = _kernel32()
    snap = _snapshot(k32, TH32CS_SNAPPROCESS)
    try:
        entry = PROCESSENTRY32W(dwSize=ctypes.sizeof(PROCESSENTRY32W))
        ok = k32.Process32FirstW(snap, ctypes.byref(entry))
        while ok:
            if entry.szExeFile.lower() == exe.lower():
                return entry.th32ProcessID
            ok = k32.Process32NextW(snap, ctypes.byref(entry))
    finally:
        k32.CloseHandle(snap)
    return None


def find_process(exe):
    """(pid, main module base or None) of the first process named exe, or (None, None)."""
    pid = find_pid(exe)
    if pid is None:
        return None, None
    k32 = _kernel32()
    try:
        snap = _snapshot(k32, TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    except OSError:
        return pid, None            # running, but its modules cannot be listed (rights, 32-bit Python)
    try:
        mod = MODULEENTRY32W(dwSize=ctypes.sizeof(MODULEENTRY32W))
        base = mod.modBaseAddr if k32.Module32FirstW(snap, ctypes.byref(mod)) else None
    finally:
        k32.CloseHandle(snap)
    return pid, base


def process_running(exe):
    try:
        return find_pid(exe) is not None
    except OSError:
        return False
