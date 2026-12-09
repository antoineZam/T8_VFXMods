#!/usr/bin/env python3
"""Install Mishima PEWGF spark: Kazuya's blue spark on a perfect (13f) EWGF for every Mishima,
and on Reina's perfect EWGK.

Standalone: once T8Mods is in the game folder (installed once by T8VFX), this sets it up to run
only this mod. The T8VFX app and its other mods are not needed any more:
  1. patches the T8Mods dll (T8Mods.asi or dsound.dll) to add `condition = ewgf_13f` and
     `condition = perfect_df3` (patch_t8mods.py; the original is kept as <dll>.orig, and a dll
     patched by an older version of the patch is updated from it),
  2. writes T8Mods.rules from mod/pewgf.json: one rule per Mishima and per extra move, nothing else,
  3. writes T8Mods.ini: this mod's settings (values you changed are kept on a new run) and the
     mods built into the T8Mods dll switched off (T8VFX's other mods are rules: they go with
     its T8Mods.rules).
The T8VFX versions of T8Mods.rules / T8Mods.ini are saved as *.t8vfx first; --uninstall puts
them and the original dll back. Nothing is written until every check passed.

Usage:
    python install.py                       find TEKKEN 8 through Steam
    python install.py --game "<TEKKEN 8 folder or its Win64 folder>"
    python install.py --status              say what is installed, change nothing
    python install.py --uninstall           back to the T8VFX setup
Exit code: 0 done, 1 something to do first (message says what), 2 error.
"""
import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import patch_t8mods  # noqa: E402
import t8env  # noqa: E402

MOD_JSON = os.path.join(HERE, 'mod', 'pewgf.json')
TAG = 'written by mishima-pewgf'
DLL_NAMES = ('T8Mods.asi', 'dsound.dll')
PAUSED = 'T8Mods.asi.paused'
BACKUP = '.t8vfx'
MAX_RULES = 32                         # T8Mods: "more than 32 rules: the extra ones are ignored"
SETTING_KEYS = ('color', 'delay', 'until_end', 'duration', 'scale', 'every', 'max')
CONDITIONS = ('ewgf_13f', 'perfect_df3')   # what patch_t8mods.py adds to T8Mods
ERROR_SHARING_VIOLATION = 32


class InstallError(Exception):
    def __init__(self, message, code=1):
        super().__init__(message)
        self.code = code


# ---- the mod ------------------------------------------------------------------------------------
def sparks(mod):
    """Every spark rule: each fighter's 13f EWGF, then its other moves ("moves" in pewgf.json, which
    change any of these fields), as dicts: fighter, key, prefix (the rule's and the ini keys' prefix),
    what, move, before, condition, socket ('hand' = the rule's hand, else a bone such as L_Foot),
    settings (the defaults, then the fighter's, then the move's)."""
    out = []
    for f in mod['fighters']:
        ewgf = dict(key='pewgf', what='13f EWGF', move=f['electric'], before=f.get('before', []),
                    condition='ewgf_13f', socket='hand')
        for s in [ewgf] + [dict(ewgf, **m) for m in f.get('moves', [])]:
            out.append(dict(s, fighter=f, prefix='%s_%s' % (f['key'], s['key']),
                            settings={**mod['settings'], **f.get('settings', {}), **s.get('settings', {})}))
    return out


def load_mod(path=MOD_JSON):
    with open(path, encoding='utf-8') as f:
        mod = json.load(f)
    keys = [f['key'] for f in mod['fighters']]
    rules = sparks(mod)
    prefixes = [s['prefix'] for s in rules]
    if len(set(keys)) != len(keys) or len(set(prefixes)) != len(prefixes) \
            or not all(re.fullmatch(r'[a-z0-9_]+', p) for p in prefixes):
        raise InstallError('%s: fighter and move keys must be unique, lowercase letters, digits and _' % path, 2)
    if not all(re.fullmatch(r'[a-z0-9_]+', k) for k in mod['t8mods_own_mods']):
        raise InstallError('%s: t8mods_own_mods must be ini keys (lowercase letters, digits and _)' % path, 2)
    if len(rules) > MAX_RULES:
        raise InstallError('%s: T8Mods reads %d rules at most' % (path, MAX_RULES), 2)
    for s in rules:
        if not (isinstance(s['move'], int) and s['move'] > 0 and s['fighter']['class'].startswith('BP_Character_')
                and s['condition'] in CONDITIONS and re.fullmatch(r'[A-Za-z0-9_]+', s['socket'])):
            raise InstallError('%s: bad entry for %s (condition: %s)' % (path, s['prefix'], ' / '.join(CONDITIONS)), 2)
        color = s['settings']['color']
        if color not in mod['effects']:
            raise InstallError('%s: %s: color %r is not one of %s' % (path, s['prefix'], color, ', '.join(mod['effects'])), 2)
    return mod


def effect_set(color, socket):
    """The [set] name of an effect colour on a socket."""
    return 'pewgf_' + color + ('' if socket == 'hand' else '_' + socket.lower())


def render_rules(mod):
    rules = sparks(mod)
    lines = ['; =====================================================================',
             ';  T8Mods.rules - %s (install.py). Do not edit here:' % TAG,
             ';  change mishima-pewgf/mod/pewgf.json, then run install.py again.',
             ';  %s: %s.' % (mod['name'], mod['description']),
             ';  condition = ewgf_13f / perfect_df3 are added to T8Mods by patch_t8mods.py: a perfect',
             ';  input, f, n or d, df+2 / df+3 on three frames in a row (ewgf_13f = the 13f check of',
             ';  Kazuya / Devil Jin, perfect_df3 = the same check on button 3).',
             '; =====================================================================',
             'format = 1', '']
    for socket in dict.fromkeys(s['socket'] for s in rules):
        for color, path in mod['effects'].items():
            lines += ['[set %s]' % effect_set(color, socket), 'part = %s @ %s' % (path, socket), '']
    for s in rules:
        p = s['prefix']
        choice = ', '.join('%s=%s' % (c, effect_set(c, s['socket'])) for c in mod['effects'])
        before = ' / '.join(map(str, s['before']))
        lines += ['[rule %s]' % p,
                  'name            = %s - %s spark (%s)' % (s['fighter']['name'], s['key'].upper(), s['what']),
                  'ini_prefix      = %s' % p,
                  'character       = %s' % s['fighter']['class'],
                  'move            = %d%s' % (s['move'], ('      ; electric (%s -> %d)' % (before, s['move']))
                                              if before else ''),
                  'delay           = %s' % s['settings']['delay'],
                  'effect          = %s' % effect_set(s['settings']['color'], s['socket']),
                  'choice          = %s_color : %s' % (p, choice),
                  'hand            = right',
                  'sound           = %s' % mod['sound'],
                  'sound_when      = part2',
                  'condition       = %s' % s['condition'],
                  'stop            = move_end',
                  'repeat_switch   = yes',
                  'duration_switch = yes',
                  'scale_switch    = yes',
                  'max_switch      = yes',
                  'access          = free',
                  '']
    return '\n'.join(lines)


INI_LINE = re.compile(r'^\s*([A-Za-z0-9_]+)\s*=\s*(.*?)\s*$')


def parse_ini(text):
    values = {}
    for line in text.split('\n'):
        m = INI_LINE.match(line)
        if m:
            values[m.group(1)] = m.group(2).split(';')[0].strip()
    return values


def render_ini(mod, current):
    """The whole T8Mods.ini. current = values already there (kept for this mod's keys).
    mod['t8mods_own_mods'] = the on/off keys of the mods built into the supported T8Mods dlls."""
    rules = sparks(mod)
    lines = ['; =====================================================',
             ';  T8Mods.ini - %s: only %s is on.' % (TAG, mod['name']),
             ';  Change a value -> save (Ctrl+S): applied by itself in game.',
             ';  install.py keeps the values you changed here when it runs again.',
             '; =====================================================',
             '',
             '; pause = mods stay off on a TEKKEN version T8Mods does not know (safe) / try = try anyway',
             'unknown_build = %s' % current.get('unknown_build', 'pause'),
             '',
             '; ---------------- %s ----------------' % mod['name'].upper(),
             '; <fighter>_pewgf (13f EWGF)%s = 1 on / 0 off ;'
             % ''.join(', %s (%s)' % (s['prefix'], s['what']) for s in rules if s['key'] != 'pewgf'),
             '; _color = %s ; _delay = frames after the electric starts ;' % ' / '.join(mod['effects']),
             '; _until_end 1 = until the move ends / 0 = _duration game frames (1-120) ; _scale 0.5-3 ;',
             '; _every = frames between two sparks (0 once, 2-10) ; _max = sparks per move (1-50)']
    for s in rules:
        p = s['prefix']
        lines += ['; %s - %s' % (s['fighter']['name'], s['what']), '%s = %s' % (p, current.get(p, '1'))]
        lines += ['%s_%s = %s' % (p, k, current.get('%s_%s' % (p, k), s['settings'][k])) for k in SETTING_KEYS]
    lines += ['', '; ---------------- MODS BUILT INTO T8MODS: OFF (this install only runs %s;' % mod['name'],
              ";                  T8VFX's other mods are rules, not in T8Mods.rules any more) ----------------"]
    lines += ['%s = 0' % k for k in mod['t8mods_own_mods']]
    return '\n'.join(lines) + '\n'


# ---- files in the game folder -------------------------------------------------------------------
def read_text(path):
    """(text with \\n line ends, the file's line end), any encoding T8VFX or a text editor writes."""
    raw = open(path, 'rb').read()
    for enc in ('utf-8-sig', 'cp1252', 'latin-1'):    # latin-1 decodes any byte
        try:
            text = raw.decode(enc)
            break
        except UnicodeDecodeError:
            continue
    newline = '\r\n' if '\r\n' in text else '\n'
    return text.replace('\r\n', '\n'), newline


def write_text(path, text, newline):
    patch_t8mods.atomic_write(path, text.replace('\n', newline).encode('utf-8'))


def is_ours(text):
    return TAG in text[:400]


def scan_dlls(win64):
    """[(name, path, patch, state)] of the T8Mods dlls there; state original / patched / unknown."""
    found = []
    for name in DLL_NAMES + (PAUSED,):
        path = os.path.join(win64, name)
        if not os.path.isfile(path):
            continue
        data, patch, state = patch_t8mods.read_dll(path)
        if state == 'unknown' and b'T8Mods.rules' not in data:
            continue                       # another program's dsound.dll: not ours to touch
        found.append((name, path, patch, state))
    return found


def check_closed(dlls):
    if t8env.process_running(t8env.GAME_EXE):
        raise InstallError('Close TEKKEN 8 first.')
    if t8env.process_running(t8env.T8VFX_EXE):
        raise InstallError('Quit T8VFX first (right-click its icon near the clock -> Quit T8VFX): '
                           'while it runs it puts its own T8Mods files back.')
    for name, path, patch, state in dlls:
        try:
            open(path, 'r+b').close()
        except OSError as e:
            if getattr(e, 'winerror', None) == ERROR_SHARING_VIOLATION:
                raise InstallError('%s is in use by another program: close TEKKEN 8 first.' % name)
            raise InstallError('%s cannot be written: %s' % (name, e), 2)


def active_t8mods(win64, dlls):
    """The T8Mods dlls the game loads, all of a supported build, or InstallError."""
    active = [d for d in dlls if d[0] != PAUSED]
    if not active:
        if any(d[0] == PAUSED for d in dlls):
            raise InstallError('T8Mods is paused by T8VFX (TEKKEN was updated and T8Mods does not know this '
                               'version yet): open T8VFX once so it updates T8Mods, quit it, then run this again.')
        raise InstallError('T8Mods is not installed in %s: install it once with T8VFX (red Install button), '
                           'quit T8VFX, then run this again.' % win64)
    unknown = [d for d in active if d[3] == 'unknown']
    if unknown:
        raise InstallError('%s is a T8Mods build the patch does not support yet (supported: %s). '
                           'It has to be ported first (see tools/build_patch.py).'
                           % (', '.join(d[0] for d in unknown), patch_t8mods.supported_versions()))
    if not os.path.isfile(os.path.join(win64, 'T8Mods.game')):
        raise InstallError('T8Mods.game is missing in %s: reinstall T8Mods with T8VFX.' % win64)
    return active


def install(win64, mod):
    dlls = scan_dlls(win64)
    check_closed(dlls)
    active = active_t8mods(win64, dlls)
    rules_path = os.path.join(win64, 'T8Mods.rules')
    ini_path = os.path.join(win64, 'T8Mods.ini')
    # read everything first: nothing is written if a file cannot be read
    rules_now = read_text(rules_path) if os.path.isfile(rules_path) else ('', '\n')
    ini_now = read_text(ini_path) if os.path.isfile(ini_path) else ('', '\r\n')
    rules = render_rules(mod)
    ini = render_ini(mod, parse_ini(ini_now[0]))
    for name, path, patch, state in active:
        if state == 'outdated':                # patched again from its .orig: it must be there
            try:
                patch_t8mods.read_backup(path, patch)
            except patch_t8mods.PatchError as e:
                raise InstallError(str(e), 2)

    for name, path, patch, state in active:
        patch_t8mods.patch_file(path)
        print('%s: T8Mods v%s, %s' % (name, patch.version, patch_t8mods.DONE_TEXT[state]))
    for path, (text, newline) in ((rules_path, rules_now), (ini_path, ini_now)):
        if text and not is_ours(text):
            patch_t8mods.atomic_write(path + BACKUP, open(path, 'rb').read())     # byte for byte
            print('%s: T8VFX version saved as %s' % (os.path.basename(path), os.path.basename(path + BACKUP)))
    write_text(rules_path, rules, '\n')
    write_text(ini_path, ini, '\r\n')
    rules = sparks(mod)
    print('T8Mods.rules: %d rules (%s)' % (len(rules), ', '.join('%s %s' % (s['fighter']['name'], s['what'])
                                                                  for s in rules)))
    print('T8Mods.ini: %s settings, T8Mods\' built-in mods off' % mod['name'])
    print('Done. Do not open T8VFX any more: it would put its own files back (then run this again).')


def uninstall(win64):
    dlls = scan_dlls(win64)
    check_closed(dlls)
    failed = False
    for name, path, patch, state in dlls:
        if name == PAUSED:
            print('%s: T8Mods is paused by T8VFX, left as it is (T8VFX replaces it when it updates T8Mods)' % name)
            continue
        try:
            restored = patch_t8mods.restore_file(path)
            if restored:
                print('%s: original T8Mods v%s back' % (name, restored.version))
        except patch_t8mods.PatchError as e:
            print('error: %s' % e)
            failed = True
    for base in ('T8Mods.rules', 'T8Mods.ini'):
        path = os.path.join(win64, base)
        backup = path + BACKUP
        current = read_text(path)[0] if os.path.isfile(path) else ''
        if current and not is_ours(current):
            print('%s: not written by this mod (T8VFX already replaced it), left as it is' % base)
        elif os.path.isfile(backup):
            patch_t8mods.atomic_write(path, open(backup, 'rb').read())           # byte for byte
            os.remove(backup)
            print('%s: T8VFX version back' % base)
        elif current:
            print('error: %s was written by this mod and there is no %s to put back' % (base, os.path.basename(backup)))
            failed = True
    if failed:
        raise InstallError('uninstall incomplete (see the errors above)', 2)
    print('Done. Open T8VFX to use its mods again.')


def status(win64):
    dlls = scan_dlls(win64)
    for name, path, patch, state in dlls:
        print('%-18s %s' % (name, 'not a supported T8Mods build' if state == 'unknown' else
                            'T8Mods v%s, %s' % (patch.version, patch_t8mods.STATE_TEXT[state])))
    if not dlls:
        print('T8Mods is not installed')
    for base in ('T8Mods.rules', 'T8Mods.ini'):
        path = os.path.join(win64, base)
        if os.path.isfile(path):
            print('%-18s %s%s' % (base, 'written by this mod' if is_ours(read_text(path)[0]) else 'T8VFX version',
                                  ' (T8VFX version saved)' if os.path.isfile(path + BACKUP) else ''))
    for exe, what in ((t8env.GAME_EXE, 'TEKKEN 8'), (t8env.T8VFX_EXE, 'T8VFX')):
        if t8env.process_running(exe):
            print('%s is running' % what)


def main(argv=None):
    ap = argparse.ArgumentParser(description='Install Mishima PEWGF spark (standalone, on the T8Mods engine).')
    ap.add_argument('--game', help='TEKKEN 8 folder, or its Polaris/Binaries/Win64 folder')
    group = ap.add_mutually_exclusive_group()
    group.add_argument('--uninstall', action='store_true', help='original dll and T8VFX files back')
    group.add_argument('--status', action='store_true', help='say what is installed, change nothing')
    args = ap.parse_args(argv)

    win64 = t8env.find_win64(args.game)
    if not win64:
        print('TEKKEN 8 was not found%s: pass --game' % (' in ' + args.game if args.game else ''))
        return 1
    try:
        if args.status:
            status(win64)
        elif args.uninstall:
            uninstall(win64)
        else:
            install(win64, load_mod())
    except InstallError as e:
        print(('error: %s' if e.code == 2 else '%s') % e)
        return e.code
    except (OSError, ValueError, KeyError, patch_t8mods.PatchError) as e:
        print('error: %s' % e)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
