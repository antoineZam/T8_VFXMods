#!/usr/bin/env python3
"""Install the t8mods-ext additions into an existing T8Mods install (TEKKEN 8).

T8VFX installs T8Mods; this then:
  1. patches the T8Mods dll (T8Mods.asi or dsound.dll) with patch_t8mods.py,
  2. puts every *.rules file of this folder at the end of T8Mods.rules,
     between marker lines (re-running replaces that block, nothing else),
  3. adds the keys of every *.ini file of this folder to T8Mods.ini when they are
     missing (the values already there are kept).
Run it again after T8VFX updated T8Mods. In T8VFX, "Block updates" keeps these
files as they are.

Usage:
    python install.py                       find TEKKEN 8 through Steam
    python install.py --game "<TEKKEN 8 folder or its Win64 folder>"
    python install.py --uninstall           original dll back, blocks removed
"""
import argparse
import glob
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import patch_t8mods  # noqa: E402
WIN64 = os.path.join('Polaris', 'Binaries', 'Win64')
DLL_NAMES = ('T8Mods.asi', 'dsound.dll')
MAX_RULES = 32   # T8Mods: "more than 32 rules: the extra ones are ignored"
INI_KEY = re.compile(r'^\s*([A-Za-z0-9_]+)\s*=')


def steam_libraries():
    roots = []
    try:
        import winreg
        for hive, key, value in ((winreg.HKEY_CURRENT_USER, r'Software\Valve\Steam', 'SteamPath'),
                                 (winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\WOW6432Node\Valve\Steam', 'InstallPath')):
            try:
                with winreg.OpenKey(hive, key) as k:
                    roots.append(winreg.QueryValueEx(k, value)[0])
            except OSError:
                pass
    except ImportError:
        pass
    libs = []
    for root in roots:
        libs.append(root)
        try:
            vdf = open(os.path.join(root, 'steamapps', 'libraryfolders.vdf'), encoding='utf-8').read()
            libs += [p.replace('\\\\', '\\') for p in re.findall(r'"path"\s+"([^"]+)"', vdf)]
        except OSError:
            pass
    return libs


def find_win64(game):
    candidates = [game, os.path.join(game, WIN64)] if game else \
        [os.path.join(lib, 'steamapps', 'common', 'TEKKEN 8', WIN64) for lib in steam_libraries()]
    for path in candidates:
        if os.path.isfile(os.path.join(path, 'Polaris-Win64-Shipping.exe')):
            return path
    return None


def find_dll(win64):
    """The installed T8Mods dll: (path, patch, state) or None."""
    for name in DLL_NAMES:
        path = os.path.join(win64, name)
        if os.path.isfile(path):
            patch, state = patch_t8mods.find_patch(open(path, 'rb').read())
            if patch:
                return path, patch, state
    return None


def read(path):
    """The file's text with \\n line ends, and its own line end."""
    raw = open(path, 'rb').read().decode('utf-8')
    newline = '\r\n' if '\r\n' in raw else '\n'
    return raw.replace('\r\n', '\n'), newline


def write(path, text, newline='\n'):
    with open(path + '.tmp', 'wb') as f:
        f.write(text.replace('\n', newline).encode('utf-8'))
    os.replace(path + '.tmp', path)


def marker(name, end=False):
    return '; %s t8mods-ext: %s' % ('<<<' if end else '>>>', name)


def strip_block(text, name):
    pattern = r'\n*%s\n.*?%s\n?' % (re.escape(marker(name)), re.escape(marker(name, True)))
    return re.sub(pattern, '\n', text, flags=re.S)


def install_rules(path, fragments, remove=False):
    """Replace the fragments' blocks at the end of T8Mods.rules: (rule count, undefined effect sets)."""
    text, newline = read(path)
    for frag in fragments:
        name = os.path.basename(frag)
        text = strip_block(text, name)
        if not remove:
            body = read(frag)[0].strip('\n')
            text = text.rstrip('\n') + '\n\n' + '\n'.join([marker(name), body, marker(name, True)]) + '\n'
    write(path, text, newline)
    rules = re.findall(r'^\s*\[rule\s', text, flags=re.M)
    sets = set(re.findall(r'^\s*\[set\s+(\S+?)\s*\]', text, flags=re.M))
    effects = set(re.findall(r'^\s*effect\s*=\s*(\S+)', text, flags=re.M))
    return len(rules), effects - sets


def ini_key(line):
    m = INI_KEY.match(line)
    return m.group(1) if m else None


def install_ini(path, fragments, remove=False):
    """Add the fragments' keys missing from T8Mods.ini inside a marker block; values already set stay."""
    text, newline = read(path)
    added = []
    for frag in fragments:
        name = os.path.basename(frag)
        if remove:
            text = strip_block(text, name)
            continue
        lines = text.split('\n')
        have = set(filter(None, map(ini_key, lines)))
        new = [ln for ln in read(frag)[0].strip('\n').split('\n') if ini_key(ln) not in have]
        keys = [k for k in map(ini_key, new) if k]
        if not keys:
            continue
        if marker(name, True) in lines:   # block already there (keys added later): append inside it
            at = lines.index(marker(name, True))
            lines[at:at] = [ln for ln in new if ini_key(ln)]
        else:
            while lines and lines[-1] == '':
                lines.pop()
            lines += ['', marker(name)] + new + [marker(name, True), '']
        text = '\n'.join(lines)
        added += keys
    write(path, text, newline)
    return added


def game_running(dll):
    try:
        open(dll, 'r+b').close()   # a dll loaded by the game cannot be opened for writing
        return False
    except OSError:
        return True


def main(argv=None):
    ap = argparse.ArgumentParser(description='Install t8mods-ext into TEKKEN 8 (T8Mods).')
    ap.add_argument('--game', help='TEKKEN 8 folder, or its Polaris/Binaries/Win64 folder')
    ap.add_argument('--uninstall', action='store_true', help='remove what this installed')
    args = ap.parse_args(argv)

    win64 = find_win64(args.game)
    if not win64:
        print('TEKKEN 8 was not found%s: pass --game' % (' in ' + args.game if args.game else ''))
        return 1
    found = find_dll(win64)
    if not found:
        print('No known T8Mods dll in %s: install T8Mods with T8VFX first (this works with T8Mods %s)'
              % (win64, ', '.join('v' + p.version for p in patch_t8mods.PATCHES.values())))
        return 1
    dll, patch, state = found
    if game_running(dll):
        print('Close TEKKEN 8 first (%s is in use)' % os.path.basename(dll))
        return 1
    rules_path = os.path.join(win64, 'T8Mods.rules')
    ini_path = os.path.join(win64, 'T8Mods.ini')
    rules = sorted(glob.glob(os.path.join(HERE, '*.rules')))
    inis = sorted(glob.glob(os.path.join(HERE, '*.ini')))

    if args.uninstall:
        backup = dll + '.orig'
        if state == 'patched' and os.path.isfile(backup):
            shutil.copyfile(backup, dll)
            print('%s: original T8Mods v%s back' % (os.path.basename(dll), patch.version))
        if os.path.isfile(rules_path):
            install_rules(rules_path, rules, remove=True)
        if os.path.isfile(ini_path):
            install_ini(ini_path, inis, remove=True)
        print('t8mods-ext removed from %s' % win64)
        return 0

    for path in (rules_path, ini_path):
        if not os.path.isfile(path):
            print('%s is missing: reinstall T8Mods with T8VFX' % path)
            return 1
    if state == 'original':
        if patch_t8mods.main([dll]) != 0:
            return 2
    else:
        print('%s: T8Mods v%s, ewgf_13f already added' % (dll, patch.version))
    count, missing = install_rules(rules_path, rules)
    print('T8Mods.rules: %s (%d rules)' % (', '.join(map(os.path.basename, rules)) or 'no rule file here', count))
    if count > MAX_RULES:
        print('warning: T8Mods reads %d rules at most, the last %d are ignored' % (MAX_RULES, count - MAX_RULES))
    if missing:
        print('warning: effect set(s) not defined in T8Mods.rules: %s' % ', '.join(sorted(missing)))
    added = install_ini(ini_path, inis)
    print('T8Mods.ini: %s' % ('added ' + ', '.join(added) if added else 'nothing to add'))
    print('Done. T8Mods reads T8Mods.rules when TEKKEN 8 starts, T8Mods.ini each time it is saved.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
