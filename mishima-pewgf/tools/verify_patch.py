#!/usr/bin/env python3
"""Check the patches of patches.json against the real T8Mods dlls, in an emulator.

Developer tool (pip install -r tools/requirements.txt):
    python tools/verify_patch.py <T8Mods.asi of a supported build> [...]
For each dll: applies its patch, checks the PE (sections, sorted exception directory, each
cave found with unwind info chained to the function it runs in), then runs the patched code
with unicorn:
  * the dll's 13f check against probe.ewgf_13f on fixed and random input histories,
  * the move-start hook: ewgf_13f + 13f input -> effect, + slower input -> no effect,
    just_frame_df2 -> the dll's own just-frame loop, short history -> same entry,
  * the loader hook: "ewgf_13f" -> flag 2, other values -> the dll's own path,
  * the parser hook (the dll's own string compare, imports stubbed): "ewgf_13f" accepted,
    anything else -> the dll's own error.
Exit code 0 when every check passes.
"""
import hashlib
import os
import random
import struct
import sys

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
from unicorn import x86_const as X

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
import build_patch  # noqa: E402
import patch_t8mods  # noqa: E402
import probe  # noqa: E402

BASE = 0x180000000
SCRATCH = 0x10000000
STACK = 0x10080000
HIST = 0x10010000
RULE = 0x10020000
STR = 0x10030000
FRAME = 0x10040000
STUB = 0x20000000
TWO = 0x8000            # input word: button 2
F, B, D = 0x8, 0x4, 0x2  # directions, relative to the side the fighter faces: forward, back, down
REG = {n[len('UC_X86_REG_'):].lower(): getattr(X, n) for n in dir(X) if n.startswith('UC_X86_REG_')}

failures = []


def check(cond, text):
    print('  %s %s' % ('ok  ' if cond else 'FAIL', text))
    if not cond:
        failures.append(text)


class Emu:
    def __init__(self, img, imports):
        self.uc = Uc(UC_ARCH_X86, UC_MODE_64)
        self.uc.mem_map(BASE, (len(img) + 0xfff) & ~0xfff)
        self.uc.mem_write(BASE, img)
        self.uc.mem_map(SCRATCH, 0x100000)
        self.uc.mem_map(STUB, 0x10000)
        names = {}
        for i, (slot, name) in enumerate(sorted(imports.items())):
            self.uc.mem_write(BASE + slot, struct.pack('<Q', STUB + i * 16))
            self.uc.mem_write(STUB + i * 16, b'\xc3')
            names[STUB + i * 16] = name
        self.uc.hook_add(UC_HOOK_CODE, self._import, user_data=names, begin=STUB, end=STUB + 0x10000)
        self.uc.reg_write(X.UC_X86_REG_RSP, STACK)

    @staticmethod
    def _import(uc, addr, size, names):
        name = names.get(addr)
        a, b, n = (uc.reg_read(r) for r in (X.UC_X86_REG_RCX, X.UC_X86_REG_RDX, X.UC_X86_REG_R8))
        if name == 'memcmp':
            x, y = bytes(uc.mem_read(a, n)), bytes(uc.mem_read(b, n))
            res = (x > y) - (x < y)
        elif name == 'strlen':
            res = bytes(uc.mem_read(a, 256)).index(b'\0')
        else:
            raise RuntimeError('unexpected import ' + str(name))
        uc.reg_write(X.UC_X86_REG_RAX, res & 0xffffffffffffffff)

    def reg(self, name, value=None):
        if value is None:
            return self.uc.reg_read(REG[name])
        self.uc.reg_write(REG[name], value)

    def mem(self, where, data=None):
        base, off = where
        addr = self.reg(base) + off
        if data is None:
            return addr
        self.uc.mem_write(addr, data)

    def run(self, start, stops, count=20000):
        hit = {}

        def hook(uc, addr, size, _):
            if addr - BASE in stops:
                hit['at'] = addr - BASE
                uc.emu_stop()
        h = self.uc.hook_add(UC_HOOK_CODE, hook)
        try:
            self.uc.emu_start(BASE + start, 0, count=count)
        except Exception as e:
            return 'fault %s at %#x' % (e, self.reg('rip') - BASE)
        finally:
            self.uc.hook_del(h)
        return hit.get('at')

    def history(self, entries):
        arr = list(entries) + [0] * (16 - len(entries))
        self.uc.mem_write(HIST, struct.pack('<16i', *arr) + struct.pack('<i', len(entries)))


def native_13f(emu, fn, entries):
    emu.history(entries)
    emu.reg('rcx', HIST)
    emu.reg('rsp', STACK)
    emu.uc.mem_write(STACK, struct.pack('<Q', BASE + 0xdead0))
    at = emu.run(fn, {0xdead0}, 2000)
    assert at == 0xdead0, at
    return bool(emu.reg('rax') & 0xff)


def verify(spec, data):
    print('T8Mods %s' % spec['version'])
    patches = patch_t8mods.load_patches()
    patch = patches[spec['sha256']]
    patched = patch_t8mods.apply(data, patch)
    check(hashlib.sha256(patched).hexdigest() == patch.patched_sha256, 'patched sha256 = patches.json')
    pe = pefile.PE(data=patched)
    img = pe.get_memory_mapped_image()
    ex = pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
    ents = [struct.unpack_from('<III', img, ex.VirtualAddress + i) for i in range(0, ex.Size, 12)]
    check(all(ents[i][1] <= ents[i + 1][0] for i in range(len(ents) - 1)), 'exception directory sorted, no overlap')
    for cave, (b, e, u) in zip(spec['caves'], patch.pdata):
        chained = struct.unpack_from('<III', img, u + 4)
        check(img[u] == 0x21 and chained[0] == cave['parent'] and chained in ents,
              '%s [%#x,%#x) unwinds through %#x' % (cave['name'], b, e, cave['parent']))
    imports = {imp.address - BASE: (imp.name or b'?').decode() for d in pe.DIRECTORY_ENTRY_IMPORT for imp in d.imports}
    t = spec['tests']

    # the 13f check itself
    emu = Emu(img, imports)
    fixed = [([F | D | TWO, 0, F], True), ([F | D | TWO, D, F], True), ([F | D | TWO, F | D | TWO, 0, F], True),
             ([F | D | TWO, D, 0, F], False), ([F | D | TWO, F | D, 0, F], False), ([F | D | TWO, 0, 0], False),
             ([-1, -1, -1], False)]
    ok = all(native_13f(emu, t['check_fn'], h) == want == probe.ewgf_13f(h) for h, want in fixed)
    rnd = random.Random(13)
    vals = [-1, 0, 1, 2, 4, 6, 8, 10, F | D | TWO, B | D | TWO, D | TWO, TWO, F | TWO, 0x4000 | F, F | D]
    for _ in range(1500):
        h = [rnd.choice(vals) for _ in range(rnd.randint(0, 16))]
        if rnd.random() < 0.3:
            h = ([rnd.choice(vals) for _ in range(rnd.randint(0, 5))] + [F | D | TWO, rnd.choice([0, D, F | D]), F] + h)[:16]
        ok &= native_13f(emu, t['check_fn'], h) == probe.ewgf_13f(h)
    check(ok, '13f check at %#x = probe.ewgf_13f (7 fixed + 1500 random histories)' % t['check_fn'])

    # move-start hook
    c = t['check']

    def move_start(flag, entries):
        emu = Emu(img, imports)
        emu.history(entries)
        emu.uc.mem_write(RULE + c['flag'], bytes([flag]))
        emu.reg(c['rule'], RULE)
        emu.reg('r15', 0)
        emu.reg('rsp', STACK)
        emu.reg('rbp', FRAME + 0x200)
        emu.mem(c['hist'], struct.pack('<Q', HIST))
        emu.mem(c['loop_rdx'], struct.pack('<Q', HIST + 4))
        at = emu.run(c['entry'], {c['spawn'], c['fail'], c['loop']})
        return at, emu.reg('rdx'), emu.reg('rcx') & 0xffffffff
    check(move_start(2, [F | D | TWO, 0, F])[0] == c['spawn'], 'ewgf_13f + 13f input -> effect (%#x)' % c['spawn'])
    check(move_start(2, [F | D | TWO, D, 0, F])[0] == c['fail'], 'ewgf_13f + slower input -> no effect (%#x)' % c['fail'])
    at, rdx, ecx = move_start(1, [F | D | TWO, 0, F])
    check(at == c['loop'] and rdx == HIST + 4 and ecx == 0, 'just_frame_df2 -> own loop %#x, same registers' % c['loop'])
    site, target = c['short_jmp']
    check(Emu(img, imports).run(site, {target, target + 3}) == target, 'short history: %#x -> %#x' % (site, target))

    # loader hook
    ld = t['load']

    def load(text):
        emu = Emu(img, imports)
        emu.uc.mem_write(STR, text.encode() + b'\0' * 16)
        emu.reg(ld['ptr'], STR)
        emu.reg(ld['length'], len(text))
        emu.reg('rbp', FRAME)
        emu.reg('rax', 0x77)
        if ld['flag'][0] == 'mem':
            emu.mem(ld['flag'][1:], b'\x77')
        at = emu.run(ld['entry'], {ld['ewgf_stop'], ld['none_stop'], ld['jf_stop']})
        flag = emu.uc.mem_read(emu.mem(ld['flag'][1:]), 1)[0] if ld['flag'][0] == 'mem' else emu.reg('rax') & 0xff
        return at, flag
    check(load('ewgf_13f') == (ld['ewgf_stop'], 2), 'loader: ewgf_13f -> flag 2')
    check(load('just_frame_df2')[0] == ld['jf_stop'], 'loader: just_frame_df2 -> own path')
    check(load('none')[0] == ld['none_stop'], 'loader: none -> own path')
    check(load('ewgf_13x')[0] == ld['none_stop'], 'loader: ewgf_13x -> unknown, flag 0 path')

    # parser hook
    pa = t['parse']

    def parse(text):
        emu = Emu(img, imports)
        obj = FRAME + 0x100
        raw = text.encode()
        if len(raw) < 16:
            emu.uc.mem_write(obj + pa['value'][1], raw.ljust(16, b'\0'))
        else:
            emu.uc.mem_write(STR, raw + b'\0')
            emu.uc.mem_write(obj + pa['value'][1], struct.pack('<Q', STR) + bytes(8))
        emu.uc.mem_write(obj + pa['value'][1] + 0x10, struct.pack('<QQ', len(raw), max(15, len(raw))))
        for r in ('r12', 'r13'):              # filler, so a cleared flag register is visible
            emu.reg(r, 0x1234)
        emu.reg(pa['value'][0], obj)
        emu.reg('rsp', STACK)
        emu.uc.mem_write(STACK + 0x40, b'\x99')
        at = emu.run(pa['entry'], {pa['ok'], pa['error']})
        kind, *where = pa['error_flag']
        flag = emu.uc.mem_read(emu.mem(where), 1)[0] if kind == 'mem' else emu.reg(where[0][:-1]) & 0xff
        return at, flag
    check(parse('ewgf_13f')[0] == pa['ok'], 'parser: ewgf_13f accepted')
    for bad in ('ewgf_13g', 'bogus', 'ewgf_13f_long_value'):
        at, flag = parse(bad)
        check(at == pa['error'] and flag == 0, 'parser: %r -> own error, flag cleared' % bad)


def main(argv):
    specs = {s['sha256']: s for s in build_patch.SPECS}
    for path in argv:
        data = open(path, 'rb').read()
        digest = hashlib.sha256(data).hexdigest()
        if digest not in specs:
            raise SystemExit('%s: no spec for sha256 %s' % (path, digest))
        verify(specs[digest], data)
    print('%d check(s) failed' % len(failures) if failures else 'all checks passed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
