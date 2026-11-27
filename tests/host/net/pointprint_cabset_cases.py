"""Independent authored linked-cabinet-set vectors ([MS-CAB] 2.3-2.5).

Only authored payloads; no production parser/encoder or vendor cabinet is used.
Sets cross cabinets at CFDATA block boundaries and inside one block (the first
piece carries cbUncomp==0), with members continued across one, two or more
boundaries. They do not establish interoperability with original driver sets.
"""
# SPDX-License-Identifier: MIT
import errno
import hashlib
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import zlib

from pointprint_cab_cases import FRAME, LIMIT, checksum, lzx_plain
from pointprint_media_cases import media_inf, ROOT

PREV, NEXT = 1, 2


def blocks_for(content, method, chunk=FRAME):
    """[(packed, uncompressed_length)] with the same slicing rules as cabinet()."""
    encoded = lzx_plain(content) if method & 15 == 3 and content else b''
    slices = [content[i:i + chunk] for i in range(0, len(content), chunk)]
    blocks = []
    for at, data in enumerate(slices):
        if method == 0:
            packed = data
        elif method == 1:
            history = content[max(0, at * chunk - FRAME):at * chunk]
            compressor = (zlib.compressobj(9, zlib.DEFLATED, -15, zdict=history) if history
                          else zlib.compressobj(9, zlib.DEFLATED, -15))
            packed = b'CK' + compressor.compress(data) + compressor.flush()
        else:
            first = 0 if at == 0 else 16 + at * chunk
            last = len(encoded) if at + 1 == len(slices) else 16 + (at + 1) * chunk
            packed = encoded[first:last]
        blocks.append((packed, len(data)))
    return blocks


def cfdata(piece, uncompressed, *, checksums=True, damage=False):
    sizes = struct.pack('<HH', len(piece), uncompressed)
    total = checksum(sizes, checksum(piece)) if checksums else 0
    return struct.pack('<I', total ^ (1 if damage else 0)) + sizes + piece


def cab_part(set_id, index, count, names, labels, folders, files, *, flags=None,
             strings=None, index_field=None, set_field=None):
    """folders=[(method, [(piece, cbUncomp)])], files=[(name, size, offset, fidx)]."""
    flags = (PREV if index else 0) | (NEXT if index + 1 < count else 0) if flags is None else flags
    text = b''
    if strings is not None:
        text = strings
    else:
        if flags & PREV:
            text += names[index - 1].encode() + b'\0' + labels[index - 1].encode() + b'\0'
        if flags & NEXT:
            text += names[index + 1].encode() + b'\0' + labels[index + 1].encode() + b'\0'
    table = bytearray()
    for name, size, offset, fidx in files:
        table += struct.pack('<IIHHHH', size, offset, fidx, 0, 0, 0x20) + name.encode() + b'\0'
    file_at = 36 + len(text) + 8 * len(folders)
    start = file_at + len(table)
    entries, data = bytearray(), bytearray()
    for method, pieces in folders:
        entries += struct.pack('<IHH', start + len(data), len(pieces), method)
        for piece, uncompressed in pieces:
            data += cfdata(piece, uncompressed)
    size = start + len(data)
    header = struct.pack('<4sIIIIIBBHHHHH', b'MSCF', 0, size, 0, file_at, 0, 3, 1, len(folders), len(files),
                         flags, set_id if set_field is None else set_field,
                         index if index_field is None else index_field)
    return header + text + bytes(entries) + bytes(table) + bytes(data)


def split_set(members, method, bounds, *, chunk=FRAME, set_id=7, names=None, labels=None):
    """One logical folder cut at bounds=[(block, fraction)] into len(bounds)+1 cabinets.

    fraction 0 cuts before the block; 0<fraction<1 splits that block's packed
    bytes (the first piece has cbUncomp==0). The same block may be cut twice.
    Returns (parts, names)."""
    content = b''.join(data for _, data in members)
    blocks = blocks_for(content, method, chunk)
    count = len(bounds) + 1
    names = names or [f'drv{i + 1}.cab' for i in range(count)]
    labels = labels or [f'Disk {i + 1}' for i in range(count)]
    cuts = [(0, 0)]
    for block, fraction in bounds:
        length = len(blocks[block][0])
        cuts.append((block, int(length * fraction) if fraction else 0))
    cuts.append((len(blocks), 0))
    pieces, completes = [], {}
    for cab in range(count):
        (b0, o0), (b1, o1) = cuts[cab], cuts[cab + 1]
        cab_pieces = []
        for i in range(b0, b1 + (1 if o1 else 0)):
            packed, length = blocks[i]
            a = o0 if i == b0 else 0
            z = o1 if (i == b1 and o1) else len(packed)
            final = z == len(packed)
            cab_pieces.append((packed[a:z], length if final else 0))
            if final:
                completes[i] = cab
        pieces.append(cab_pieces)
    starts = [0]
    for _, length in blocks:
        starts.append(starts[-1] + length)
    per_cab = [[] for _ in range(count)]
    offset = 0
    for name, data in members:
        first = next(i for i in range(len(blocks)) if starts[i + 1] > offset)
        last = next(i for i in range(len(blocks)) if starts[i + 1] >= offset + len(data))
        s, e = completes[first], completes[last]
        for cab in range(s, e + 1):
            fidx = 0 if s == e else 0xfffe if cab == s else 0xfffd if cab == e else 0xffff
            per_cab[cab].append((name.upper(), len(data), offset, fidx))
        offset += len(data)
    parts = [cab_part(set_id, cab, count, names, labels, [(method, pieces[cab])], per_cab[cab])
             for cab in range(count)]
    return parts, names


def cabset_cases(test, binary, media_binary):
    cases = 0
    rng = random.Random(203604)

    def run(parts, *, member='source.dll', payload=None, error=0, fail=0, status=-errno.ECANCELED,
            limit=LIMIT, tamper=None):
        nonlocal cases
        cases += 1
        with tempfile.TemporaryDirectory(prefix='pointprint-cabset-') as tmp:
            paths = []
            for at, data in enumerate(parts):
                paths.append(Path(tmp) / f'part{at}.cab')
                paths[-1].write_bytes(data)
            command = [str(binary), str(paths[0]), member, str(-error), str(fail), str(status), str(limit),
                       *map(str, paths[1:])]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'cabset {cases}: {command[2:7]}\n{result.stderr}')
            if not error:
                test.assertIn('HASH:' + hashlib.sha256(payload).hexdigest(), result.stdout)
            return int(result.stdout.split('POLLS:')[-1]) if 'POLLS:' in result.stdout else 0

    def link(data, *, error=0, expect=None):
        nonlocal cases
        cases += 1
        with tempfile.TemporaryDirectory(prefix='pointprint-cablink-') as tmp:
            path = Path(tmp) / 'link.cab'
            path.write_bytes(data)
            command = [str(binary), str(path), 'link', str(-error), '0', '0', str(LIMIT)]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'cablink {cases}: {result.stderr}')
            if expect:
                test.assertIn('LINK:' + expect, result.stdout)

    members = [('source.dll', bytes(rng.randrange(256) for _ in range(250))),
               ('middle.dat', b'M' * 600),
               ('tail.txt', b'Tail of the folder bytes')]
    everything = b''.join(data for _, data in members)

    def check_all(parts, method=0, **kw):
        for name, data in members:
            run(parts, member=name.lower(), payload=data, **kw)

    cut_sets = {
        'clean': [(3, 0)],
        'split-block': [(3, 0.5)],
        'three': [(2, 0.25), (5, 0)],
        'triple-split': [(4, 0.3), (4, 0.7)],
        'split-then-clean': [(2, 0.6), (6, 0)],
    }
    for method in (0, 1):
        for label, bounds in cut_sets.items():
            parts, _ = split_set(members, method, bounds, chunk=100)
            check_all(parts)
    # LZX frames are not independently sized: cut a three-frame stream at its
    # frame boundary and inside the middle frame.
    big = bytes(rng.randrange(256) for _ in range(FRAME * 2 + 77))
    for bounds in ([(1, 0)], [(1, 0.5)], [(1, 0.4), (2, 0)]):
        parts, _ = split_set([('source.dll', big)], 0x0f03, bounds)
        run(parts, payload=big)
    parts, _ = split_set([('source.dll', big)], 1, [(1, 0.5)])
    run(parts, payload=big)

    base, names = split_set(members, 1, [(2, 0.25), (5, 0)], chunk=100)
    labels = ['Disk 1', 'Disk 2', 'Disk 3']
    polls = run(base, member='middle.dat', payload=members[1][1])
    for at in range(polls):
        run(base, member='middle.dat', fail=at + 1, error=errno.ECANCELED)
    run(base, member='middle.dat', payload=members[1][1], limit=len(everything))
    run(base, member='middle.dat', error=errno.EFBIG, limit=len(everything) - 1)
    run(base, member='absent.dat', error=errno.ENOENT)

    # Link-field oracle: names fold to the canonical form, labels stay text.
    two, _ = split_set(members, 0, [(3, 0)], chunk=100, names=['DRV1.CAB', 'Drv2.Cab'],
                       labels=['First disk', 'Second, disk'])
    link(two[0], expect='2,7,0,,drv2.cab,,Second, disk')
    link(two[1], expect='1,7,1,drv1.cab,,First disk,')
    link(base[1], expect='3,7,1,drv1.cab,drv3.cab,Disk 1,Disk 3')

    def string_cab(text, flags):
        return cab_part(7, 1, 2, [], [], [(0, [(b'X', 1)])], [('A', 1, 0, 0)], flags=flags, strings=text)

    link(string_cab(b'prev.cab\0Disk 1\0', PREV), expect='1,7,1,prev.cab,,Disk 1,')
    for text, error in ((b'sub\\prev.cab\0d\0', errno.EINVAL), (b'a/prev.cab\0d\0', errno.EINVAL),
                        (b'c:prev.cab\0d\0', errno.EINVAL), (b'\0d\0', errno.EINVAL),
                        (b'prev.cab\0d\x01\0', errno.EINVAL), (b'prev\xe9.cab\0d\0', errno.EINVAL),
                        (b'con\0d\0', errno.EINVAL), (b'prev.cab\0' + b'D' * 256 + b'\0', errno.EPROTO),
                        (b'prev.cab\0' + b'D' * 255 + b'\0', 0), (b'x' * 64 + b'\0d\0', errno.EINVAL)):
        link(string_cab(text, PREV), error=error)

    # Folder-level mixtures: two logical folders where only the second crosses,
    # and a third that starts in the second cabinet.
    f0 = [(b'Zero folder payload', 19)]
    blocks = blocks_for(b'A' * 150 + b'B' * 40, 0, 100)
    cut = len(blocks[1][0]) // 2
    first = cab_part(3, 0, 2, ['m1.cab', 'm2.cab'], ['One', 'Two'],
                     [(0, f0), (0, [blocks[0], (blocks[1][0][:cut], 0)])],
                     [('ZERO.DAT', 19, 0, 0), ('CROSS.DAT', 190, 0, 0xfffe)])
    second = cab_part(3, 1, 2, ['m1.cab', 'm2.cab'], ['One', 'Two'],
                      [(0, [(blocks[1][0][cut:], blocks[1][1])]), (0, [(b'Third folder', 12)])],
                      [('CROSS.DAT', 190, 0, 0xfffd), ('THIRD.DAT', 12, 0, 1)])
    run([first, second], member='zero.dat', payload=b'Zero folder payload')
    run([first, second], member='cross.dat', payload=b'A' * 150 + b'B' * 40)
    run([first, second], member='third.dat', payload=b'Third folder')

    # Link/structure refusals. A lone cabinet naming a neighbour is unsupported;
    # an incomplete or inconsistent set is a protocol error.
    run(base[:1], error=errno.EOPNOTSUPP)
    run(base[1:2], error=errno.EOPNOTSUPP)
    run(base[:2], error=errno.EPROTO)
    run(base[1:], error=errno.EPROTO)
    run([base[0], base[2], base[1]], error=errno.EPROTO)
    run([base[0], base[1], base[1]], error=errno.EPROTO)
    run([base[0], base[1], base[2], base[2]], error=errno.EPROTO)
    other, _ = split_set(members, 1, [(2, 0.25), (5, 0)], chunk=100, set_id=8)
    run([base[0], other[1], base[2]], error=errno.EPROTO)
    run([base[0], base[1], other[2]], error=errno.EPROTO)

    def mutate(part, offset, value, fmt='H'):
        data = bytearray(part)
        struct.pack_into('<' + fmt, data, offset, value)
        return bytes(data)

    run([mutate(base[0], 34, 1), base[1], base[2]], error=errno.EPROTO)      # iCabinet
    run([base[0], mutate(base[1], 34, 5), base[2]], error=errno.EPROTO)
    run([base[0], mutate(base[1], 30, 4 | PREV), base[2]], error=errno.EPROTO)  # NEXT lost
    run([mutate(base[0], 30, NEXT | 4), base[1], base[2]], error=errno.EPROTO)

    # Authoring-level refusals built from explicit parts.
    pieces = blocks_for(b'Q' * 200, 0, 100)
    names2, labels2 = ['a.cab', 'b.cab'], ['A', 'B']

    def pair(files0, files1, folders0, folders1, **kw):
        return [cab_part(5, 0, 2, names2, labels2, folders0, files0),
                cab_part(5, 1, 2, names2, labels2, folders1, files1)]

    clean = pair([('A.DAT', 200, 0, 0xfffe)], [('A.DAT', 200, 0, 0xfffd)],
                 [(0, [pieces[0]])], [(0, [pieces[1]])])
    run(clean, member='a.dat', payload=b'Q' * 200)
    # continued entries must repeat the earlier entry exactly
    for old in ([('A.DAT', 200, 0, 0xfffe)],):
        run(pair(old, [('A.DAT', 199, 0, 0xfffd)], [(0, [pieces[0]])], [(0, [pieces[1]])]), error=errno.EPROTO)
        run(pair(old, [('A.DAT', 200, 1, 0xfffd)], [(0, [pieces[0]])], [(0, [pieces[1]])]), error=errno.EPROTO)
        run(pair(old, [('B.DAT', 200, 0, 0xfffd)], [(0, [pieces[0]])], [(0, [pieces[1]])]), error=errno.EPROTO)
        run(pair(old, [('A.DAT', 200, 0, 0)], [(0, [pieces[0]])], [(0, [pieces[1]])]), error=errno.EEXIST)
        run(pair(old, [('X.DAT', 5, 0, 0)], [(0, [pieces[0]])], [(0, [pieces[1]])]), error=errno.EPROTO)
        run(pair(old, [('A.DAT', 200, 0, 0xfffd), ('A2.DAT', 5, 200, 0)], [(0, [pieces[0]])],
                 [(0, [pieces[1]])]), member='a2.dat', payload=b'Q' * 5, error=errno.EPROTO)
    run(pair([('A.DAT', 200, 0, 0xfffd)], [('A.DAT', 200, 0, 0xfffd)], [(0, [pieces[0]])], [(0, [pieces[1]])]),
        error=errno.EPROTO)  # continued from a cabinet that does not exist
    run(pair([('A.DAT', 200, 0, 0xffff)], [('A.DAT', 200, 0, 0xfffd)], [(0, [pieces[0]])], [(0, [pieces[1]])]),
        error=errno.EPROTO)
    run(pair([('A.DAT', 200, 0, 0xfffe)], [('A.DAT', 200, 0, 0xfffd)], [(0, [pieces[0]])], [(1, [pieces[1]])]),
        error=errno.EPROTO)  # merged folders disagree on the method
    # split blocks only end a cabinet's segment and need a continuation
    cut = len(pieces[1][0]) // 2
    run(pair([('A.DAT', 200, 0, 0xfffe)], [('A.DAT', 200, 0, 0xfffd)],
             [(0, [pieces[0], (pieces[1][0][:cut], 0)])], [(0, [(pieces[1][0][cut:], 100)])]),
        member='a.dat', payload=b'Q' * 200)
    run(pair([('A.DAT', 200, 0, 0xfffe)], [('A.DAT', 200, 0, 0xfffd)],
             [(0, [(pieces[0][0][:5], 0), pieces[0]])], [(0, [(pieces[1][0][cut:], 100)])]),
        error=errno.EPROTO)  # a split piece in the middle of a segment
    run(pair([('A.DAT', 200, 0, 0)], [('B.DAT', 5, 0, 0)],
             [(0, [pieces[0], (pieces[1][0], 0)])], [(0, [(b'Z' * 5, 5)])]), error=errno.EPROTO)  # split, no members
    run(pair([('A.DAT', 200, 0, 0)], [('B.DAT', 5, 0, 0)],
             [(0, pieces)], [(0, [(b'Z' * 5, 5)])]), member='b.dat', payload=b'Z' * 5)  # clean second folder
    run(pair([('A.DAT', 100, 0, 0)], [('B.DAT', 5, 0, 0)],
             [(0, [(pieces[0][0], 0)])], [(0, [(b'Z' * 5, 5)])]), error=errno.EPROTO)  # last cabinet piece split
    run(pair([('A.DAT', 200, 0, 0xfffe)], [('A.DAT', 200, 0, 0xfffd)],
             [(0, [pieces[0]])], [(0, [(pieces[1][0], 0)])]), error=errno.EPROTO)
    # per-piece checksums: damage either half
    run([cab_part(5, 0, 2, names2, labels2, [(0, [pieces[0], (pieces[1][0][:cut], 0)])],
                  [('A.DAT', 200, 0, 0xfffe)]),
         cab_part(5, 1, 2, names2, labels2, [(0, [(pieces[1][0][cut:], 100)])], [('A.DAT', 200, 0, 0xfffd)])],
        member='a.dat', payload=b'Q' * 200)
    data = bytearray(cab_part(5, 0, 2, names2, labels2, [(0, [pieces[0], (pieces[1][0][:cut], 0)])],
                              [('A.DAT', 200, 0, 0xfffe)]))
    data[-3] ^= 1
    run([bytes(data), cab_part(5, 1, 2, names2, labels2, [(0, [(pieces[1][0][cut:], 100)])],
                                [('A.DAT', 200, 0, 0xfffd)])], error=errno.EPROTO)
    data = bytearray(cab_part(5, 1, 2, names2, labels2, [(0, [(pieces[1][0][cut:], 100)])],
                              [('A.DAT', 200, 0, 0xfffd)]))
    data[-2] ^= 1
    run([cab_part(5, 0, 2, names2, labels2, [(0, [pieces[0], (pieces[1][0][:cut], 0)])],
                  [('A.DAT', 200, 0, 0xfffe)]), bytes(data)], error=errno.EPROTO)
    # uncompressed joins must equal cbUncomp; a join may not exceed the 38 KiB bound
    run([cab_part(5, 0, 2, names2, labels2, [(0, [(b'Q' * 50, 0)])], [('A.DAT', 100, 0, 0xfffe)]),
         cab_part(5, 1, 2, names2, labels2, [(0, [(b'Q' * 51, 100)])], [('A.DAT', 100, 0, 0xfffd)])],
        error=errno.EPROTO)
    huge = b'CK' + b'\0' * 29998
    run([cab_part(5, 0, 2, names2, labels2, [(1, [(huge, 0)])], [('A.DAT', 100, 0, 0xfffe)]),
         cab_part(5, 1, 2, names2, labels2, [(1, [(huge, 100)])], [('A.DAT', 100, 0, 0xfffd)])],
        error=errno.EPROTO)
    # set size bound: PP_CAB_SET cabinets decode, one more is refused
    def chain(count):
        names = [f'c{i}.cab' for i in range(count)]
        labels = [f'D{i}' for i in range(count)]
        files = lambda i: [(f'F{i}.DAT', 4, 0, 0)]  # noqa: E731
        return [cab_part(9, i, count, names, labels, [(0, [(b'ABCD', 4)])], files(i)) for i in range(count)]
    run(chain(32), member='f0.dat', payload=b'ABCD')
    run(chain(32), member='f31.dat', payload=b'ABCD')
    run(chain(33), error=errno.E2BIG)
    # single-cabinet behaviour is unchanged through the set entry point
    run([base[0]], error=errno.EOPNOTSUPP)
    for prefix in range(0, len(base[1]), 11):
        run([base[0], base[1][:prefix], base[2]], error=errno.EPROTO)
    for prefix in range(0, len(base[0]), 23):
        run([base[0][:prefix], base[1], base[2]], error=errno.EPROTO)

    # Media: the copier locates later cabinets only by link name, on the plan's
    # declared disk or beside the first one, and binds every part to a snapshot.
    def media(parts, *, fault='ok', expected=0, names=None, disks=None, remove=None, declared=(),
              extra_disk=1):
        """parts are cabinets named drivers.cab, drivers2.cab, ...; disks[i] is the directory of part i."""
        nonlocal cases
        cases += 1
        names = names or [f'drivers{"" if i == 0 else i + 1}.cab' for i in range(len(parts))]
        disks = disks or ['disk'] * len(parts)
        with tempfile.TemporaryDirectory(prefix='pointprint-cabset-media-') as tmp:
            tmp = Path(tmp)
            source, stage = tmp / 'source', tmp / 'stage'
            source.mkdir(); stage.mkdir()
            for i, (name, data, disk) in enumerate(zip(names, parts, disks)):
                (source / disk).mkdir(exist_ok=True)
                if remove != i:
                    (source / disk / name).write_bytes(data)
            inf = media_inf(disk='disk', tag='drivers.cab')
            inf = inf.replace(b'MODEL.DRV,SOURCE.DLL,,0', b'MODEL.DRV,SOURCE.DLL,,0\nEXTRA.DAT,EXTRA.DAT,,0')
            inf = inf.replace(b'SOURCE.DLL=1,,0', f'SOURCE.DLL=1,,0\nEXTRA.DAT={extra_disk},,0'.encode())
            for number, (cabinet, directory) in enumerate(declared, 2):
                inf = inf.replace(b'1="Authored disk",drivers.cab,,disk\n',
                                  b'1="Authored disk",drivers.cab,,disk\n' +
                                  f'{number}="Disk {number}",{cabinet},,{directory}\n'.encode())
            path = tmp / 'printer.inf'; path.write_bytes(inf)
            command = [str(media_binary), str(path), '-', str(source), str(stage), fault, str(-expected), ROOT]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'cabset media {cases} {fault}: {result.stderr}')
            if expected:
                test.assertEqual(list(stage.iterdir()), [])
                return None
            output = Path(next(line[7:] for line in result.stdout.splitlines() if line.startswith('STAGED:')))
            return {item.name: item.read_bytes() for item in output.iterdir()}

    model = payload_a = members[0][1][:60] + b'-' * 160
    second = b'Second file'

    def named(bounds, method, **kw):
        count = len(bounds) + 1
        names = [f'drivers{"" if i == 0 else i + 1}.cab' for i in range(count)]
        return split_set([('SOURCE.DLL', model), ('EXTRA.DAT', second)], method, bounds, chunk=100,
                         names=names, **kw)[0]

    for bounds in ([(1, 0)], [(1, 0.5)], [(1, 0.5), (2, 0)]):
        for method in (0, 1):
            out = media(named(bounds, method))
            test.assertEqual(out['model.drv'], model)
            test.assertEqual(out['extra.dat'], second)
    # EXTRA.DAT lives only in the last cabinet, which the plan declares on its own disk:
    # that cabinet is the named one, so the set is walked backwards to its head.
    parts = named([(1, 0.5), (2, 0)], 1)
    # (an intermediate cabinet on yet another disk, named by no plan file, is not located)
    out = media(parts, disks=['disk', 'disk', 'disk'], extra_disk=1)
    test.assertEqual(out['extra.dat'], second)
    out = media(named([(1, 0.5)], 0), disks=['disk', 'disk2'], extra_disk=2, declared=[('drivers2.cab', 'disk2')])
    test.assertEqual(out['extra.dat'], second)
    # continuation found on the plan's disk, not beside the first cabinet
    media(named([(1, 0.5)], 0), disks=['disk', 'elsewhere'], expected=errno.ENOENT)
    for fault, error in (('cancel', errno.ECANCELED), ('logoff', errno.EACCES), ('read-error', errno.EIO),
                         ('read-timeout', errno.ETIMEDOUT), ('close', errno.EIO), ('cab-denied', errno.EACCES),
                         ('cab-between', errno.ESTALE), ('part-between', errno.ESTALE),
                         ('overread', errno.EPROTO)):
        media(named([(1, 0.5)], 1), fault=fault, expected=error)
    media(named([(1, 0.5)], 1), remove=1, expected=errno.ENOENT)
    media(named([(1, 0.5), (2, 0)], 1), remove=2, expected=errno.ENOENT)
    # links must be reciprocal, unique and name only plain cabinets
    good = named([(1, 0.5), (2, 0)], 0)
    loop = list(good)
    loop[2] = cab_part(7, 2, 3, [], [], [(0, [(b'x', 1)])], [('Z.DAT', 1, 0, 0)], flags=PREV | NEXT,
                       strings=b'drivers2.cab\0b\0drivers.cab\0a\0')
    media(loop, expected=errno.EPROTO)
    media([good[0], good[2], good[1]], expected=errno.EPROTO)  # drivers2.cab is the third cabinet
    media(good[:1], expected=errno.ENOENT)  # the next cabinet is not on the disk
    return cases
