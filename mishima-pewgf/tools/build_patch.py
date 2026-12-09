#!/usr/bin/env python3
"""Build ../patches.json: the ewgf_13f / perfect_df3 patch for every T8Mods build in SPECS.

Developer tool, not needed to install the mod:
    pip install -r tools/requirements.txt
    python tools/build_patch.py <T8Mods.asi of a supported build> [<another build> ...]
Each dll is matched to its spec by sha256. The tool assembles the code caves (keystone),
checks every replaced byte, refuses a hook that another branch of the dll jumps into, adds
unwind info chained to the function each cave runs in (none for a leaf function: parent None),
applies the patch to the dll in memory and stores the result's sha256. When that sha256
changes, the previous one goes to older_patched_sha256, so that install.py can update a dll
patched by an older version (from its .orig). Keep the patches of the builds you did not pass
on the command line: they are read back from patches.json.

To support a new T8Mods build: find the four places below again in its code (strings
"just_frame_df2", "condition (none|...", RULE_NOT_JUST_FRAME, the 13f check), add a spec, run
this tool, then tools/verify_patch.py.
"""
import hashlib
import json
import os
import re
import struct
import sys

import capstone
import keystone
import pefile

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), 'patches.json')
# The condition values the patch adds (in .rdata, 16 bytes each, for the parser), with the value the
# loader stores in the rule's just-frame byte (T8Mods: 0 = none, 1 = just_frame_df2):
#   ewgf_13f    2  f, n (or d), df+2 on three frames in a row: the dll's own 13f check (CHECK_13F)
#   perfect_df3 3  the same input with button 3 (Reina's f,n,d,df:3): cave_perfect with BUTTON_3
NAMES = [('NAME', b'ewgf_13f'), ('NAME_DF3', b'perfect_df3')]
BUTTON_3 = 0x1000                        # button 3's bit in the input word (probe.BUTTON_BITS['3'])


def text(s):
    """The bytes of s as a little-endian immediate (to compare them with one cmp)."""
    return '%#x' % int.from_bytes(s, 'little')


# A perfect electric input on one button: the dll's 13f check (CHECK_13F) with the button as a
# parameter. rcx = input history (16 int32, newest first; entries at +0x40), edx = the button's bit.
# Within the last 6 frames, the frame N where the button is pressed (held on N, not on N-1) is
# down-forward (or down-back), N-1 is neutral or down, N-2 is forward (or back) alone: al = 1, else 0.
# Leaf function (no stack, volatile registers only), so no unwind info.
PERFECT = [
    'mov r10d, edx',                         # the button's bit
    'mov r11d, dword ptr [rcx + 0x40]',      # entries in the history
    'xor edx, edx',                          # frame i = 0
    'cmp r11d, 2',
    'jle no',
    'lea r8, [rcx + 4]',                     # &history[i + 1]
    'frame:',
    'cmp edx, 6',
    'jge no',
    'mov ecx, dword ptr [r8 - 4]',           # history[i]
    'cmp ecx, -1',
    'je skip',
    'test ecx, r10d',
    'je skip',
    'mov r9d, dword ptr [r8]',               # history[i + 1]
    'cmp r9d, -1',
    'je no',
    'test r9d, r10d',
    'je pressed',                            # pressed on frame i
    'skip:',
    'inc edx',
    'add r8, 4',
    'lea eax, [rdx + 2]',
    'cmp eax, r11d',
    'jl frame',
    'no:',
    'xor al, al',
    'ret',
    'pressed:',
    'mov edx, dword ptr [r8 + 4]',           # history[i + 2]
    'cmp edx, -1',
    'je no',
    'and ecx, 0xf',                          # directions only
    'and r9d, 0xf',
    'and edx, 0xf',
    'mov r10d, 8',                           # df: f two frames before
    'cmp ecx, 0xa',
    'je dirs',
    'mov r10d, 4',                           # db: b two frames before
    'cmp ecx, 6',
    'jne no',
    'dirs:',
    'test r9d, 0xfffffffd',                  # one frame before: neutral or down
    'jne no',
    'cmp edx, r10d',
    'jne no',
    'mov al, 1',
    'ret',
]

# Per build: the hooks (site, bytes replaced, what goes there) and the caves they jump to.
# In cave code: {label} = absolute address of a label/symbol, {rip:sym} = rip-relative operand to sym.
# Symbols: NAMES (the condition names in .rdata), every cave name (a cave may only use the ones
# laid out before it), and the ones in 'symbols'.
# T8Mods 2.2.31 (sha256 26b98c5b...) is no longer supported: perfect_df3 does not fit in its .text
# slack (0xc0 bytes), and T8VFX has served 2.2.32 since 2026-12-02. Its spec is in the git history.
SPECS = [
    dict(
        version='2.2.32',
        sha256='9d813377db4fd8f108512ae82f400ed0403ecee5afe60b83a116b0bbe6263794',
        symbols=dict(STR_EQ=0x22a2, CHECK_13F=0x76980, COND_ERROR=0x16fdd0),
        caves=[
            # parser: value not none / just_frame_df2 / combo_counted (error path at 0x692b9, ok flag = r13b)
            dict(name='cave_parse', parent=0x67d70, asm=[
                'lea rdx, [{rip:NAME}]',
                'mov rcx, r14',                      # the value (std::string)
                'call {STR_EQ}',
                'test al, al',
                'jne 0x68d03',                       # accepted
                'lea rdx, [{rip:NAME_DF3}]',
                'mov rcx, r14',
                'call {STR_EQ}',
                'test al, al',
                'jne 0x68d03',
                'xor r13b, r13b',                    # original bytes at 0x692b9
                'lea rdx, [{rip:COND_ERROR}]',       # "condition (none|just_frame_df2|combo_counted)"
                'jmp 0x692c3',
            ]),
            # loader: condition string (r9 = data, rcx = length); 0x8ff6b stores al in [rbp+0x209]
            dict(name='cave_load', parent=0x8e900, asm=[
                'cmp rcx, 8',
                'jne df3',
                'movabs rax, ' + text(b'ewgf_13f'),
                'cmp qword ptr [r9], rax',
                'jne 0x8ff69',                       # unknown -> 0
                'mov al, 2',                         # 2 = ewgf_13f
                'jmp 0x8ff6b',
                'df3:',
                'cmp rcx, 11',
                'jne orig',
                'movabs rax, ' + text(b'perfect_'),
                'cmp qword ptr [r9], rax',
                'jne 0x8ff69',
                'cmp word ptr [r9 + 8], ' + text(b'df'),
                'jne 0x8ff69',
                'cmp byte ptr [r9 + 10], ' + text(b'3'),
                'jne 0x8ff69',
                'mov al, 3',                         # 3 = perfect_df3
                'jmp 0x8ff6b',
                'orig:',
                'cmp rcx, 0xe',                      # original bytes at 0x8ff49
                'jne 0x8ff69',
                'jmp 0x8ff4f',                       # memcmp "just_frame_df2"
            ]),
            dict(name='cave_perfect', parent=None, asm=PERFECT),
            # rule move start (rsi = rule, [rbp+0x38] = input history, [rbp-0x10] = history + 4).
            # Every non-zero just-frame byte comes here (0x5d741: 0 = no condition, straight to the effect).
            dict(name='cave_check', parent=0x5c91d, asm=[
                'cmp byte ptr [rsi + 0xd9], 2',
                'je ewgf',
                'cmp byte ptr [rsi + 0xd9], 3',
                'je df3',
                'mov ecx, r15d',                     # original bytes at 0x5d902
                'mov rdx, qword ptr [rbp - 0x10]',
                'jmp 0x5d910',                       # just-frame loop
                'ewgf:',
                'mov rcx, qword ptr [rbp + 0x38]',
                'call {CHECK_13F}',
                'jmp result',
                'df3:',
                'mov rcx, qword ptr [rbp + 0x38]',
                'mov edx, %#x' % BUTTON_3,
                'call {cave_perfect}',
                'result:',
                'test al, al',
                'jne 0x5d834',                       # perfect input -> effect
                'jmp 0x5d95c',                       # not -> RULE_NOT_JUST_FRAME, no effect
            ]),
        ],
        hooks=[
            dict(site=0x692b9, size=10, asm='jmp {cave_parse}', what='parser: unknown condition value'),
            dict(site=0x8ff49, size=6, asm='jmp {cave_load}', what='loader: cmp rcx, 14 (len "just_frame_df2")'),
            dict(site=0x5d769, size=5, asm='jmp 0x5d902', what='move start, < 16 frames: enter at 0x5d902 (was 0x5d905, same ecx = 0)'),
            dict(site=0x5d902, size=7, asm='jmp {cave_check}', what='move start: just-frame check entry'),
        ],
        tests=dict(
            check_fn=0x76980,
            check=dict(entry=0x5d902, rule='rsi', flag=0xd9, hist=('rbp', 0x38), loop_rdx=('rbp', -0x10),
                       loop=0x5d910, spawn=0x5d834, fail=0x5d95c, short_jmp=(0x5d769, 0x5d902)),
            load=dict(entry=0x8ff49, ptr='r9', length='rcx', flag_stop=0x8ff6b, flag=('reg', 'al'),
                      none_stop=0x8ff69, jf_stop=0x8ff4f),
            parse=dict(entry=0x692b9, value=('r14', 0), ok=0x68d03, error=0x692c3,
                       error_flag=('reg', 'r13b')),
        ),
    ),
]

ks = keystone.Ks(keystone.KS_ARCH_X86, keystone.KS_MODE_64)
cs = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
cs.detail = True


class Image:
    def __init__(self, data):
        self.data = data
        self.pe = pefile.PE(data=data)
        self.secs = {s.Name.rstrip(b'\0').decode(): s for s in self.pe.sections}

    def off(self, rva):
        for s in self.pe.sections:
            if s.VirtualAddress <= rva < s.VirtualAddress + s.SizeOfRawData:
                return s.PointerToRawData + rva - s.VirtualAddress
        raise ValueError('rva %#x not in file' % rva)

    def read(self, rva, n):
        o = self.off(rva)
        return self.data[o:o + n]

    def pdata(self):
        ex = self.pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
        raw = self.read(ex.VirtualAddress, ex.Size)
        return [struct.unpack_from('<III', raw, i) for i in range(0, len(raw), 12)]

    def slack(self, name):
        s = self.secs[name]
        start = (s.VirtualAddress + s.Misc_VirtualSize + 15) & ~15
        return start, s.VirtualAddress + s.SizeOfRawData


def resolve(line, addr, size, symbols, labels):
    line = re.sub(r'\{rip:(\w+)\}', lambda m: 'rip + %#x' % (symbols[m.group(1)] - (addr + size)), line)
    line = re.sub(r'\{(\w+)\}', lambda m: hex(symbols[m.group(1)]), line)
    if labels:
        line = re.sub(r'\b(%s)\b' % '|'.join(map(re.escape, labels)), lambda m: hex(labels[m.group(1)]), line)
    return line


def assemble(lines, base, symbols):
    """Assemble lines at base; 'name:' lines are local labels. Repeats until sizes and labels settle."""
    sizes, labels = {}, {}
    for _ in range(10):
        addr, out, listing, new_sizes, new_labels = base, b'', [], {}, {}
        for i, line in enumerate(lines):
            if line.endswith(':'):
                new_labels[line[:-1]] = addr
                continue
            text = resolve(line, addr, sizes.get(i, 7), symbols, labels or {l[:-1]: base for l in lines if l.endswith(':')})
            enc = bytes(ks.asm(text, addr)[0])
            listing.append([addr, enc.hex(), text])
            new_sizes[i] = len(enc)
            out += enc
            addr += len(enc)
        if new_sizes == sizes and new_labels == labels:
            return out, listing
        sizes, labels = new_sizes, new_labels
    raise SystemExit('cannot assemble: %r' % lines)


def branch_targets(img):
    """Every direct branch / call target in the .text functions -> list of sources."""
    targets = {}
    for b, e, u in img.pdata():
        code = img.read(b, e - b)
        for ins in cs.disasm(code, b):
            if (ins.mnemonic.startswith('j') or ins.mnemonic == 'call') and ins.operands \
                    and ins.operands[0].type == capstone.x86.X86_OP_IMM:
                targets.setdefault(ins.operands[0].imm, []).append(ins.address)
    return targets


def build(spec, data):
    img = Image(data)
    text_lo, text_hi = img.slack('.text')
    rdata_lo, rdata_hi = img.slack('.rdata')
    symbols = dict(spec['symbols'])
    rdata = b''                               # the condition names, 16 bytes each, then the unwind info
    for sym, name in NAMES:
        symbols[sym] = rdata_lo + len(rdata)
        rdata += name + b'\0' * (0x10 - len(name))
    unwind_rva = rdata_lo + len(rdata)

    # caves, laid out one after the other in the .text slack (16-byte aligned)
    pc, caves = text_lo, []
    for cave in spec['caves']:
        symbols[cave['name']] = pc
        blob, listing = assemble(cave['asm'], pc, symbols)
        caves.append((cave, pc, blob, listing))
        pc = (pc + len(blob) + 15) & ~15
    end = caves[-1][1] + len(caves[-1][2])
    if end > text_hi:
        raise SystemExit('%s: caves do not fit in .text (%#x > %#x)' % (spec['version'], end, text_hi))
    for cave, start, blob, listing in caves:
        if img.read(start, len(blob)) != bytes(len(blob)):
            raise SystemExit('%s: %s lands on non-zero bytes' % (spec['version'], cave['name']))

    # hooks: original bytes, nothing else may jump inside them
    targets = branch_targets(img)
    hooked = {h['site'] for h in spec['hooks']}
    writes = []
    for h in spec['hooks']:
        blob, listing = assemble([h['asm']], h['site'], symbols)
        if len(blob) > h['size']:
            raise SystemExit('%s: hook at %#x needs %d bytes' % (spec['version'], h['site'], len(blob)))
        blob += b'\x90' * (h['size'] - len(blob))
        for t in range(h['site'] + 1, h['site'] + h['size']):
            for src in targets.get(t, []):
                # only allowed if that branch is itself one of the hooks (it gets retargeted)
                if src not in hooked:
                    raise SystemExit('%s: %#x jumps into hook %#x' % (spec['version'], src, h['site']))
        writes.append(dict(rva=h['site'], old=img.read(h['site'], h['size']).hex(), new=blob.hex(),
                           what=h['what'], asm=[l[2] for l in listing]))
    for cave, start, blob, listing in caves:
        writes.append(dict(rva=start, old=bytes(len(blob)).hex(), new=blob.hex(), what=cave['name'],
                           asm=['%06x  %s' % (a, t) for a, h, t in listing]))
    for h in spec['hooks']:                   # a retargeted branch must not still point inside a hook
        for other in spec['hooks']:
            new = bytes.fromhex(next(w['new'] for w in writes if w['rva'] == h['site']))
            for ins in cs.disasm(new, h['site']):
                if ins.operands and ins.operands[0].type == capstone.x86.X86_OP_IMM:
                    t = ins.operands[0].imm
                    if other['site'] < t < other['site'] + other['size']:
                        raise SystemExit('%s: hook %#x jumps inside hook %#x' % (spec['version'], h['site'], other['site']))

    # .rdata: condition names + one chained UNWIND_INFO per non-leaf cave (v1, UNW_FLAG_CHAININFO, no codes)
    entries = {e[0]: e for e in img.pdata()}
    pdata = []
    for cave, start, blob, listing in caves:
        if cave['parent'] is None:            # leaf function: no stack, no unwind info needed
            continue
        parent = entries.get(cave['parent'])
        if not parent:
            raise SystemExit('%s: no .pdata entry at %#x' % (spec['version'], cave['parent']))
        pdata.append([start, start + len(blob), unwind_rva + 0x10 * len(pdata)])
        rdata += bytes([0x21, 0, 0, 0]) + struct.pack('<III', *parent)
    if rdata_lo + len(rdata) > rdata_hi or img.read(rdata_lo, len(rdata)) != bytes(len(rdata)):
        raise SystemExit('%s: no room in .rdata' % spec['version'])
    writes.append(dict(rva=rdata_lo, old=bytes(len(rdata)).hex(), new=rdata.hex(),
                       what='condition names + unwind info chained to %s'
                            % ', '.join(hex(c['parent']) for c in spec['caves'] if c['parent'] is not None),
                       asm=[]))

    # exception directory: the cave entries go right after it. What is there now must be unused:
    # zeros, or stale copies of entries that are already in the directory (left by the linker).
    ex = img.pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
    ex_end = ex.VirtualAddress + ex.Size
    blob = b''.join(struct.pack('<III', *e) for e in pdata)
    old = img.read(ex_end, len(blob))
    in_dir = set(img.pdata())
    for i in range(0, len(old), 12):
        triple = struct.unpack_from('<III', old, i)
        if any(triple) and triple not in in_dir:
            raise SystemExit('%s: %#x after the exception directory is in use' % (spec['version'], ex_end + i))
    writes.append(dict(rva=ex_end, old=old.hex(), new=blob.hex(),
                       what='exception directory: entries of the %d non-leaf caves' % len(pdata), asm=[]))
    grow = {'.text': end - img.secs['.text'].VirtualAddress,
            '.rdata': rdata_lo + len(rdata) - img.secs['.rdata'].VirtualAddress}
    patch = dict(version=spec['version'], writes=writes, grow=grow, pdata=pdata)

    sys.path.insert(0, os.path.dirname(HERE))
    import patch_t8mods
    patched = patch_t8mods.apply(data, patch_t8mods.Patch.from_json(spec['sha256'], patch))
    patch['patched_sha256'] = hashlib.sha256(patched).hexdigest()
    return patch


def main(argv):
    try:
        table = json.load(open(OUT, encoding='utf-8'))
    except OSError:
        table = {}
    specs = {s['sha256']: s for s in SPECS}
    for digest in [d for d in table if d not in specs]:      # a build no longer in SPECS
        print('T8Mods %s: dropped (no spec)' % table.pop(digest)['version'])
    for path in argv:
        data = open(path, 'rb').read()
        digest = hashlib.sha256(data).hexdigest()
        if digest not in specs:
            raise SystemExit('%s: no spec for sha256 %s' % (path, digest))
        old, new = table.get(digest, {}), build(specs[digest], data)
        older = old.get('older_patched_sha256', [])
        if old.get('patched_sha256') not in (None, new['patched_sha256'], *older):
            older = older + [old['patched_sha256']]
        if older:
            new['older_patched_sha256'] = older
        table[digest] = new
        print('T8Mods %s: %d writes, patched sha256 %s' % (specs[digest]['version'], len(table[digest]['writes']),
                                                          table[digest]['patched_sha256']))
    table = dict(sorted(table.items(), key=lambda kv: [int(x) for x in kv[1]['version'].split('.')]))
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(table, f, indent=1)
        f.write('\n')
    print('wrote', OUT)


if __name__ == '__main__':
    main(sys.argv[1:])
