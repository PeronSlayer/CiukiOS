"""Independent authored media/SZDD vectors and on-disk manifest oracle.

No vendor payloads; installed-driver/DDI/trust qualification is separate.
"""
# SPDX-License-Identifier: MIT
import errno
import hashlib
from pathlib import Path
import random
import struct
import zlib
import subprocess
import tempfile

MAGIC = b'SZDD\x88\xf0\x27\x33'
ROOT = r'\\peer\PRINTER$'


def szdd(tokens, size, last=b'l'):
    """Encode explicit tokens, never discover matches or call the C decoder."""
    result = bytearray(MAGIC + b'A' + last + struct.pack('<I', size))
    for start in range(0, len(tokens), 8):
        group = tokens[start:start + 8]
        result.append(sum(1 << i for i, value in enumerate(group) if isinstance(value, int)))
        for value in group:
            if isinstance(value, int):
                result.append(value)
            else:
                index, length = value
                result.extend((index & 255, ((index >> 4) & 0xf0) | (length - 3)))
    return bytes(result)


KWAJ_MAGIC = b'KWAJ\x88\xf0\x27\xd1'


def qbasic_lzss(tokens, start=4096 - 18):
    """KWAJ method 2: the QBasic SZDD token stream (ring starts at 4096-18).

    tokens are literal byte values or (ring index, length); the ring itself is
    never simulated here, tests only reference positions they can name."""
    result = bytearray()
    for first in range(0, len(tokens), 8):
        group = tokens[first:first + 8]
        result.append(sum(1 << i for i, value in enumerate(group) if isinstance(value, int)))
        for value in group:
            if isinstance(value, int):
                result.append(value)
            else:
                index, length = value
                result.extend((index & 255, ((index >> 4) & 0xf0) | (length - 3)))
    return bytes(result)


def kwaj(method, body, length=None, *, flags=1, offset=None, extra=b''):
    """Independent KWAJ container: header, optional length, optional headers."""
    optional = struct.pack('<I', len(body) if length is None else length) if flags & 1 else b''
    optional += extra
    offset = 14 + len(optional) if offset is None else offset
    return KWAJ_MAGIC + struct.pack('<HHH', method, offset, flags) + optional + body


def kwaj_mszip(data, chunk=32768, *, terminate=True):
    blocks = b''
    for first in range(0, len(data), chunk):
        compressor = zlib.compressobj(9, zlib.DEFLATED, -15)
        packed = b'CK' + compressor.compress(data[first:first + chunk]) + compressor.flush()
        blocks += struct.pack('<H', len(packed)) + packed
    return blocks + (b'\0\0' if terminate else b'')


def media_inf(declared=0, disk='disk', tag=''):
    return f'''[Version]
Signature="$Chicago$"
Class=Printer
[Manufacturer]
Authored=Models
[Models]
"Authored Printer"=Install
[Install]
DriverFile=MODEL.DRV
DataFile=MODEL.DRV
ConfigFile=MODEL.DRV
CopyFiles=Files
[Files]
MODEL.DRV,SOURCE.DLL,,0
[DestinationDirs]
DefaultDestDir=11
[SourceDisksFiles]
SOURCE.DLL=1,,{declared}
[SourceDisksNames]
1="Authored disk",{tag},,{disk}
'''.encode('ascii')


def word(n):
    return struct.pack('<I', n)


def text(s):
    b = s.encode('ascii')
    return word(len(b)) + b


def registry_hash(records=()):
    value = b'CiukiOS Point and Print registry plan 1' + word(len(records))
    for key, name, kind, flags, data in records:
        value += text(key) + text(name) + word(kind) + word(flags) + word(len(data)) + data
    return hashlib.sha256(value).digest()


def plan_hash(inf, declared=0, disk='disk', tag='', root=ROOT, layout=None, records=(), peer=1, disks=None):
    metadata = (text('CiukiOS Point and Print metadata 1') + word(peer) + word(0)
                + b''.join(map(text, ('Authored Printer', 'Windows 4.0', root,
                                      'model.drv', 'model.drv', 'model.drv', '', '', 'RAW')))
                + word(1) + text('model.drv'))
    md = hashlib.sha256(metadata).digest()
    cabinet = (disk + '\\' if disk else '') + tag if tag.endswith('.cab') else ''
    domain = (b'CiukiOS Point and Print media plan 4' if disks else
              b'CiukiOS Point and Print media plan 3' if cabinet else b'CiukiOS Point and Print media plan 2')
    media_digest = b''
    if disks:
        roots = b'CiukiOS Point and Print local media roots 1' + word(len(disks))
        for disk_id, flags, path in sorted(disks):
            roots += word(disk_id) + word(flags) + text(str(path))
        media_digest = hashlib.sha256(roots).digest()
    plan = (domain + md + media_digest + text('Install') + text('')
            + hashlib.sha256(inf).digest() + (hashlib.sha256(layout).digest() if layout else bytes(32))
            + registry_hash(records) + word(1)
            + text('model.drv') + text('source.dll') + text(disk) + word(1) + word(0)
            + word(declared) + text('Authored disk') + text(tag))
    if cabinet:
        plan += text(cabinet)
    if disks:
        plan += text(disk)
    binding = hashlib.sha256(plan).digest()
    sealed = hashlib.sha256(b'CiukiOS Point and Print source binding 1' + md + binding).digest()
    return binding, sealed


def media_cases(test, binary):
    count = 0

    def run(data=b'Authored driver bytes', *, compressed=False, expected=0, fault='ok',
            content=None, declared=0, disk='disk', tag='', root=ROOT, missing=False, layout=False,
            registry=False):
        nonlocal count
        count += 1
        with tempfile.TemporaryDirectory(prefix='pointprint-media-') as tmp:
            tmp = Path(tmp)
            source = tmp / 'source'
            source.mkdir()
            if disk:
                (source / disk.replace('\\', '/')).mkdir(parents=True)
            inf = media_inf(declared, disk, tag)
            records = ()
            if registry:
                inf = inf.replace(b'CopyFiles=Files', b'CopyFiles=Files\nAddReg=Settings')
                inf = inf.replace(b'[SourceDisksFiles]',
                                  b'[Settings]\nHKR,Options,Duplex,0x10003,1\n'
                                  b'HKR,Options,Label,,"Authored, duplex"\n[SourceDisksFiles]')
                records = (('options', 'duplex', 4, 0x10003, word(1)),
                           ('options', 'label', 1, 0, b'Authored, duplex\0'))
            layout_bytes = None
            layout_path = '-'
            if layout:
                selected, media = inf.split(b'[SourceDisksFiles]', 1)
                inf = selected.replace(b'Class=Printer', b'Class=Printer\nLayoutFile=layout.inf')
                layout_bytes = b'[SourceDisksFiles]' + media
                layout_path = tmp / 'layout.inf'
                layout_path.write_bytes(layout_bytes)
            path = tmp / 'printer.inf'
            path.write_bytes(inf)
            if not missing:
                filename = 'source.dl_' if compressed else 'source.dll'
                (source / disk.replace('\\', '/') / filename).write_bytes(data)
            stage = tmp / 'stage'
            stage.mkdir()
            command = [str(binary), str(path), str(layout_path), str(source), str(stage), fault, str(-expected), root]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'media {count} {fault}: {result.stderr}')
            if fault == 'fuzz':
                test.assertIn('PASS 4096 deterministic malformed SZDD streams', result.stdout)
                test.assertEqual(list(stage.iterdir()), [])
                return
            if expected:
                test.assertEqual(list(stage.iterdir()), [])
                return
            path = Path(next(line[7:] for line in result.stdout.splitlines() if line.startswith('STAGED:')))
            test.assertEqual({p.name for p in path.iterdir()}, {'model.drv', 'manifest.pp'})
            payload = data if content is None else content
            test.assertEqual((path / 'model.drv').read_bytes(), payload)
            manifest = (path / 'manifest.pp').read_bytes()
            test.assertEqual(manifest[:8], b'PPST\1\0\0\0')
            test.assertEqual(struct.unpack_from('<II', manifest, 8), (1, len(payload)))
            binding, md = plan_hash(inf, declared, disk, tag, root, layout_bytes, records)
            test.assertIn('PLAN:' + binding.hex(), result.stdout)
            test.assertEqual(manifest[16:48], md)
            test.assertEqual(manifest[80:144].split(b'\0', 1)[0], b'model.drv')
            test.assertEqual(struct.unpack_from('<I', manifest, 144)[0], len(payload))
            digest = hashlib.sha256(payload).digest()
            test.assertEqual(manifest[148:180], digest)
            package = b'CiukiOS Point and Print package 1' + md + word(1) + word(len(payload)) + word(len(payload)) + digest
            test.assertEqual(manifest[48:80], hashlib.sha256(package).digest())

    run()
    run(b'')
    run(layout=True)
    run(registry=True)
    run(registry=True, layout=True)
    run(registry=True, compressed=True, data=szdd(list(b'Authored'), 8), content=b'Authored')
    for fault, error in {'registry-stale': errno.ESTALE, 'registry-initial-stale': errno.ESTALE,
                         'registry-invalid': errno.EINVAL, 'registry-count': errno.EINVAL,
                         'registry-duplicate': errno.EEXIST, 'registry-flags': errno.EINVAL,
                         'registry-bytes': errno.E2BIG, 'registry-type': errno.EOPNOTSUPP,
                         'registry-name': errno.EINVAL, 'registry-key': errno.EINVAL,
                         'registry-flags-stale': errno.ESTALE, 'registry-uppercase': errno.EINVAL,
                         'registry-string-size': errno.EINVAL, 'registry-string-end': errno.EINVAL,
                         'registry-string-nul': errno.EINVAL, 'registry-string-high': errno.EILSEQ,
                         'registry-string-control': errno.EILSEQ, 'registry-key-data': errno.EINVAL,
                         'registry-key-root': errno.EINVAL, 'registry-total': errno.E2BIG}.items():
        run(registry=True, fault=fault, expected=error)
    run(registry=True, fault='registry-unused')
    run(layout=True, fault='layout-stale', expected=errno.ESTALE)
    # The disk table is part of the bound plan: a forged, extended or unsorted table is refused.
    run(fault='table-forged', expected=errno.EINVAL)
    run(fault='table-unsorted', expected=errno.EINVAL)
    run(fault='table-extra', expected=errno.ESTALE)
    run(declared=21)
    run(disk='disk\\drivers')
    run(disk='')
    run(root=r'\\nt\print$\win40\0')
    run(fault='caller-mutate')
    run(fault='select-mutate')
    for fault, error in {'select-denied': errno.EACCES, 'select-positive': errno.EPROTO,
                         'select-timeout': errno.ETIMEDOUT, 'disk-path-unterminated': errno.EINVAL,
                         'disk-path-traversal': errno.EINVAL, 'disk-path-parent': errno.EINVAL,
                         'zero-disk': errno.EINVAL, 'disk-conflict': errno.EINVAL}.items():
        run(fault=fault, expected=error)
    run(b'SZDDx', expected=errno.EPROTO)
    run(b'MSCFcontainer', expected=errno.EOPNOTSUPP)
    run(b'KWAJcontainer', expected=errno.EPROTO)  # too short for a KWAJ header
    for fault, error in {'denied': errno.EACCES, 'read-error': errno.EIO, 'overread': errno.EPROTO,
                         'short-file': errno.EIO, 'oversize': errno.EFBIG, 'open-timeout': errno.ETIMEDOUT,
                         'read-timeout': errno.ETIMEDOUT, 'clock-back': errno.ETIMEDOUT,
                         'cancel': errno.ECANCELED, 'logoff': errno.EACCES,
                         'cancel-sealed': errno.ECANCELED, 'initial-stale': errno.ESTALE,
                         'stale': errno.ESTALE, 'layout-stale': errno.ESTALE, 'snapshot': errno.EACCES,
                         'generation': errno.ESTALE, 'size-change': errno.ESTALE, 'inspect': errno.EIO,
                         'close': errno.EIO, 'collision': errno.EEXIST, 'bad-subdir': errno.EINVAL,
                         'alias': errno.EINVAL, 'bad-flags': errno.EOPNOTSUPP, 'bad-count': errno.EINVAL,
                         'unterminated': errno.EINVAL, 'duplicate': errno.EEXIST}.items():
        run(fault=fault, expected=error)
    run(expected=errno.ENOENT, missing=True)
    run(expected=errno.ENOENT, missing=True, tag='drivers.cab')
    run(tag='drivers.cab')  # extracted files take precedence over cabinet lookup
    run(declared=22, expected=errno.EPROTO)
    run(root=r'\\peer\other', expected=errno.EINVAL)
    payload = b'AUTHORED SZDD bytes\0\xff\n'
    encoded = szdd(list(payload), len(payload))
    for compressed in (False, True):
        run(encoded, compressed=compressed, content=payload)
        run(encoded, compressed=compressed, content=payload, fault='short-positive')
        run(szdd([], 0), compressed=compressed, content=b'')
        run(szdd([(0, 18)], 18), compressed=compressed, content=b' ' * 18)
    run(encoded, compressed=True, fault='raw-mutate', expected=errno.ESTALE)
    run(b'not compressed', compressed=True, expected=errno.EPROTO)
    run(szdd(list(payload), len(payload), b'x'), compressed=True, expected=errno.EPROTO)
    run(encoded + b'garbage', compressed=True, expected=errno.EPROTO)
    run(encoded[:8] + b'B' + encoded[9:], compressed=True, expected=errno.EOPNOTSUPP)
    run(encoded[:6] + b'X' + encoded[7:], compressed=True, expected=errno.EPROTO)
    run(szdd([(0, 18)], 3), compressed=True, expected=errno.EPROTO)
    run(szdd([], 1), compressed=True, expected=errno.EPROTO)
    run(szdd([], 8 * 1024 * 1024 + 1), compressed=True, expected=errno.EFBIG)
    for length in range(len(encoded)):
        run(encoded[:length], compressed=True, expected=errno.EPROTO)
    # Overlapping matches, initial spaces, dictionary wrap, flag group boundary
    # and read-buffer boundaries have expectations independent of the decoder.
    tokens = [ord('A')]
    size = 1
    while size + 18 <= 90000:
        tokens.append(((0xff0 + size - 1) & 4095, 18))
        size += 18
    tokens += [ord('A')] * (90000 - size)
    run(szdd(tokens, 90000), compressed=True, content=b'A' * 90000)
    randomizer = random.Random(0x98)
    for size in (1, 7, 8, 9, 17, 4095, 4096, 32767, 32768, 32769, 65537):
        payload = randomizer.randbytes(size)
        run(szdd(list(payload), size), compressed=True, content=payload)
    # KWAJ (COMPRESS.EXE /EXPAND.EXE family, libmspack szdd_kwaj_format.html): methods
    # 0-2 and 4 are built here independently; method 3 (LZ+Huffman) has no
    # encoder in this oracle and is covered by the pinned upstream decoder only.
    text = b'KWAJ driver payload \x00\xff\n' * 3
    for compressed in (False, True):
        run(kwaj(0, text), compressed=compressed, content=text)
        run(kwaj(0, b'', 0), compressed=compressed, content=b'')
        run(kwaj(1, bytes(b ^ 0xff for b in text)), compressed=compressed, content=text)
        run(kwaj(2, qbasic_lzss(list(b'ABCDEFG') + [(4096 - 18, 3)]), 10), compressed=compressed, content=b'ABCDEFGABC')
        run(kwaj(4, kwaj_mszip(text), len(text)), compressed=compressed, content=text)
        run(kwaj(1, bytes(b ^ 0xff for b in text), flags=1 | 8 | 16,
                 extra=b'DRIVER\0' + b'DLL\0', offset=14 + 4 + 7 + 4), compressed=compressed, content=text)
    big = random.Random(0x4b57).randbytes(70000)
    run(kwaj(4, kwaj_mszip(big), len(big)), compressed=True, content=big)
    kw = kwaj(4, kwaj_mszip(text), len(text))
    for broken, error in (
        (kwaj(0, text, flags=0), errno.EPROTO),                                       # no declared length
        (kwaj(0, text, len(text) + 1), errno.EPROTO),                                 # length lies
        (kwaj(0, text, len(text) - 1), errno.EPROTO),
        (kwaj(5, text), errno.EOPNOTSUPP),                                            # unknown method
        (kwaj(4, kwaj_mszip(text, terminate=False), len(text)), errno.EPROTO),                    # no zero block
        (kwaj(4, kwaj_mszip(text)[:-3], len(text)), errno.EPROTO),
        (kwaj(2, qbasic_lzss(list(b'ABC')), 4), errno.EPROTO),                         # stream ends early
        (kwaj(2, qbasic_lzss(list(b'ABC') + [(0, 3)]), 3), errno.EPROTO),              # decodes past length
        (kwaj(0, text, 8 * 1024 * 1024 + 1), errno.EFBIG),
        (kwaj(0, text, offset=3), errno.EPROTO),                                       # offset inside the header
        (kwaj(0, text, offset=60000), errno.EPROTO),
        (kwaj(0, text, flags=1 | 0x40), errno.EPROTO),                                 # unknown flag bits
        (b'KWAJ' + kw[4:8] + kw[8:14], errno.EPROTO),
        (KWAJ_MAGIC[:7] + b'\xd2' + kw[8:], errno.EPROTO),                              # wrong magic
        (kw + b'x', errno.EPROTO),                                                    # data after the zero block
    ):
        run(broken, compressed=True, expected=error)
    for length in range(len(kw)):
        run(kw[:length], compressed=True, expected=errno.EPROTO)
    run(kw[:12] + b'\x03\x00' + kw[14:], compressed=True, expected=errno.EPROTO)  # flags without their fields
    run(kw, fault='raw-mutate', compressed=True, expected=errno.ESTALE)
    run(kw, compressed=True, fault='cancel', expected=errno.ECANCELED)
    run(kw, compressed=True, fault='read-timeout', expected=errno.ETIMEDOUT)
    run(compressed=True, missing=True, fault='fuzz')
    print(f'PASS {count} source-media/SZDD/failure cases and independent manifest hashes', flush=True)
