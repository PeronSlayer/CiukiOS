"""Independent Cabinet SDK envelope + Python zlib MSZIP oracle.

Only authored payloads. LZX vectors encode its specified uncompressed block
format; they do not establish original Windows driver/DDI interoperability.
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

from pointprint_media_cases import media_inf, plan_hash, ROOT

FRAME = 32768
LIMIT = 32 * 1024 * 1024


def checksum(data, seed=0):
    full = len(data) // 4 * 4
    for at in range(0, full, 4):
        seed ^= int.from_bytes(data[at:at + 4], 'little')
    return seed ^ int.from_bytes(data[full:], 'big')


def lzx_plain(data):
    bits = '0' + '011' + f'{len(data):024b}'  # no E8 transform; uncompressed block
    bits += '0' * (-len(bits) % 16)
    header = b''.join(struct.pack('<H', int(bits[i:i + 16], 2)) for i in range(0, len(bits), 16))
    return header + struct.pack('<III', 1, 1, 1) + data + (b'\0' if len(data) & 1 else b'')


def cabinet(members, methods=(0,), *, reserves=(0, 0, 0), checksums=True, chunk=FRAME):
    """members=(name, bytes, folder); no production parser/encoder is used."""
    contents = [b'' for _ in methods]
    files = bytearray()
    for name, data, folder in members:
        files += struct.pack('<IIHHHH', len(data), len(contents[folder]), folder, 0, 0, 0x20)
        files += name.encode('ascii') + b'\0'
        contents[folder] += data
    hres, fres, dres = reserves
    optional = struct.pack('<HBB', hres, fres, dres) + b'H' * hres if any(reserves) else b''
    file_at = 36 + len(optional) + len(methods) * (8 + fres)
    start = file_at + len(files)
    folders = bytearray()
    data_blocks = bytearray()
    for content, method in zip(contents, methods):
        blocks = bytearray()
        encoded = lzx_plain(content) if method & 15 == 3 and content else b''
        slices = [content[i:i + chunk] for i in range(0, len(content), chunk)]
        for at, data in enumerate(slices):
            if method == 0:
                packed = data
            elif method == 1:
                history = content[max(0, at * chunk - FRAME):at * chunk]
                compressor = zlib.compressobj(9, zlib.DEFLATED, -15, zdict=history) if history else zlib.compressobj(9, zlib.DEFLATED, -15)
                packed = b'CK' + compressor.compress(data) + compressor.flush()
            elif method & 15 == 3:
                # LZX's first frame includes the stream/block headers; the
                # last includes any odd-byte word alignment padding.
                first = 0 if at == 0 else 16 + at * chunk
                last = len(encoded) if at + 1 == len(slices) else 16 + (at + 1) * chunk
                packed = encoded[first:last]
            else:
                packed = data
            sizes = struct.pack('<HH', len(packed), len(data))
            total = checksum(sizes, checksum(packed)) if checksums else 0
            blocks += struct.pack('<I', total) + sizes + b'D' * dres + packed
        folders += struct.pack('<IHH', start + len(data_blocks), len(slices), method) + b'F' * fres
        data_blocks += blocks
    size = start + len(data_blocks)
    header = struct.pack('<4sIIIII BBHHHHH', b'MSCF', 0, size, 0, file_at, 0,
                         3, 1, len(methods), len(members), 4 if optional else 0, 0, 0)
    return header + optional + folders + files + data_blocks


def cab_cases(test, binary, media_binary):
    cases = 0

    def run(data, *, member='source.dll', payload=b'Authored cabinet bytes', error=0,
            fail=0, status=-errno.ECANCELED, limit=LIMIT):
        nonlocal cases
        cases += 1
        with tempfile.TemporaryDirectory(prefix='pointprint-cab-') as tmp:
            path = Path(tmp) / 'input.cab'
            path.write_bytes(data)
            command = [str(binary), str(path), member, str(-error), str(fail), str(status), str(limit)]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'cab {cases}: {command[2:]}\n{result.stderr}')
            if not error and member != 'fuzz':
                test.assertIn('HASH:' + hashlib.sha256(payload).hexdigest(), result.stdout)
            return int(result.stdout.split('POLLS:')[-1]) if 'POLLS:' in result.stdout else 0

    payload = b'Authored cabinet bytes'
    base = cabinet([('SOURCE.DLL', payload, 0)])
    polls = run(base)
    run(base, limit=len(payload))
    run(base, limit=len(payload) - 1, error=errno.EFBIG)
    run(base, limit=LIMIT + 1, error=errno.EINVAL)
    run(base, member='absent.dll', error=errno.ENOENT)
    run(base, member='SOURCE.DLL', error=errno.ENOENT)  # caller names are canonical
    for method in (0, 1, 0x0f03, 0x1003, 0x1503):
        for reserves in ((0, 0, 0), (1, 2, 3), (65535, 255, 255)):
            run(cabinet([('SOURCE.DLL', payload, 0)], (method,), reserves=reserves))
        run(cabinet([('SOURCE.DLL', b'', 0)], (method,)), payload=b'')
        run(cabinet([('unrelated.txt', b'Prefix\0', 0), ('SOURCE.DLL', payload, 0)], (method,)))
        run(cabinet([('subdir\\SOURCE.DLL', payload, 0)], (method,)), member='subdir\\source.dll')
        rng = random.Random(203604)
        history = bytes(rng.randrange(256) for _ in range(FRAME))
        content = history * 3 + b'Authored last frame!'
        run(cabinet([('SOURCE.DLL', content, 0)], (method,)), payload=content)
        run(cabinet([('prefix.dat', history, 0), ('SOURCE.DLL', content, 0)], (method,)), payload=content)
        run(cabinet([('SOURCE.DLL', payload, 1), ('other', b'A' * 600, 0)], (0, method)))
    # MSZIP permits short frames; its dictionary is folder-wide, not file-wide.
    run(cabinet([('SOURCE.DLL', payload * 100, 0)], (1,), chunk=127), payload=payload * 100)
    run(cabinet([('SOURCE.DLL', b'\0' * (8 * 1024 * 1024), 0)], (1,)), payload=b'\0' * (8 * 1024 * 1024))
    # Use distinct names so the aggregate budget, not duplicate-name refusal,
    # is what rejects the fifth expanded folder.
    aggregate = cabinet([(f'file{i}.dat', b'\0' * (8 * 1024 * 1024), i) for i in range(4)] +
                        [('source.dll', b'X', 4)], (1,) * 5)
    run(aggregate, error=errno.EFBIG)
    run(cabinet([('SOURCE.DLL', payload, 0)], checksums=False))
    for at in range(polls):
        for status, error in ((-errno.ECANCELED, errno.ECANCELED), (-errno.EACCES, errno.EACCES), (1, errno.EPROTO)):
            run(base, fail=at + 1, status=status, error=error)
    for method in (1, 0x0f03):
        encoded = cabinet([('SOURCE.DLL', payload * 2000, 0)], (method,))
        n = run(encoded, payload=payload * 2000)
        for at in range(n):
            run(encoded, fail=at + 1, error=errno.ECANCELED)

    def changed(offset, value, fmt='I', raw=base):
        data = bytearray(raw)
        struct.pack_into('<' + fmt, data, offset, value)
        return bytes(data)

    for offset in (4, 12, 20):
        run(changed(offset, 1), error=errno.EPROTO)
    for value in (0, len(base) - 1, len(base) + 1, 0xffffffff):
        run(changed(8, value), error=errno.EPROTO)
    run(b'NOT!' + base[4:], error=errno.EPROTO)
    for offset, value, error in ((24, 2, errno.EOPNOTSUPP), (25, 2, errno.EOPNOTSUPP),
                                 (30, 8, errno.EOPNOTSUPP), (30, 1, errno.EOPNOTSUPP),
                                 (30, 2, errno.EOPNOTSUPP), (34, 1, errno.EOPNOTSUPP),
                                 (26, 0, errno.EPROTO), (28, 0, errno.EPROTO),
                                 (26, 129, errno.E2BIG), (28, 129, errno.E2BIG)):
        run(changed(offset, value, 'B' if offset < 26 else 'H'), error=error)
    for offset, value in ((16, 0), (16, len(base) + 1), (36, 0), (36, 0xffffffff),
                          (40, 0), (40, 2), (48, 0xffffffff), (44, 0x800001)):
        run(changed(offset, value, 'H' if offset == 40 else 'I'), error=errno.EFBIG if offset == 44 else errno.EPROTO)
    for kind in (2, 4, 0x0e03, 0x1603, 0x0ff3, 0x1001):
        run(changed(42, kind, 'H'), error=errno.EOPNOTSUPP)
    for folder in (1, 0xfffd, 0xfffe, 0xffff):
        run(changed(52, folder, 'H'), error=errno.EPROTO if folder == 1 else errno.EOPNOTSUPP)
    run(changed(58, 0x80, 'H'), error=errno.EOPNOTSUPP)
    for name, error in (('..\\source.dll', errno.EINVAL), ('\\source.dll', errno.EINVAL),
                         ('a/evil.dll', errno.EINVAL), ('c:evil.dll', errno.EINVAL),
                         ('a\\\\evil.dll', errno.EINVAL), ('CON', errno.EINVAL),
                         ('file~1.dll', errno.EINVAL), ('file. ', errno.EINVAL)):
        run(cabinet([(name, payload, 0)]), error=error)
    run(cabinet([('SOURCE.DLL', payload, 0), ('source.dll', payload, 0)]), error=errno.EEXIST)
    run(changed(48, 1, raw=cabinet([('prefix', b'abc', 0), ('SOURCE.DLL', payload, 0)])), error=errno.EPROTO)
    data_at = struct.unpack_from('<I', base, 36)[0]
    run(changed(data_at, 1), error=errno.EPROTO)
    run(changed(data_at + 4, 0, 'H'), error=errno.EPROTO)
    run(changed(data_at + 6, 0, 'H'), error=errno.EOPNOTSUPP)
    run(changed(data_at + 6, 32769, 'H'), error=errno.EPROTO)
    run(changed(data_at + 4, 38913, 'H'), error=errno.EPROTO)
    # Disable checksum to reach the inflater's structural checks.
    zipbase = cabinet([('SOURCE.DLL', payload, 0)], (1,), checksums=False)
    at = struct.unpack_from('<I', zipbase, 36)[0]
    run(changed(at + 8, 0, 'B', raw=zipbase), error=errno.EPROTO)
    run(changed(at + 10, 7, 'B', raw=zipbase), error=errno.EPROTO)
    run(changed(at + 6, len(payload) - 1, 'H', raw=zipbase), error=errno.EPROTO)
    run(changed(at + 6, len(payload) + 1, 'H', raw=zipbase), error=errno.EPROTO)
    for prefix in range(len(base)):
        run(base[:prefix], error=errno.EPROTO)
    run(base, member='fuzz')

    # Exercise production INF planning, CAB fallback, real two-pass staging and
    # the independently hashed on-disk manifest. Disk path and file subdir differ.
    def media(data=base, *, fault='ok', expected=0, loose=None, extra=False,
              shared=0, subdir='', disk='disk', malformed=False):
        nonlocal cases
        cases += 1
        with tempfile.TemporaryDirectory(prefix='pointprint-cab-media-') as tmp:
            tmp = Path(tmp)
            source, stage = tmp / 'source', tmp / 'stage'
            source.mkdir(); stage.mkdir()
            (source / disk / subdir).mkdir(parents=True, exist_ok=True)
            (source / disk / 'drivers.cab').write_bytes(data)
            if loose is not None:
                (source / disk / subdir / 'source.dll').write_bytes(loose)
            inf = media_inf(disk=disk, tag='drivers.cab')
            if subdir:
                inf = inf.replace(b'SOURCE.DLL=1,,0', f'SOURCE.DLL=1,{subdir},0'.encode())
            if extra:
                inf = inf.replace(b'MODEL.DRV,SOURCE.DLL,,0', b'MODEL.DRV,SOURCE.DLL,,0\nEXTRA.DAT,EXTRA.DAT,,0')
                inf = inf.replace(b'SOURCE.DLL=1,,0', b'SOURCE.DLL=1,,0\nEXTRA.DAT=1,,0')
            if shared:
                files = b''.join(f'\nEXTRA{i}.DAT,EXTRA{i}.DAT,,0'.encode() for i in range(shared))
                sources = b''.join(f'\nEXTRA{i}.DAT=1,,0'.encode() for i in range(shared))
                inf = inf.replace(b'MODEL.DRV,SOURCE.DLL,,0', b'MODEL.DRV,SOURCE.DLL,,0' + files)
                inf = inf.replace(b'SOURCE.DLL=1,,0', b'SOURCE.DLL=1,,0' + sources)
            if malformed:
                # A valid archive with a bad on-disk raw header still fails.
                (source / disk / 'drivers.cab').write_bytes(b'NOT!' + data[4:])
            path = tmp / 'printer.inf'; path.write_bytes(inf)
            command = [str(media_binary), str(path), '-', str(source), str(stage), fault, str(-expected), ROOT]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'cab media {cases} {fault}: {result.stderr}')
            if expected:
                test.assertEqual(list(stage.iterdir()), [])
                return
            output = Path(next(line[7:] for line in result.stdout.splitlines() if line.startswith('STAGED:')))
            test.assertEqual((output / 'model.drv').read_bytes(), payload if loose is None else loose)
            if extra:
                test.assertEqual((output / 'extra.dat').read_bytes(), b'Second file')
            for i in range(shared):
                test.assertEqual((output / f'extra{i}.dat').read_bytes(), b'Shared')
            if not extra and not subdir and not shared:
                binding, md = plan_hash(inf, disk=disk, tag='drivers.cab')
                test.assertIn('PLAN:' + binding.hex(), result.stdout)
                test.assertEqual((output / 'manifest.pp').read_bytes()[16:48], md)

    for method in (0, 1, 0x0f03):
        data = cabinet([('SOURCE.DLL', payload, 0)], (method,))
        media(data)
        media(data, subdir='drivers')
        media(data, disk='')
        media(data, fault='short-positive')
        for fault, error in (('cancel', errno.ECANCELED), ('logoff', errno.EACCES),
                             ('read-error', errno.EIO), ('overread', errno.EPROTO),
                             ('read-timeout', errno.ETIMEDOUT), ('generation', errno.ESTALE),
                             ('close', errno.EIO), ('cab-raw-mutate', errno.ESTALE),
                             ('cab-snapshot-mutate', errno.ESTALE), ('cab-denied', errno.EACCES)):
            media(data, fault=fault, expected=error)
        media(cabinet([('SOURCE.DLL', payload, 0), ('EXTRA.DAT', b'Second file', 0)], (method,)), extra=True)
        media(cabinet([('SOURCE.DLL', payload, 0), ('EXTRA.DAT', b'Second file', 0)], (method,)),
              extra=True, fault='cab-between', expected=errno.ESTALE)
    shared = [('prefix.dat', b'X' * (7 * 1024 * 1024), 0), ('SOURCE.DLL', payload, 0)] + [
        (f'EXTRA{i}.DAT', b'Shared', 0) for i in range(8)]
    media(cabinet(shared), shared=8)
    media(base, loose=b'Loose wins')
    media(base, malformed=True, expected=errno.EPROTO)
    media(base, loose=b'SZDDbad', expected=errno.EPROTO)  # malformed loose input never falls back
    media(cabinet([('wrong.dll', payload, 0)]), expected=errno.ENOENT)
    print(f'PASS {cases} cabinet/member/media calls and 4096 malformed cabinet mutations', flush=True)
