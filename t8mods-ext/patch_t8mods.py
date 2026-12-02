#!/usr/bin/env python3
"""Add `condition = ewgf_13f` to the T8Mods rules engine.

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

How, in the dll:
  * parser:  "ewgf_13f" is accepted next to "none" / "just_frame_df2"
  * loader:  the rule's just-frame byte (0xd9) is 1 for just_frame_df2, 2 for ewgf_13f
  * runtime: when the rule's move starts, a 2 calls the dll's own 13f check
             (0x75ab0, the one behind kazuya_open_air_electric and
             devil_jin_open_air_electric) on the rule engine's 16-frame input
             history of that fighter, instead of the just-frame check.
             No input data (CPU / dummy side) = effect on every move, as for Kazuya.
The new code sits in unused bytes at the end of .text, the condition name and the
unwind info in unused bytes at the end of .rdata, with .pdata entries chained to
the functions the code runs in. Nothing else changes.

Usage:
    python patch_t8mods.py <T8Mods.asi|dsound.dll>            patch in place (backup kept)
    python patch_t8mods.py <file> -o <out>                    write the patched copy elsewhere
    python patch_t8mods.py <file> --check                     only say what the file is
Exit code: 0 patched / already patched, 1 unknown T8Mods build, 2 error.
"""
import argparse
import hashlib
import os
import shutil
import struct
import sys


class Patch:
    def __init__(self, version, patched_sha256, writes, grow, pdata):
        self.version = version
        self.patched_sha256 = patched_sha256
        self.writes = writes      # (rva, original hex, new hex, what)
        self.grow = grow          # section name -> new VirtualSize
        self.pdata = pdata        # RUNTIME_FUNCTION entries appended to the exception directory


# One entry per T8Mods build, keyed by the sha256 of the original dll.
PATCHES = {
    # T8Mods v2.2.31 (T8VFX content 2026.11.26-4); T8Mods.asi and dsound.dll are the same file
    '26b98c5b62b29e0d9341823ffd56919d51319ac9d4d1f349161ed9daa1a20927': Patch(
        version='2.2.31',
        patched_sha256='2dafc6d5320dda3eccff4123ff98d598c71d4332a6bc4ebd116e7231760ffae5',
        writes=[
            # ---- hooks -----------------------------------------------------------------
            (0x681d7, '4532e44488642440', 'e964df0f00909090',
             'parser, value not none/just_frame_df2: jmp cave_parse'),
            (0x8f007, '4983f80e7578', 'e964710d0090',
             'loader, cmp r8, 14 (len "just_frame_df2"): jmp cave_load'),
            (0x5ccc9, 'e940010000', 'e93d010000',
             'move start, < 16 frames of history: jmp 0x5ce0b (was 0x5ce0e, same ecx = 0)'),
            (0x5ce0b, '418bcf488b542440', 'e9a0931000909090',
             'move start, just-frame check entry: jmp cave_check'),
            # ---- cave_parse (.text 0x166140) ------------------------------------------
            # lea rdx, [rip+...] ("ewgf_13f") ; lea rcx, [r13+0x20] ; call 0x22a2 (string == cstr)
            # test al, al ; jne 0x6889f (accepted) ; xor r12b, r12b ; mov [rsp+0x40], r12b ; jmp 0x681df
            (0x166140, '00' * 37,
             '488d1569f10a00498d4d20e852c1e9ff84c00f854727f0ff4530e44488642440e97a20f0ff',
             'cave_parse'),
            # ---- cave_load (.text 0x166170) -------------------------------------------
            # cmp r8, 8 ; jne orig ; mov rax, "ewgf_13f" ; cmp [rcx], rax ; jne 0x8f085 (flag 0)
            # mov byte [rbp+0x229], 2 ; jmp 0x8f08c
            # orig: cmp r8, 0xe ; jne 0x8f085 ; jmp 0x8f00d (memcmp "just_frame_df2")
            (0x166170, '00' * 52,
             '4983f808751f48b8657767665f3133664839010f85fc8ef2ffc6852902000002e9f78ef2ff'
             '4983f80e0f85e68ef2ffe9698ef2ff',
             'cave_load'),
            # ---- cave_check (.text 0x1661b0) ------------------------------------------
            # cmp byte [rsi+0xd9], 2 ; je ewgf ; mov ecx, r15d ; mov rdx, [rsp+0x40] ; jmp 0x5ce13
            # ewgf: mov rcx, [rsp+0x38] (input history) ; call 0x75ab0 (13f EWGF check)
            #       test al, al ; jne 0x5cd44 (spawn) ; jmp 0x5ce5f (no effect)
            (0x1661b0, '00' * 45,
             '80bed900000002740d4489f9488b542440e94d6cefff488b4c2438e8e0f8f0ff84c00f856c6befffe9826cefff',
             'cave_check'),
            # ---- .rdata 0x2152b0: "ewgf_13f", then 3 UNWIND_INFO (v1, CHAININFO, no codes) ----
            (0x2152b0, '00' * 64,
             '657767665f313366000000000000000021000000606f06009e950600a0702000'
             '2100000040d90800e5fe08002c74200021000000afc80500bdd00500987c2000',
             'condition name + unwind info chained to 0x66f60 / 0x8d940 / 0x5c8af'),
        ],
        grow={'.text': 0x1651dd, '.rdata': 0xae2f0},
        pdata=[(0x166140, 0x166165, 0x2152c0),
               (0x166170, 0x1661a4, 0x2152d0),
               (0x1661b0, 0x1661dd, 0x2152e0)],
    ),
}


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
    """(patch, state) with state 'original' or 'patched', or (None, None)."""
    digest = sha256(data)
    for original, patch in PATCHES.items():
        if digest == original:
            return patch, 'original'
        if digest == patch.patched_sha256:
            return patch, 'patched'
    return None, None


def apply(data, patch):
    pe = PE(data)
    for rva, old, new, what in patch.writes:
        old, new = bytes.fromhex(old), bytes.fromhex(new)
        if len(old) != len(new):
            raise ValueError('%s: size mismatch' % what)
        if pe.read(rva, len(old)) != old:
            raise ValueError('%s: bytes at %#x are not the expected ones' % (what, rva))
        pe.write(rva, new)
    for name, vsize in patch.grow.items():
        pe.set_vsize(name, vsize)
    # append the cave entries to the exception directory (sorted, the caves are at the end of .text)
    dir_off = pe.exception_dir()
    ex_rva, ex_size = struct.unpack_from('<II', pe.data, dir_off)
    last_begin = struct.unpack_from('<I', pe.read(ex_rva + ex_size - 12, 12))[0]
    blob = b''.join(struct.pack('<III', *e) for e in patch.pdata)
    if patch.pdata[0][0] <= last_begin:
        raise ValueError('exception directory would not stay sorted')
    if pe.read(ex_rva + ex_size, len(blob)) != bytes(len(blob)):
        raise ValueError('no free room after the exception directory')
    pdata = pe.section('.pdata')
    if ex_rva + ex_size + len(blob) > pdata['va'] + pdata['vsize']:
        raise ValueError('exception directory cannot grow')
    pe.write(ex_rva + ex_size, blob)
    struct.pack_into('<I', pe.data, dir_off + 4, ex_size + len(blob))
    return bytes(pe.data)


def main(argv=None):
    ap = argparse.ArgumentParser(description='Add condition = ewgf_13f to T8Mods.')
    ap.add_argument('dll', help='T8Mods.asi or dsound.dll')
    ap.add_argument('-o', '--out', help='write the patched dll here (default: in place, with a backup)')
    ap.add_argument('--check', action='store_true', help='only report the state of the file')
    args = ap.parse_args(argv)

    try:
        data = open(args.dll, 'rb').read()
    except OSError as e:
        print('error: %s' % e)
        return 2
    patch, state = find_patch(data)
    if patch is None:
        print('%s: unknown T8Mods build (sha256 %s): this patch is made for %s'
              % (args.dll, sha256(data), ', '.join('v' + p.version for p in PATCHES.values())))
        return 1
    if state == 'patched':
        print('%s: T8Mods v%s, ewgf_13f already added' % (args.dll, patch.version))
        if args.out and not args.check:
            shutil.copyfile(args.dll, args.out)
        return 0
    if args.check:
        print('%s: T8Mods v%s, not patched yet' % (args.dll, patch.version))
        return 0

    try:
        patched = apply(data, patch)
    except ValueError as e:
        print('error: %s' % e)
        return 2
    if sha256(patched) != patch.patched_sha256:
        print('error: the patched file is not the expected one (sha256 %s)' % sha256(patched))
        return 2
    out = args.out or args.dll
    if out == args.dll:
        backup = args.dll + '.orig'
        if not os.path.exists(backup):
            shutil.copyfile(args.dll, backup)
    with open(out + '.tmp', 'wb') as f:
        f.write(patched)
    os.replace(out + '.tmp', out)
    print('%s: T8Mods v%s, ewgf_13f added' % (out, patch.version))
    return 0


if __name__ == '__main__':
    sys.exit(main())
