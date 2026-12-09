#!/usr/bin/env python3
"""Scenario tests of install.py on throwaway copies of a T8VFX setup (never the real game folder).

Developer tool, Python stdlib only:
    python tools/test_install.py <folder with T8VFX's T8Mods.asi, .rules, .ini, .game> [...]
One folder per T8Mods build (copies of %LOCALAPPDATA%/T8VFX/content/t8mods, for instance).
Checks: fresh install, values kept on a rerun, uninstall back to the T8VFX files byte for byte,
an unsupported / paused / missing T8Mods, TEKKEN 8 or T8VFX running, a read-only dll, two dll
copies, another program's dsound.dll, an ANSI T8Mods.ini.
"""
import contextlib
import hashlib
import io
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import install  # noqa: E402
import patch_t8mods  # noqa: E402
import t8env  # noqa: E402

RUNNING = set()
t8env.process_running = lambda exe: exe in RUNNING     # pretend: only what a test says is running
ROOT = tempfile.mkdtemp(prefix='mishima-pewgf-test-')
SRC = {}
for folder in sys.argv[1:]:
    _, patch, state = patch_t8mods.read_dll(os.path.join(folder, 'T8Mods.asi'))
    if state != 'original':
        raise SystemExit('%s: not an unpatched supported T8Mods.asi' % folder)
    SRC[patch.version] = folder
if not SRC:
    raise SystemExit(__doc__)
LATEST = max(SRC, key=lambda v: [int(x) for x in v.split('.')])
fails = []


def sha(p):
    return hashlib.sha256(open(p, 'rb').read()).hexdigest()[:12]


def game(name, version=LATEST, dll='T8Mods.asi'):
    w = os.path.join(ROOT, name, 'Polaris', 'Binaries', 'Win64')
    os.makedirs(w)
    open(os.path.join(w, t8env.GAME_EXE), 'wb').close()
    src = SRC[version]
    shutil.copy(os.path.join(src, 'T8Mods.asi'), os.path.join(w, dll))
    for f in ('T8Mods.rules', 'T8Mods.game'):
        shutil.copy(os.path.join(src, f), w)
    ini = open(os.path.join(src, 'T8Mods.ini'), 'rb').read().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n')
    open(os.path.join(w, 'T8Mods.ini'), 'wb').write(ini)   # T8VFX writes the ini in CRLF
    return w


def run(*args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = install.main(list(args))
    return rc, out.getvalue().strip()


def expect(cond, what, detail=''):
    print(('  ok   ' if cond else '  FAIL ') + what + ('' if cond else '  <<< ' + detail[:300]))
    if not cond:
        fails.append(what)


for version in sorted(SRC):
    print('== fresh install on a T8VFX setup, T8Mods', version)
    w = game('fresh-' + version, version)
    before = {f: open(os.path.join(w, f), 'rb').read() for f in ('T8Mods.asi', 'T8Mods.rules', 'T8Mods.ini')}
    rc, out = run('--game', w)
    expect(rc == 0, 'install rc 0', out)
    p = patch_t8mods.load_patches()
    expect(sha(os.path.join(w, 'T8Mods.asi')) == [x for x in p.values() if x.version == version][0].patched_sha256[:12], 'dll patched')
    mod = install.load_mod()
    expect(all(b'\0' + k.encode() + b'\0' in before['T8Mods.asi'] for k in mod['t8mods_own_mods']),
           "every switch of t8mods_own_mods is a key this T8Mods build reads")
    rules = open(os.path.join(w, 'T8Mods.rules'), encoding='utf-8').read()
    lines = rules.split('\n')
    expect(rules.count('[rule ') == 6 and lines.count('condition       = ewgf_13f') == 5
           and lines.count('condition       = perfect_df3') == 1, '6 rules: 5 ewgf_13f, 1 perfect_df3')
    for move in (1801, 1791, 1845, 1776, 1937, 1861):
        expect('move            = %d' % move in rules, 'rule for move %d' % move)
    ini_raw = open(os.path.join(w, 'T8Mods.ini'), 'rb').read()
    ini = install.parse_ini(ini_raw.decode())
    expect(ini_raw.count(b'\r\n') == ini_raw.count(b'\n'), 'ini written in CRLF')
    others = {k: v for k, v in ini.items()
              if k != 'unknown_build' and not k.startswith(tuple(s['prefix'] for s in install.sparks(mod)))}
    expect(others == {k: '0' for k in mod['t8mods_own_mods']} and 'kazuya_open_air_electric' in others,
           "T8Mods' built-in mods off, nothing else of T8VFX's ini (no setting forced to 0)", str(others))
    expect(ini.get('jin_pewgf') == '1' and ini.get('jin_pewgf_scale') == '1.5' and ini.get('devil_jin_pewgf_color') == 'red'
           and ini.get('kazuya_pewgf_color') == 'blue' and ini.get('reina_pewgk') == '1'
           and ini.get('reina_pewgk_color') == 'blue', 'mod settings at their defaults (Devil Jin red, Reina EWGK on)')
    dj_rule = rules.split('[rule devil_jin_pewgf]')[1].split('[rule ')[0]
    expect('effect          = pewgf_red' in dj_rule and lines.count('effect          = pewgf_blue') == 4,
           'Devil Jin rule red, the 4 other EWGF rules blue')
    ewgk_rule = rules.split('[rule reina_pewgk]')[1].split('[rule ')[0]
    expect('effect          = pewgf_blue_l_foot' in ewgk_rule and 'blue=pewgf_blue_l_foot, red=pewgf_red_l_foot' in ewgk_rule
           and '[set pewgf_blue_l_foot]\npart = ' in rules and ' @ L_Foot\n' in rules,
           'Reina EWGK rule: blue spark on the left foot (sets @ L_Foot)')
    expect(open(os.path.join(w, 'T8Mods.rules.t8vfx'), 'rb').read() == before['T8Mods.rules'], 'T8VFX rules saved byte for byte')
    expect(open(os.path.join(w, 'T8Mods.ini.t8vfx'), 'rb').read() == before['T8Mods.ini'], 'T8VFX ini saved byte for byte')

    print('== second run keeps the values you changed')
    t = open(os.path.join(w, 'T8Mods.ini'), 'rb').read().replace(b'reina_pewgf_scale = 1.5', b'reina_pewgf_scale = 2.4')
    open(os.path.join(w, 'T8Mods.ini'), 'wb').write(t)
    rc, out = run('--game', w)
    ini = install.parse_ini(open(os.path.join(w, 'T8Mods.ini'), encoding='utf-8').read())
    expect(rc == 0 and ini.get('reina_pewgf_scale') == '2.4', 'edited value kept', out)
    expect(open(os.path.join(w, 'T8Mods.ini.t8vfx'), 'rb').read() == before['T8Mods.ini'], 'T8VFX backup untouched on rerun')

    print('== uninstall puts the T8VFX setup back')
    rc, out = run('--game', w, '--uninstall')
    expect(rc == 0, 'uninstall rc 0', out)
    for f, data in before.items():
        expect(open(os.path.join(w, f), 'rb').read() == data, '%s back byte for byte' % f)
    expect(not os.path.exists(os.path.join(w, 'T8Mods.rules.t8vfx')), 'backups removed after restore')

print('== a dll patched by an older version of the patch is updated from its .orig')
latest = next(p for p in patch_t8mods.PATCHES.values() if p.version == LATEST)
w = game('older-patch')
dll, orig = os.path.join(w, 'T8Mods.asi'), os.path.join(w, 'T8Mods.asi.orig')
shutil.copy(dll, orig)
open(dll, 'ab').write(b'patched by an older mishima-pewgf')
latest.older.add(hashlib.sha256(open(dll, 'rb').read()).hexdigest())
rc, out = run('--game', w, '--status')
expect(rc == 0 and 'older version' in out, '--status: older patch', out)
rc, out = run('--game', w)
expect(rc == 0 and 'patch updated' in out and sha(dll) == latest.patched_sha256[:12]
       and sha(orig) == latest.original_sha256[:12], 'install: patched again from .orig, .orig kept', out)
open(dll, 'wb').write(open(orig, 'rb').read() + b'patched by an older mishima-pewgf')
rc, out = run('--game', w, '--uninstall')
expect(rc == 0 and sha(dll) == latest.original_sha256[:12], 'uninstall: original back from .orig', out)
w = game('older-patch-no-orig')
dll = os.path.join(w, 'T8Mods.asi')
open(dll, 'ab').write(b'patched by an older mishima-pewgf')
before = {f: open(os.path.join(w, f), 'rb').read() for f in ('T8Mods.asi', 'T8Mods.rules', 'T8Mods.ini')}
rc, out = run('--game', w)
expect(rc == 2 and '.orig' in out and all(open(os.path.join(w, f), 'rb').read() == data for f, data in before.items()),
       'install without .orig: refused with the reason, nothing written', out)

print('== T8VFX came back over us (its files + an unknown newer dll)')
w = game('t8vfx-again')
run('--game', w)
shutil.copy(os.path.join(SRC[LATEST], 'T8Mods.rules'), w)
open(os.path.join(w, 'T8Mods.asi'), 'ab').write(b'newer build')
rc, out = run('--game', w)
expect(rc == 1 and 'does not support' in out and 'T8Mods.rules' not in out, 'install refuses an unsupported T8Mods, writes nothing', out)
rc, out = run('--game', w, '--uninstall')
expect(rc == 0 and 'left as it is' in out, 'uninstall still works with an unknown dll', out)

print('== messages')
w = game('nodll'); os.remove(os.path.join(w, 'T8Mods.asi'))
rc, out = run('--game', w); expect(rc == 1 and 'not installed' in out, 'no T8Mods', out)
w = game('paused'); os.rename(os.path.join(w, 'T8Mods.asi'), os.path.join(w, 'T8Mods.asi.paused'))
rc, out = run('--game', w); expect(rc == 1 and 'paused by T8VFX' in out, 'paused T8Mods', out)
w = game('running')
RUNNING.add(t8env.T8VFX_EXE); rc, out = run('--game', w); RUNNING.clear()
expect(rc == 1 and 'Quit T8VFX first' in out and sha(os.path.join(w, 'T8Mods.asi')) == sha(os.path.join(SRC[LATEST], 'T8Mods.asi')),
       'T8VFX running: refused, nothing written', out)
RUNNING.add(t8env.GAME_EXE); rc, out = run('--game', w); RUNNING.clear()
expect(rc == 1 and 'Close TEKKEN 8' in out, 'game running: refused', out)
os.chmod(os.path.join(w, 'T8Mods.asi'), 0o444)
rc, out = run('--game', w)
expect(rc == 2 and 'cannot be written' in out, 'read-only dll: real reason, not "close TEKKEN"', out)
os.chmod(os.path.join(w, 'T8Mods.asi'), 0o666)

print('== several dlls, foreign dsound.dll, ANSI ini')
w = game('both'); shutil.copy(os.path.join(SRC[LATEST], 'T8Mods.asi'), os.path.join(w, 'dsound.dll'))
rc, out = run('--game', w)
expect(rc == 0 and out.count(patch_t8mods.DONE_TEXT['original']) == 2, 'T8Mods.asi and dsound.dll both patched', out)
w = game('foreign'); open(os.path.join(w, 'dsound.dll'), 'wb').write(b'MZ another program')
rc, out = run('--game', w)
expect(rc == 0 and open(os.path.join(w, 'dsound.dll'), 'rb').read() == b'MZ another program', 'foreign dsound.dll left alone', out)
w = game('ansi'); open(os.path.join(w, 'T8Mods.ini'), 'ab').write('; réglage été\r\n'.encode('cp1252'))
rc, out = run('--game', w)
expect(rc == 0, 'ANSI ini with accents: installs', out)
rc, out = run('--game', w, '--uninstall')
expect(rc == 0 and 'réglage été'.encode('cp1252') in open(os.path.join(w, 'T8Mods.ini'), 'rb').read(), 'ANSI ini: back byte for byte', out)
rc, out = run('--game', w, '--status'); expect(rc == 0 and 'T8VFX version' in out, '--status', out)

print('\n%d failure(s)' % len(fails) if fails else '\nall install tests passed')
