"""Independent portable-record oracle, filesystem faults and process crashes."""
# SPDX-License-Identifier: MIT
import errno
import hashlib
from pathlib import Path
import random
import re
import struct
import subprocess
import tempfile
from pointprint_package_cases import manifest
from pointprint_binary_cases import pe, ne, w32


def store_record(files, *, binding=None):
    """Separate encoder, not a production-generated expected record."""
    def text(s):
        b = s.encode('ascii')
        return struct.pack('<I', len(b)) + b
    m = manifest(files, binding=binding)
    b = b'PPPK\x01\0\0\0' + struct.pack('<II', 0, 0)
    for s in ('Authored Printer', 'Windows 4.0', r'\\server\print$\win40\0', 'driver.dll',
              'model.dat', 'driver.dll', '', '', 'RAW'):
        b += text(s)
    b += struct.pack('<I', len(files)) + b''.join(map(text, files))
    b += struct.pack('<I', int(binding is not None)) + (binding or bytes(32))
    b += m[8:80]
    b += b''.join(m[144 + i*100:180 + i*100] for i in range(len(files)))
    return b + hashlib.sha256(b).digest()


def store_cases(test, binary, output):
    cases = 0
    def invoke(source, root, operation='put', fault='ok', error=0, bound=False, crash=False):
        nonlocal cases
        run = subprocess.run([binary, str(source), str(root), operation, fault, str(error),
                              'bound' if bound else 'plain'], capture_output=True, text=True, timeout=30)
        test.assertEqual(run.returncode, 77 if crash else 0, run.stdout + run.stderr)
        cases += 1
        if crash:
            return None
        match = re.search(r'RESULT (-?\d+) (.*)', run.stdout)
        test.assertIsNotNone(match, run.stdout)
        return int(match[1]), dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', match[2]))

    def setup(top, kind='pe', bound=False):
        source = top / 'source'; source.mkdir()
        root = top / 'store'; root.mkdir()
        helper = pe() if kind == 'pe' else ne(identity='EMPTY')
        if kind == 'pe':
            w32(helper, 88+104, 0); w32(helper, 88+108, 0)
        files = {'driver.dll': pe() if kind == 'pe' else ne(), 'empty.dll': helper,
                 'model.dat': b'authored device data\0\xff'}
        binding = b'\x98'*32 if bound else None
        for name, data in files.items():
            (source / name).write_bytes(data)
        m = manifest(files, binding=binding)
        (source / 'manifest.pp').write_bytes(m)
        dest = root / ('p-' + m[48:80].hex())
        return source, root, dest, files

    def verify(dest, files, bound=False):
        test.assertEqual(set(p.name for p in dest.iterdir()), {'intent.pp', 'files'})
        test.assertEqual((dest / 'intent.pp').read_bytes(), store_record(files, binding=b'\x98'*32 if bound else None))
        test.assertEqual(set(p.name for p in (dest / 'files').iterdir()), set(files))
        for name, data in files.items():
            test.assertEqual((dest / 'files' / name).read_bytes(), data)

    baseline = None
    for kind in ('pe', 'ne'):
        for bound in (False, True):
            with tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
                source, root, dest, files = setup(Path(tmp), kind, bound)
                e, counts = invoke(source, root, bound=bound)
                test.assertEqual(counts['state'], 2)
                if kind == 'pe' and not bound:
                    baseline = counts
                verify(dest, files, bound)
                _, reused = invoke(source, root, bound=bound)
                test.assertEqual(reused['reused'], 1)
                test.assertEqual(reused['writes'], 0)
                invoke(source, root, 'get', bound=bound)
                invoke(source, root, 'recover', bound=bound)
                verify(dest, files, bound)
                test.assertEqual(list(root.iterdir()), [dest])
    assert baseline
    for fault in ('short-write', 'eintr'):
        with tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
            source, root, dest, files = setup(Path(tmp))
            invoke(source, root, fault=fault); verify(dest, files)
    failures = [('rename', errno.EIO), ('zero-write', errno.EIO)]
    failures += [(f'write-{n}', errno.ENOSPC) for n in range(1, baseline['writes']+1)]
    failures += [(f'sync-{n}', errno.EIO) for n in range(1, baseline['syncs']+1)]
    failures += [(f'close-{n}', errno.EIO) for n in range(1, baseline['closes']+1)]
    # Every pre-fence lifetime check is independently revoked. Accepted cancel
    # before rename cannot publish. No poll is made after the storage fence.
    failures += [(f'{kind}-{n}', error) for kind, error in (
        ('cancel', errno.ECANCELED), ('logoff', errno.EACCES), ('positive', errno.EINVAL),
        ('back', errno.ETIMEDOUT))
        for n in range(1, baseline['polls']+1)]
    for fault, error in failures:
        with test.subTest(store_fault=fault), tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
            source, root, dest, files = setup(Path(tmp))
            e, counts = invoke(source, root, fault=fault, error=-error)
            if counts['state']:
                test.assertEqual(counts['state'], 1)
                test.assertTrue(fault.startswith(('sync-', 'close-')))
                verify(dest, files)
            else:
                test.assertFalse(dest.exists())
            invoke(source, root, 'recover')
            test.assertEqual(list(root.iterdir()), [dest] if dest.exists() else [])
    # Faults at each process-visible persistence/lifetime boundary. This is
    # process-death evidence, not a claim of power-loss atomicity on hardware.
    crashes = ['crash-before-rename', 'crash-after-rename']
    crashes += [f'{kind}-{n}' for kind, count in (
        ('crash-write', baseline['writes']), ('crash-sync', baseline['syncs']),
        ('crash-after-sync', baseline['syncs']), ('crash-poll', baseline['polls']))
        for n in range(1, count+1)]
    for fault in crashes:
        with test.subTest(store_crash=fault), tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
            source, root, dest, files = setup(Path(tmp))
            invoke(source, root, fault=fault, crash=True)
            attempts = [p for p in root.iterdir() if p.name.startswith('t-')]
            corrupt = False
            for attempt in attempts:
                intent = attempt / 'intent.pp'
                if intent.exists() and intent.read_bytes() != store_record(files):
                    corrupt = True
            before = {str(p.relative_to(root)): p.read_bytes() for p in root.rglob('*') if p.is_file()}
            invoke(source, root, 'recover', error=9999 if corrupt else 0)
            if corrupt:
                test.assertEqual(before, {str(p.relative_to(root)): p.read_bytes() for p in root.rglob('*') if p.is_file()})
            else:
                test.assertEqual(list(root.iterdir()), [dest] if dest.exists() else [])
                invoke(source, root, 'recover')
            if dest.exists():
                verify(dest, files); invoke(source, root, 'get')
    # Existing package corruption is refused without overwrite/repair. Authored
    # extra files, missing files, symlinks, hardlinks, FIFOs and record mutants.
    corruptions = ('record', 'record-version', 'record-trailing', 'record-text', 'file', 'size',
                   'extra', 'missing', 'fifo', 'link', 'hardlink', 'directory', 'payload-link')
    for change in corruptions:
        with test.subTest(store_corrupt=change), tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
            source, root, dest, files = setup(Path(tmp)); invoke(source, root)
            record = dest / 'intent.pp'; data = dest / 'files' / 'model.dat'
            if change.startswith('record'):
                b = bytearray(record.read_bytes())
                if change == 'record': b[-1] ^= 1
                else:
                    b = b[:-32]
                    if change == 'record-version': b[4] = 2
                    elif change == 'record-trailing': b += b'x'
                    elif change == 'record-text': struct.pack_into('<I', b, 16, 0xffffffff)
                    b += hashlib.sha256(b).digest()
                record.write_bytes(b)
            elif change == 'file': data.write_bytes(b'X' * len(data.read_bytes()))
            elif change == 'size': data.write_bytes(b'x')
            elif change == 'extra': (dest / 'files' / 'foreign.dat').write_bytes(b'keep me')
            elif change == 'missing': data.unlink()
            elif change in ('fifo', 'link', 'directory', 'hardlink'):
                data.unlink()
                if change == 'fifo':
                    import os
                    os.mkfifo(data)
                elif change == 'link': data.symlink_to(source / 'model.dat')
                elif change == 'hardlink': data.hardlink_to(source / 'model.dat')
                else: data.mkdir()
            elif change == 'payload-link':
                for p in (dest / 'files').iterdir(): p.unlink()
                (dest / 'files').rmdir(); (dest / 'files').symlink_to(source, target_is_directory=True)
            before = record.read_bytes()
            invoke(source, root, 'get', error=9999)
            invoke(source, root, error=9999)
            test.assertEqual(record.read_bytes(), before)
            invoke(source, root, 'recover')  # published generations never deleted
            test.assertTrue(dest.is_dir())
    # A nonce collision or arbitrary object at the content address is never
    # overwritten or mistaken for a successful existing generation.
    for change in ('attempt', 'empty-dest', 'file-dest', 'link-dest', 'wrong-binding', 'root-link'):
        with test.subTest(store_collision=change), tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
            source, root, dest, files = setup(Path(tmp)); operation = 'put'
            if change == 'attempt': (root / ('t-98' + '00'*15)).mkdir()
            elif change == 'empty-dest': dest.mkdir()
            elif change == 'file-dest': dest.write_bytes(b'preserve')
            elif change == 'link-dest': dest.symlink_to(source, target_is_directory=True)
            elif change == 'wrong-binding': operation = 'wrong-binding'
            elif change == 'root-link':
                link = Path(tmp) / 'link'; link.symlink_to(root, target_is_directory=True); root = link
            invoke(source, root, operation, error=9999)
            if change == 'file-dest': test.assertEqual(dest.read_bytes(), b'preserve')
            if change == 'empty-dest': test.assertEqual(list(dest.iterdir()), [])
    # Recovery namespace validation precedes every deletion. A valid intent is
    # insufficient to authorize deletion of unrelated entries or file types.
    for change in ('extra', 'link', 'fifo', 'bad-intent', 'no-intent', 'root-extra', 'many'):
        with test.subTest(store_recovery=change), tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
            source, root, dest, files = setup(Path(tmp))
            attempt = root / ('t-98' + '00'*15); attempt.mkdir()
            (attempt / 'intent.pp').write_bytes(store_record(files))
            payload = attempt / 'files'; payload.mkdir(); (payload / 'model.dat').write_bytes(b'partial')
            if change == 'extra': (payload / 'foreign').write_bytes(b'preserve')
            elif change == 'link': (payload / 'driver.dll').symlink_to(source / 'driver.dll')
            elif change == 'fifo':
                import os
                os.mkfifo(payload / 'driver.dll')
            elif change == 'bad-intent': (attempt / 'intent.pp').write_bytes(b'partial')
            elif change == 'no-intent': (attempt / 'intent.pp').unlink()
            elif change == 'root-extra': (attempt / 'foreign').write_bytes(b'preserve')
            else:
                for n in range(129): (root / ('t-' + n.to_bytes(16, 'big').hex())).mkdir()
            invoke(source, root, 'recover', error=9999)
            test.assertEqual((payload / 'model.dat').read_bytes(), b'partial')
    # Checked record decoder: checksummed malicious fields plus random bit
    # corruptions exercise size/count/string and binding bounds through get.
    rng = random.Random(0x98)
    with tempfile.TemporaryDirectory(prefix='store-', dir=output) as tmp:
        source, root, dest, files = setup(Path(tmp)); invoke(source, root)
        wire = store_record(files); record = dest / 'intent.pp'
        for n in range(96):
            b = bytearray(wire[:-32]); at = rng.randrange(len(b)); b[at] ^= 1 << rng.randrange(8)
            # Half retain a valid outer checksum; metadata/manifest must still
            # reject changes. A checksummed mutation can remain semantically
            # valid only in unused fields; every wire field here is bound.
            b += hashlib.sha256(b).digest() if n % 2 else wire[-32:]
            record.write_bytes(b)
            invoke(source, root, 'get', error=9999)
        record.write_bytes(wire); invoke(source, root, 'get')
    print(f'PASS persistent package store: {cases} calls, portable PE/NE record oracle, all write/flush/close/cancel/logoff boundaries, process-crash recovery and corruption refusal', flush=True)
