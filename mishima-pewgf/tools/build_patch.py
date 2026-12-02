#!/usr/bin/env python3
"""Build ../patches.json: the ewgf_13f patch for every T8Mods build in SPECS.

Developer tool, not needed to install the mod:
    pip install -r tools/requirements.txt
    python tools/build_patch.py <T8Mods.asi of a supported build> [<another build> ...]
Each dll is matched to its spec by sha256. The tool assembles the code caves (keystone),
checks every replaced byte, refuses a hook that another branch of the dll jumps into, adds
unwind info chained to the function each cave runs in, applies the patch to the dll in memory
and stores the result's sha256. Keep the patches of the builds you did not pass on the command
line: they are read back from patches.json.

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
NAME = b'ewgf_13f'

# Per build: the hooks (site, bytes replaced, what goes there) and the caves they jump to.
# In cave code: {label} = absolute address of a label/symbol, {rip:sym} = rip-relative operand to sym.
# Symbols: NAME (the condition name in .rdata), every cave name, and the ones in 'symbols'.
SPECS = [
    dict(
        version='2.2.31',
        sha256='26b98c5b62b29e0d9341823ffd56919d51319ac9d4d1f349161ed9daa1a20927',
        symbols=dict(STR_EQ=0x22a2, CHECK_13F=0x75ab0),
        caves=[
            # parser: the value of "condition" is not none / just_frame_df2 (error path at 0x681d7)
            dict(name='cave_parse', parent=0x66f60, asm=[
                'lea rdx, [{rip:NAME}]',
                'lea rcx, [r13 + 0x20]',             # the value (std::string)
                'call {STR_EQ}',                     # std::string == const char*
                'test al, al',
                'jne 0x6889f',                       # accepted
                'xor r12b, r12b',                    # original bytes at 0x681d7
                'mov byte ptr [rsp + 0x40], r12b',
                'jmp 0x681df',                       # "condition (none|just_frame_df2)" error
            ]),
            # loader: condition string (rcx = data, r8 = length) -> just-frame byte [rbp+0x229]
            dict(name='cave_load', parent=0x8d940, asm=[
                'cmp r8, 8',
                'jne orig',
                'movabs rax, 0x6633315f66677765',    # "ewgf_13f"
                'cmp qword ptr [rcx], rax',
                'jne 0x8f085',                       # unknown -> 0
                'mov byte ptr [rbp + 0x229], 2',     # 2 = ewgf_13f
                'jmp 0x8f08c',
                'orig:',
                'cmp r8, 0xe',                       # original bytes at 0x8f007
                'jne 0x8f085',
                'jmp 0x8f00d',                       # memcmp "just_frame_df2"
            ]),
            # rule move start, just-frame check entry (rsi = rule, [rsp+0x38] = input history)
            dict(name='cave_check', parent=0x5c8af, asm=[
                'cmp byte ptr [rsi + 0xd9], 2',
                'je ewgf',
                'mov ecx, r15d',                     # original bytes at 0x5ce0b
                'mov rdx, qword ptr [rsp + 0x40]',
                'jmp 0x5ce13',                       # just-frame loop
                'ewgf:',
                'mov rcx, qword ptr [rsp + 0x38]',
                'call {CHECK_13F}',                  # the 13f check of Kazuya / Devil Jin
                'test al, al',
                'jne 0x5cd44',                       # 13f -> effect
                'jmp 0x5ce5f',                       # not 13f -> RULE_NOT_JUST_FRAME, no effect
            ]),
        ],
        hooks=[
            dict(site=0x681d7, size=8, asm='jmp {cave_parse}', what='parser: unknown condition value'),
            dict(site=0x8f007, size=6, asm='jmp {cave_load}', what='loader: cmp r8, 14 (len "just_frame_df2")'),
            dict(site=0x5ccc9, size=5, asm='jmp 0x5ce0b', what='move start, < 16 frames: enter at 0x5ce0b (was 0x5ce0e, same ecx = 0)'),
            dict(site=0x5ce0b, size=8, asm='jmp {cave_check}', what='move start: just-frame check entry'),
        ],
        tests=dict(
            check_fn=0x75ab0,
            check=dict(entry=0x5ce0b, rule='rsi', flag=0xd9, hist=('rsp', 0x38), loop_rdx=('rsp', 0x40),
                       loop=0x5ce13, spawn=0x5cd44, fail=0x5ce5f, short_jmp=(0x5ccc9, 0x5ce0b)),
            load=dict(entry=0x8f007, ptr='rcx', length='r8', ewgf_stop=0x8f08c, flag=('mem', 'rbp', 0x229),
                      none_stop=0x8f085, jf_stop=0x8f00d),
            parse=dict(entry=0x681d7, value=('r13', 0x20), ok=0x6889f, error=0x681df,
                       error_flag=('mem', 'rsp', 0x40)),
        ),
    ),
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
                'xor r13b, r13b',                    # original bytes at 0x692b9
                'lea rdx, [{rip:COND_ERROR}]',       # "condition (none|just_frame_df2|combo_counted)"
                'jmp 0x692c3',
            ]),
            # loader: condition string (r9 = data, rcx = length); 0x8ff6b stores al in [rbp+0x209]
            dict(name='cave_load', parent=0x8e900, asm=[
                'cmp rcx, 8',
                'jne orig',
                'movabs rax, 0x6633315f66677765',    # "ewgf_13f"
                'cmp qword ptr [r9], rax',
                'jne 0x8ff69',                       # unknown -> 0
                'mov al, 2',                         # 2 = ewgf_13f
                'jmp 0x8ff6b',
                'orig:',
                'cmp rcx, 0xe',                      # original bytes at 0x8ff49
                'jne 0x8ff69',
                'jmp 0x8ff4f',                       # memcmp "just_frame_df2"
            ]),
            # rule move start (rsi = rule, [rbp+0x38] = input history, [rbp-0x10] = history + 4)
            dict(name='cave_check', parent=0x5c91d, asm=[
                'cmp byte ptr [rsi + 0xd9], 2',
                'je ewgf',
                'mov ecx, r15d',                     # original bytes at 0x5d902
                'mov rdx, qword ptr [rbp - 0x10]',
                'jmp 0x5d910',                       # just-frame loop
                'ewgf:',
                'mov rcx, qword ptr [rbp + 0x38]',
                'call {CHECK_13F}',
                'test al, al',
                'jne 0x5d834',                       # 13f -> effect
                'jmp 0x5d95c',                       # not 13f -> RULE_NOT_JUST_FRAME, no effect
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
            load=dict(entry=0x8ff49, ptr='r9', length='rcx', ewgf_stop=0x8ff6b, flag=('reg', 'al'),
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
    name_rva = rdata_lo
    unwind_rva = rdata_lo + 0x10
    symbols = dict(spec['symbols'], NAME=name_rva)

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

    # .rdata: condition name + one chained UNWIND_INFO per cave (v1, UNW_FLAG_CHAININFO, no codes)
    entries = {e[0]: e for e in img.pdata()}
    rdata = NAME + b'\0' * (0x10 - len(NAME))
    pdata = []
    for i, (cave, start, blob, listing) in enumerate(caves):
        parent = entries.get(cave['parent'])
        if not parent:
            raise SystemExit('%s: no .pdata entry at %#x' % (spec['version'], cave['parent']))
        rdata += bytes([0x21, 0, 0, 0]) + struct.pack('<III', *parent)
        pdata.append([start, start + len(blob), unwind_rva + 0x10 * i])
    if rdata_lo + len(rdata) > rdata_hi or img.read(rdata_lo, len(rdata)) != bytes(len(rdata)):
        raise SystemExit('%s: no room in .rdata' % spec['version'])
    writes.append(dict(rva=rdata_lo, old=bytes(len(rdata)).hex(), new=rdata.hex(),
                       what='condition name + unwind info chained to %s' % ', '.join(hex(c['parent']) for c in spec['caves']),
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
                       what='exception directory: entries of the %d caves' % len(pdata), asm=[]))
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
    for path in argv:
        data = open(path, 'rb').read()
        digest = hashlib.sha256(data).hexdigest()
        if digest not in specs:
            raise SystemExit('%s: no spec for sha256 %s' % (path, digest))
        table[digest] = build(specs[digest], data)
        print('T8Mods %s: %d writes, patched sha256 %s' % (specs[digest]['version'], len(table[digest]['writes']),
                                                          table[digest]['patched_sha256']))
    table = dict(sorted(table.items(), key=lambda kv: [int(x) for x in kv[1]['version'].split('.')]))
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(table, f, indent=1)
        f.write('\n')
    print('wrote', OUT)


if __name__ == '__main__':
    main(sys.argv[1:])
