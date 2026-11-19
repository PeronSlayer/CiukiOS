"""Authored registry interchange fixtures and independent readers for XF-5:
REGEDIT4 / Windows Registry Editor 5.00 text and Windows 9x CREG hives.
The CREG writer and reader here follow the libyal libcreg specification
separately from the C implementation (different layout choices: unpadded
entries, two data blocks, unterminated strings).
SPDX-License-Identifier: MIT"""
import struct

HKLM = 'HKEY_LOCAL_MACHINE'


def regedit4():
    t = ('REGEDIT4\r\n\r\n'
         f'[{HKLM}\\SOFTWARE\\Acme\\Game]\r\n'
         '@="Acme Game"\r\n'
         '"InstallDir"="C:\\\\Games\\\\Acme"\r\n'
         '"Name"="Caff\xe8 \\"Ciuki\\" \u20ac"\r\n'
         '"Level"=dword:0000000a\r\n'
         '"Flags"=hex:01,02,ff,\\\r\n  00,10\r\n'
         '"Expand"=hex(2):25,50,41,54,48,25,00\r\n'
         '"Multi"=hex(7):61,00,62,00,00\r\n'
         '"Old"="gone"\r\n'
         '; comment line\r\n'
         '\r\n'
         f'[{HKLM}\\SOFTWARE\\Acme\\Game\\Sub Key]\r\n'
         '"Empty"=hex:\r\n'
         '"AsHex"=hex(1):43,61,66,e8,00\r\n'
         '\r\n'
         f'[{HKLM}\\SOFTWARE\\Acme\\Remove]\r\n'
         '"x"="y"\r\n'
         '\r\n'
         f'[-{HKLM}\\SOFTWARE\\Acme\\Remove]\r\n'
         f'[{HKLM}\\SOFTWARE\\Acme\\Game]\r\n'
         '"Old"=-\r\n')
    return t.encode('cp1252')


def regedit5():
    t = ('Windows Registry Editor Version 5.00\r\n\r\n'
         f'[{HKLM}\\SOFTWARE\\Acme\\Game]\r\n'
         '@="Acme Game"\r\n'
         '"Name"="Caff\u00e8 \u20ac \\"Ciuki\\" \U0001f415"\r\n'
         '"Level"=dword:ffffffff\r\n'
         '"Flags"=hex:01,02,ff,\\\r\n  00,10\r\n'
         '"Wide"=hex(1):43,00,69,00,75,00,6b,00,69,00,00,00\r\n'
         '\r\n'
         f'[{HKLM}\\SOFTWARE\\Acme\\Game\\\u00dcber]\r\n'
         '"k"="v"\r\n')
    return b'\xff\xfe' + t.encode('utf-16-le')


def expected_text_dump(version):
    """Dump lines expected after importing the fixture into an empty System root."""
    g = 'System\\HKEY_LOCAL_MACHINE\\SOFTWARE\\Acme\\Game'
    lines = ['K System', 'K System\\HKEY_LOCAL_MACHINE', 'K System\\HKEY_LOCAL_MACHINE\\SOFTWARE',
             'K System\\HKEY_LOCAL_MACHINE\\SOFTWARE\\Acme', 'K ' + g]
    def S(name, s): return f'V {name}|S|' + s.encode('utf-8').hex()
    if version == 4:
        lines += [S('', 'Acme Game'), S('InstallDir', 'C:\\Games\\Acme'), S('Name', 'Caff\u00e8 "Ciuki" \u20ac'),
                  'V Level|I|0a000000', 'V Flags|B|0102ff0010', 'V Expand|B|25504154482500',
                  'V Multi|B|6100620000']
        lines += ['K ' + g + '\\Sub Key', 'V Empty|B|', S('AsHex', 'Caf\u00e8')]
    else:
        lines += [S('', 'Acme Game'), S('Name', 'Caff\u00e8 \u20ac "Ciuki" \U0001f415'), 'V Level|I|ffffffff',
                  'V Flags|B|0102ff0010', S('Wide', 'Ciuki')]
        lines += ['K ' + g + '\\\u00dcber', S('k', 'v')]
    return lines


# ---- independent text reader (python) ---------------------------------------
def parse_text(data):
    """-> dict key -> list of (name, kind, bytes); kind S/I/B. Independent of the C parser."""
    if data[:2] == b'\xff\xfe': text = data[2:].decode('utf-16-le'); ver = 5
    else: text = data.decode('cp1252'); ver = 4
    lines = text.replace('\r\n', '\n').split('\n')
    assert lines[0] in ('REGEDIT4', 'Windows Registry Editor Version 5.00'), lines[0]
    out = {}; key = None; i = 1
    while i < len(lines):
        l = lines[i]; i += 1
        if not l.strip() or l.startswith(';'): continue
        if l.startswith('['):
            key = l[1:l.rindex(']')]; out.setdefault(key, []); continue
        while l.endswith('\\'): l = l[:-1] + lines[i].strip(); i += 1
        if l.startswith('@='): name, rest = '', l[2:]
        else:
            j = 1; name = ''
            while l[j] != '"':
                if l[j] == '\\': j += 1
                name += l[j]; j += 1
            rest = l[j + 2:]
        if rest.startswith('"'):
            s = ''; j = 1
            while rest[j] != '"':
                if rest[j] == '\\': j += 1
                s += rest[j]; j += 1
            out[key].append((name, 'S', s.encode('utf-8')))
        elif rest.startswith('dword:'): out[key].append((name, 'I', bytes.fromhex(rest[6:])[::-1]))
        elif rest.startswith('hex:'): out[key].append((name, 'B', bytes.fromhex(rest[4:].replace(',', ''))))
        elif rest.startswith('hex(1):'):
            raw = bytes.fromhex(rest[7:].replace(',', ''))
            s = raw.decode('utf-16-le' if ver == 5 else 'cp1252').rstrip('\0')
            out[key].append((name, 'S', s.encode('utf-8')))
        else: raise ValueError(rest)
    return out


# ---- CREG ----------------------------------------------------------------
def _hash(name): return sum(c for c in name.upper().encode('cp1252') if c < 0x80) & 0xffffffff


def creg_build(tree, split_after=3):
    """tree: {'values': [(name, type, bytes)], 'children': [(name, subtree)]}. Entries are unpadded,
    keys are spread over two RGDB blocks after `split_after` keys, REG_SZ data carries no terminator."""
    nodes = []
    def walk(t, name, parent):
        idx = len(nodes); nodes.append({'t': t, 'name': name, 'parent': parent, 'child': -1, 'next': -1})
        prev = -1
        for cn, ct in t['children']:
            c = walk(ct, cn, idx)
            if prev < 0: nodes[idx]['child'] = c
            else: nodes[prev]['next'] = c
            prev = c
        return idx
    walk(tree, '', -1)
    blocks = [[], []]; counters = [0, 0]
    for n, node in enumerate(nodes):
        b = 0 if n < split_after else 1
        node['block'] = b; node['index'] = counters[b]; counters[b] += 1; blocks[b].append(node)
    def entry(node):
        body = b''
        name = node['name'].encode('cp1252')
        vals = node['t']['values']
        for vn, vt, vd in vals:
            vnb = vn.encode('cp1252'); body += struct.pack('<IIHH', vt, 0, len(vnb), len(vd)) + vnb + vd
        size = 20 + len(name) + len(body)
        return struct.pack('<IHHIHHI', size, node['index'], 0, size, len(name), len(vals), 0) + name + body
    rgdb = b''
    for b, ns in enumerate(blocks):
        data = b''.join(entry(n) for n in ns)
        rgdb += b'RGDB' + struct.pack('<IIHHIHHII', 32 + len(data), 0, 8, b, len(data), 0, 0, 0, 0) + data
    rgkn_size = 32 + 28 * len(nodes)
    rgkn = b'RGKN' + struct.pack('<IIIIIII', rgkn_size, 32, 0, 0, 0, 0, 0)
    off = lambda i: 0xffffffff if i < 0 else 32 + 28 * i
    for i, n in enumerate(nodes):
        rgkn += struct.pack('<IIIIIIHH', 0, _hash(n['name']), 0xffffffff, off(n['parent']), off(n['child']), off(n['next']), n['index'], n['block'])
    head = b'CREG' + struct.pack('<HHIIHHHHII', 0, 1, 32 + rgkn_size, 0, 2, 0, 0, 1, 0, 0)
    return head + rgkn + rgdb


def creg_read(data):
    """Independent CREG reader -> {path: [(name, type, bytes)]}, built from the flat RGKN entry list."""
    assert data[:4] == b'CREG'
    first_rgdb = struct.unpack_from('<I', data, 8)[0]; nblocks = struct.unpack_from('<H', data, 16)[0]
    rgkn_size, entries = struct.unpack_from('<II', data, 32 + 4)[0], struct.unpack_from('<I', data, 32 + 8)[0]
    blocks = []; at = first_rgdb
    for _ in range(nblocks):
        assert data[at:at + 4] == b'RGDB'; size = struct.unpack_from('<I', data, at + 4)[0]
        blocks.append(data[at:at + size]); at += size
    def key_entry(block, index):
        b = blocks[block]; pos = 32
        while pos < len(b):
            size, idx = struct.unpack_from('<IH', b, pos)
            if idx == index:
                nl, nv = struct.unpack_from('<HH', b, pos + 12)
                name = b[pos + 20:pos + 20 + nl].decode('cp1252'); p = pos + 20 + nl; vals = []
                for _ in range(nv):
                    t, _, vnl, dl = struct.unpack_from('<IIHH', b, p); p += 12
                    vn = b[p:p + vnl].decode('cp1252'); p += vnl; vals.append((vn, t, b[p:p + dl])); p += dl
                return name, vals
            pos += size
        raise KeyError((block, index))
    count = (rgkn_size - entries) // 28; nodes = []
    for i in range(count):
        o = 32 + entries + 28 * i
        parent, idx, blk = struct.unpack_from('<I', data, o + 12)[0], *struct.unpack_from('<HH', data, o + 24)
        nodes.append((parent, idx, blk))
    paths = {}; out = {}
    for i, (parent, idx, blk) in enumerate(nodes):
        name, vals = key_entry(blk, idx)
        p = '' if parent == 0xffffffff else (paths[(parent - entries) // 28] + '\\' + name if paths[(parent - entries) // 28] else name)
        paths[i] = p; out[p] = vals
    return out


CREG_TREE = {'values': [('Version', 1, b'4.10.2222'), ('Counter', 4, struct.pack('<I', 7))], 'children': [
    ('Software', {'values': [], 'children': [
        ('Acme', {'values': [('Path', 1, b'C:\\Acme'), ('Blob', 3, bytes(range(5)))], 'children': [
            ('Sub\u00e8', {'values': [('N', 4, struct.pack('<I', 0xfffffffe))], 'children': []})]})]}),
    ('Empty', {'values': [], 'children': []})]}


def creg_expected_dump(prefix):
    S = lambda n, b: f'V {n}|S|' + b.hex()
    lines = [f'K {prefix}', S('Version', b'4.10.2222'), 'V Counter|I|07000000',
             f'K {prefix}\\Software', f'K {prefix}\\Software\\Acme', S('Path', b'C:\\Acme'), 'V Blob|B|0001020304',
             f'K {prefix}\\Software\\Acme\\Sub\u00e8', 'V N|I|feffffff', f'K {prefix}\\Empty']
    return lines
