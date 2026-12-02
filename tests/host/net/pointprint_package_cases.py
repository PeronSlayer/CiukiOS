"""Independent metadata/manifest byte oracle, retained-file and fault cases."""
# SPDX-License-Identifier: MIT
import errno
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
from pointprint_binary_cases import pe, ne, w32


def digest_metadata(*, binding=None, driver='driver.dll'):
    def text(s):
        b = s.encode('ascii')
        return struct.pack('<I', len(b)) + b
    b = text('CiukiOS Point and Print metadata 1') + struct.pack('<II', 0, 0)
    for s in ('Authored Printer', 'Windows 4.0', r'\\server\print$\win40\0', driver,
              'model.dat', 'driver.dll', '', '', 'RAW'):
        b += text(s)
    b += struct.pack('<I', 3)
    b += b''.join(text(s) for s in ('driver.dll', 'empty.dll', 'model.dat'))
    digest = hashlib.sha256(b).digest()
    if binding is not None:
        digest = hashlib.sha256(b'CiukiOS Point and Print source binding 1' + digest + binding).digest()
    return digest


def manifest(files, *, binding=None, driver='driver.dll'):
    md = digest_metadata(binding=binding, driver=driver)
    counts = struct.pack('<II', len(files), sum(map(len, files.values())))
    items = [struct.pack('<I', len(b)) + hashlib.sha256(b).digest() for b in files.values()]
    digest = hashlib.sha256(b'CiukiOS Point and Print package 1' + md + counts + b''.join(items)).digest()
    return b'PPST\x01\0\0\0' + counts + md + digest + b''.join(
        name.encode().ljust(64, b'\0') + item for name, item in zip(files, items))


def package_cases(test, binary, output):
    count = 0
    def case(label, *, kind='pe', mode='ok', error=0, bound=False, adapter='generic', change=None, before=None):
        nonlocal count
        with test.subTest(package=label, kind=kind, mode=mode, adapter=adapter):
            driver = pe() if kind == 'pe' else ne()
            helper = pe() if kind == 'pe' else ne(identity='EMPTY')
            if kind == 'pe':
                # EMPTY has no imports. Data/exports still use the shared parser.
                w32(helper, 88 + 104, 0); w32(helper, 88 + 108, 0)
            files = {'driver.dll': driver, 'empty.dll': helper, 'model.dat': b'authored device data\0\xff'}
            if change:
                change(files)
            binding = b'\x98' * 32 if bound else None
            expected = manifest(files, binding=binding, driver='model.dat' if mode == 'empty-role' else 'driver.dll')
            with tempfile.TemporaryDirectory(prefix='package-', dir=output) as tmp:
                root = Path(tmp)
                for name, data in files.items():
                    (root / name).write_bytes(data)
                (root / 'manifest.pp').write_bytes(expected)
                if before:
                    before(root)
                subprocess.run([binary, str(root), str(root / 'manifest.pp'), mode, str(-error),
                                'bound' if bound else 'plain', adapter], check=True, timeout=30)
                if not error:
                    for i, data in enumerate(files.values()):
                        test.assertEqual((root / f'snapshot-{i}').read_bytes(), data)
            count += 1
    for kind in ('pe', 'ne'):
        for adapter in ('generic', 'stage'):
            for bound in (False, True):
                case('retained-snapshot', kind=kind, adapter=adapter, bound=bound)
            case('caller-records-and-callbacks', kind=kind, adapter=adapter, mode='caller-mutate')
        case('partial-reads', kind=kind, mode='short-positive')
        for mode in ('host-none', 'host-missing', 'host-cancel', 'host-positive'):
            case('graph-from-snapshots', kind=kind, mode=mode)
    faults = {
        'denied': errno.EACCES, 'positive-open': errno.EINVAL, 'size': errno.ESTALE,
        'open-timeout': errno.ETIMEDOUT, 'clock-back': errno.ETIMEDOUT,
        'read-error': errno.EIO, 'short-file': errno.EIO, 'overread': errno.EPROTO,
        'read-timeout': errno.ETIMEDOUT, 'budget': errno.ETIMEDOUT,
        'read-mutate': errno.ESTALE, 'append': errno.ESTALE, 'generation': errno.ESTALE,
        'inspect-size': errno.ESTALE, 'inspect-timeout': errno.ETIMEDOUT,
        'inspect-error': errno.EIO, 'positive-inspect': errno.EINVAL,
        'close-error': errno.EIO, 'positive-close': errno.EINVAL,
        'cancel': errno.ECANCELED, 'logoff': errno.EACCES, 'positive-poll': errno.EINVAL,
        'count': errno.EINVAL, 'total': errno.EINVAL, 'metadata': errno.ESTALE,
        'digest': errno.ESTALE, 'file-digest': errno.ESTALE, 'oversize': errno.EFBIG,
        'names': errno.ESTALE, 'unterminated': errno.EINVAL, 'path': errno.EINVAL,
        'empty-role': errno.ENOEXEC, 'start-overflow': errno.ETIMEDOUT,
    }
    for mode, error in faults.items():
        case('failure-cleanup', mode=mode, error=error)
    for mode, error in {'stage-unsealed': errno.EINVAL, 'stage-unowned': errno.EINVAL,
                        'stage-active': errno.EINVAL, 'stage-name': errno.ESTALE,
                        'stage-count': errno.EINVAL, 'stage-fifo': errno.EOPNOTSUPP,
                        'stage-link': errno.ELOOP}.items():
        case('stage-state', adapter='stage', mode=mode, error=error)
    case('disk-manifest-grants-no-trust', adapter='stage', mode='disk-manifest')
    for adapter in ('generic', 'stage'):
        case('wrong-source-plan', adapter=adapter, bound=True, mode='wrong-binding', error=errno.ESTALE)
        case('missing-source-plan', adapter=adapter, bound=True, mode='no-binding', error=errno.ESTALE)
        case('missing-file', adapter=adapter, before=lambda p: (p / 'model.dat').unlink(), error=errno.ENOENT)
        case('changed-data', adapter=adapter, before=lambda p: (p / 'model.dat').write_bytes(b'corrupt'), error=errno.ESTALE)
        case('same-size-mutation', adapter=adapter,
             before=lambda p: (p / 'model.dat').write_bytes(b'X' * len((p / 'model.dat').read_bytes())), error=errno.ESTALE)
        case('binary-required', adapter=adapter, change=lambda f: f.update({'driver.dll': b'no image'}), error=errno.ENOEXEC)
        case('invalid-mz-data', adapter=adapter, change=lambda f: f.update({'model.dat': b'MZ' + bytes(80)}), error=errno.ENOEXEC)
    # Both mapped views would fit independently, but exceed the aggregate cap.
    def huge(f):
        for name in ('driver.dll', 'empty.dll'):
            w32(f[name], 88 + 56, 20 * 1024 * 1024)
    case('aggregate-view-bound', change=huge, error=errno.EFBIG)
    print(f'PASS {count} package cases: independent manifests, retained bytes, staged IO, graph and cleanup', flush=True)
