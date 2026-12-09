#!/usr/bin/env python3
"""Add `condition = ewgf_13f` and `condition = perfect_df3` to the T8Mods rules engine.

T8Mods (the dll T8VFX installs in TEKKEN 8) reads effect-on-a-move recipes from
T8Mods.rules, but its rules only know `condition = none | just_frame_df2`.
Kazuya's and Devil Jin's "13f EWGF" sparks use a check compiled in the dll
instead: f, then n (or d), then df+2 on three frames in a row.

This patch lets any rule use that same check, so a fighter's 13f EWGF effect is
a rule like the others:

    [rule heihachi_13f_ewgf]
    character = BP_Character_BEE_C
    move      = <the fighter's electric>
    condition = ewgf_13f
    ...

and `condition = perfect_df3` makes the same check on button 3 (f, n or d, df+3 on
three frames in a row: Reina's perfect EWGK, a 15f move, so not a "13f" one).

How, in the dll (addresses of T8Mods v2.2.32; patches.json has each supported build):
  * parser:  "ewgf_13f" and "perfect_df3" are accepted next to the other condition values
  * loader:  the rule's just-frame byte (0xd9) is 1 for just_frame_df2, 2 for ewgf_13f,
             3 for perfect_df3
  * runtime: when the rule's move starts, a 2 calls the dll's own 13f check
             (0x76980, the one behind kazuya_open_air_electric and
             devil_jin_open_air_electric) on the rule engine's 16-frame input
             history of that fighter, instead of the just-frame check; a 3 calls a
             copy of that check that takes the button as a parameter, with button 3.
             No input data (CPU / dummy side) = effect on every move, as for Kazuya.
The new code sits in unused bytes at the end of .text, the condition names and the
unwind info in unused bytes at the end of .rdata, with .pdata entries chained to
the functions the code runs in (the copied check is a leaf function: no entry). The
headers change only where they describe these: the .text / .rdata virtual sizes and
the exception directory size.
A dll patched by an older version of this patch is updated from its .orig.
The bytes come from patches.json, written by tools/build_patch.py from readable
assembly (see that file); tools/verify_patch.py checks them in an emulator.

Usage:
    python patch_t8mods.py <T8Mods.asi|dsound.dll>            patch in place (original kept as .orig)
    python patch_t8mods.py <file> -o <out>                    write the patched copy elsewhere
    python patch_t8mods.py <file> --check                     only say what the file is
    python patch_t8mods.py <file> --restore                   put the original back from .orig
Exit code: 0 done / nothing to do, 1 T8Mods build not supported, 2 error.
"""
import argparse
import hashlib
import json
import os
import struct
import sys


class Patch:
    """The patch for one T8Mods build (an entry of patches.json)."""

    def __init__(self, original_sha256, version, patched_sha256, writes, grow, pdata, older=()):
        self.original_sha256 = original_sha256
        self.version = version
        self.patched_sha256 = patched_sha256
        self.writes = writes      # (rva, original hex, new hex, what)
        self.grow = grow          # section name -> new VirtualSize
        self.pdata = pdata        # RUNTIME_FUNCTION entries appended to the exception directory
        self.older = set(older)   # sha256 of this build patched by older versions of the patch

    @classmethod
    def from_json(cls, original_sha256, entry):
        return cls(original_sha256, entry['version'], entry.get('patched_sha256'),
                   [(w['rva'], w['old'], w['new'], w['what']) for w in entry['writes']],
                   entry['grow'], [tuple(e) for e in entry['pdata']], entry.get('older_patched_sha256', ()))


PATCHES_JSON = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'patches.json')


def load_patches(path=PATCHES_JSON):
    """{sha256 of the original dll: Patch}, one per supported T8Mods build ({} if the file is missing)."""
    try:
        with open(path, encoding='utf-8') as f:
            return {sha: Patch.from_json(sha, entry) for sha, entry in json.load(f).items()}
    except FileNotFoundError:
        return {}


PATCHES = load_patches()


class PE:
    def __init__(self, data):
        self.data = bytearray(data)
        if self.data[:2] != b'MZ':
            raise ValueError('not a PE file')
        self.pe = struct.unpack_from('<I', self.data, 0x3c)[0]
        if self.data[self.pe:self.pe + 4] != b'PE\0\0':
            raise ValueError('not a PE file')
        n_sections, = struct.unpack_from('<H', self.data, self.pe + 6)
        opt_size, = struct.unpack_from('<H', self.data, self.pe + 20)
        self.opt = self.pe + 24
        if struct.unpack_from('<H', self.data, self.opt)[0] != 0x20b:
            raise ValueError('not a 64-bit PE file')
        self.sections = []
        for i in range(n_sections):
            off = self.opt + opt_size + i * 40
            name = self.data[off:off + 8].rstrip(b'\0').decode('latin1')
            vsize, va, rsize, raw = struct.unpack_from('<IIII', self.data, off + 8)
            self.sections.append(dict(name=name, header=off, vsize=vsize, va=va, rsize=rsize, raw=raw))

    def section(self, name):
        return next(s for s in self.sections if s['name'] == name)

    def offset(self, rva, size=1):
        for s in self.sections:
            if s['va'] <= rva and rva + size <= s['va'] + s['rsize']:
                return s['raw'] + rva - s['va']
        raise ValueError('rva %#x is not in the file' % rva)

    def read(self, rva, size):
        off = self.offset(rva, size)
        return bytes(self.data[off:off + size])

    def write(self, rva, blob):
        off = self.offset(rva, len(blob))
        self.data[off:off + len(blob)] = blob

    def set_vsize(self, name, vsize):
        s = self.section(name)
        if vsize > s['rsize'] or s['va'] + vsize > min(x['va'] for x in self.sections if x['va'] > s['va']):
            raise ValueError('%s cannot grow to %#x' % (name, vsize))
        struct.pack_into('<I', self.data, s['header'] + 8, vsize)
        s['vsize'] = vsize

    def exception_dir(self):
        return self.opt + 112 + 3 * 8     # PE32+: data directories start at 112, [3] = exception


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def find_patch(data):
    """(patch, state) with state 'original', 'patched' or 'outdated' (patched by an older version
    of the patch), or (None, None)."""
    digest = sha256(data)
    for original, patch in PATCHES.items():
        if digest == original:
            return patch, 'original'
        if digest == patch.patched_sha256:
            return patch, 'patched'
        if digest in patch.older:
            return patch, 'outdated'
    return None, None


CONDITIONS = 'ewgf_13f / perfect_df3'
STATE_TEXT = {'original': 'not patched yet', 'patched': CONDITIONS + ' added',
              'outdated': 'patched by an older version (run again to update)'}
DONE_TEXT = {'original': CONDITIONS + ' added', 'patched': CONDITIONS + ' already added',
             'outdated': 'patch updated (' + CONDITIONS + ')'}


def apply(data, patch):
    """The patched dll. Every write checks the bytes it replaces (patches.json has them)."""
    pe = PE(data)
    dir_off = pe.exception_dir()
    ex_rva, ex_size = struct.unpack_from('<II', pe.data, dir_off)
    last_begin = struct.unpack_from('<I', pe.read(ex_rva + ex_size - 12, 12))[0]
    for rva, old, new, what in patch.writes:
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        if len(old) != len(new):
            raise ValueError('%s: size mismatch' % what)
        if pe.read(rva, len(old)) != old:
            raise ValueError('%s: bytes at %#x are not the expected ones' % (what, rva))
        pe.write(rva, new)
    for name, vsize in patch.grow.items():
        pe.set_vsize(name, vsize)
    # the cave entries were written right after the exception directory: count them in (still sorted)
    blob = b''.join(struct.pack('<III', *e) for e in patch.pdata)
    if pe.read(ex_rva + ex_size, len(blob)) != blob:
        raise ValueError('the cave entries are not after the exception directory')
    if patch.pdata[0][0] <= last_begin:
        raise ValueError('exception directory would not stay sorted')
    pdata = pe.section('.pdata')
    if ex_rva + ex_size + len(blob) > pdata['va'] + pdata['vsize']:
        raise ValueError('exception directory cannot grow')
    struct.pack_into('<I', pe.data, dir_off + 4, ex_size + len(blob))
    return bytes(pe.data)


class PatchError(Exception):
    """A dll that cannot be patched or restored, with the reason."""


def atomic_write(path, data):
    """Write the file through a temporary file, so it is never left half written."""
    tmp = path + '.mishima-pewgf.tmp'
    try:
        with open(tmp, 'wb') as f:
            f.write(data)
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)


def supported_versions():
    return ', '.join('v' + p.version for p in PATCHES.values()) or 'none (patches.json is missing)'


def backup_path(dll):
    return dll + '.orig'


def same_file(a, b):
    try:
        return os.path.samefile(a, b)
    except OSError:
        return os.path.normcase(os.path.abspath(a)) == os.path.normcase(os.path.abspath(b))


def read_dll(path):
    """(data, patch, state) with state 'original', 'patched', 'outdated' or 'unknown'."""
    data = open(path, 'rb').read()
    patch, state = find_patch(data)
    return data, patch, state or 'unknown'


def read_backup(dll, patch):
    """The original dll from <dll>.orig. Raises PatchError if it is missing or not exactly that original."""
    backup = backup_path(dll)
    try:
        original = open(backup, 'rb').read()
    except OSError:
        raise PatchError('%s: no %s to get the original T8Mods v%s from (reinstall T8Mods with T8VFX)'
                         % (dll, os.path.basename(backup), patch.version))
    if sha256(original) != patch.original_sha256:
        raise PatchError('%s: %s is not the original T8Mods v%s (sha256 %s): reinstall T8Mods with T8VFX'
                         % (dll, os.path.basename(backup), patch.version, sha256(original)))
    return original


def patch_file(dll, out=None):
    """Patch dll (in place, or into out). Returns (patch, state before). Raises PatchError.

    In place, the original is first saved to <dll>.orig, unless that file already holds
    exactly this original (a stale or foreign .orig is replaced). A dll patched by an older
    version of the patch is patched again from its .orig.
    """
    data, patch, state = read_dll(dll)
    if state == 'unknown':
        raise PatchError('%s: T8Mods build not supported (sha256 %s); supported: %s'
                         % (dll, sha256(data), supported_versions()))
    in_place = out is None or same_file(out, dll)
    if state == 'patched':
        if not in_place:
            atomic_write(out, data)
        return patch, state
    if state == 'outdated':
        data = read_backup(dll, patch)
    patched = apply(data, patch)
    if sha256(patched) != patch.patched_sha256:
        raise PatchError('%s: the patched file is not the expected one (sha256 %s)' % (dll, sha256(patched)))
    if in_place:
        backup = backup_path(dll)
        if not os.path.isfile(backup) or sha256(open(backup, 'rb').read()) != patch.original_sha256:
            atomic_write(backup, data)
    atomic_write(dll if in_place else out, patched)
    return patch, state


def restore_file(dll):
    """Put the original back from <dll>.orig if dll is a patched build (by this version of the patch
    or an older one). Returns the patch or None.

    The backup is used only if it is exactly the original of that patch.
    """
    data, patch, state = read_dll(dll)
    if state not in ('patched', 'outdated'):
        return None
    atomic_write(dll, read_backup(dll, patch))
    return patch


def main(argv=None):
    ap = argparse.ArgumentParser(description='Add condition = ewgf_13f and perfect_df3 to T8Mods.')
    ap.add_argument('dll', help='T8Mods.asi or dsound.dll')
    ap.add_argument('-o', '--out', help='write the patched dll here (default: in place, with a backup)')
    ap.add_argument('--check', action='store_true', help='only report the state of the file')
    ap.add_argument('--restore', action='store_true', help='put the original back from the .orig backup')
    args = ap.parse_args(argv)

    try:
        data, patch, state = read_dll(args.dll)
        if state == 'unknown':
            print('%s: T8Mods build not supported (sha256 %s); supported: %s'
                  % (args.dll, sha256(data), supported_versions()))
            return 1
        if args.check:
            print('%s: T8Mods v%s, %s' % (args.dll, patch.version, STATE_TEXT[state]))
            return 0
        if args.restore:
            restored = restore_file(args.dll)
            print('%s: %s' % (args.dll, 'original T8Mods v%s back' % restored.version if restored else 'not patched'))
            return 0
        patch, state = patch_file(args.dll, args.out)
    except (OSError, ValueError, PatchError) as e:
        print('error: %s' % e)
        return 2
    print('%s: T8Mods v%s, %s' % (args.out or args.dll, patch.version, DONE_TEXT[state]))
    return 0


if __name__ == '__main__':
    sys.exit(main())
