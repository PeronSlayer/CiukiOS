"""Explicit mounted disk sets, independent byte/provenance oracle. No vendor code."""
# SPDX-License-Identifier: MIT
import errno
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile
from pointprint_binary_cases import ne
from pointprint_cab_cases import cabinet
from pointprint_cabset_cases import split_set
from pointprint_media_cases import media_inf, registry_hash, text, word


def binding(inf, root, disks, files, extras=()):
    """Serialize independently from C, including disk vs file directories.

    extras are (id, description, tag, disk_path) cabinet disks that no file
    references: they switch the digest to plan 5 and add the disk table."""
    md = (text('CiukiOS Point and Print metadata 1') + word(4) + word(0)
          + b''.join(map(text, ('Authored Printer', 'Windows 4.0', str(root),
                                'model.drv', 'model.drv', 'model.drv', '', '', 'RAW')))
          + word(len(files)) + b''.join(text(f[0]) for f in files))
    md = hashlib.sha256(md).digest()
    roots = b'CiukiOS Point and Print local media roots 1' + word(len(disks))
    for disk, flags, path in sorted(disks):
        roots += word(disk) + word(flags) + text(str(path))
    domain = b'CiukiOS Point and Print media plan 5' if extras else b'CiukiOS Point and Print media plan 4'
    value = (domain + md + hashlib.sha256(roots).digest()
             + text('Install') + text('') + hashlib.sha256(inf).digest() + bytes(32)
             + registry_hash() + word(len(files)))
    cabinets = any(f[5].endswith('.cab') for f in files)
    table = {}
    for dest, source, disk_path, subdir, disk, tag, description in files:
        subdir = disk_path + ('\\' if disk_path and subdir else '') + subdir
        cab = (disk_path + ('\\' if disk_path else '') + tag) if tag.endswith('.cab') else ''
        value += (text(dest) + text(source) + text(subdir) + word(disk) + word(0) + word(0)
                  + text(description) + text(tag))
        if cabinets or extras:
            value += text(cab)
        value += text(disk_path)
        table[disk] = (description, tag, disk_path, cab)
    for disk, description, tag, disk_path in extras:
        table[disk] = (description, tag, disk_path, (disk_path + ('\\' if disk_path else '') + tag))
    if extras:
        value += word(len(table))
        for disk in sorted(table):
            value += word(disk) + b''.join(text(x) for x in table[disk])
    return hashlib.sha256(b'CiukiOS Point and Print source binding 1' + md + hashlib.sha256(value).digest()).hexdigest()


def disk_cases(test, binary, out):
    payload = bytes(ne())
    count = 0

    def run(*, maps=((1, 1, 'one'),), tag='disk.tag', disk='files', subdir='',
            tag_at='root', fault='ok', error=0, configure=None, extra=False,
            use_cab=False, oracle=True, browse=False, need=None):
        nonlocal count
        count += 1
        with tempfile.TemporaryDirectory(prefix='disk-set-', dir=out) as tmp:
            root = Path(tmp); infroot = root / 'inf'; infroot.mkdir()
            stage = root / 'stage'; stage.mkdir()
            for name in ('one', 'two'):
                source = root / name
                directory = source / disk.replace('\\', '/') / subdir.replace('\\', '/')
                directory.mkdir(parents=True, exist_ok=True)
                (directory / 'SOURCE.DLL').write_bytes(payload if name == 'one' else b'Second disk bytes')
                if tag_at == 'root': tagdir = source
                elif tag_at == 'disk': tagdir = source / disk.replace('\\', '/')
                else: tagdir = directory
                if tag and tag_at != 'missing':
                    (tagdir / tag).write_bytes(b'Authored disk tag')
                if use_cab:
                    (directory / 'SOURCE.DLL').unlink()
                    (source / disk.replace('\\', '/') / tag).write_bytes(cabinet([
                        ('SOURCE.DLL', payload if name == 'one' else b'Second disk bytes', 0)]))
            data = media_inf(disk=disk, tag=tag)
            data = data.replace(b'SOURCE.DLL=1,,0', f'SOURCE.DLL=1,{subdir},0'.encode())
            files = [('model.drv', 'source.dll', disk, subdir, 1, tag, 'Authored disk')]
            if extra:
                data = data.replace(b'MODEL.DRV,SOURCE.DLL,,0', b'MODEL.DRV,SOURCE.DLL,,0\nEXTRA.DAT,SOURCE.DLL,,0')
                # SourceDisksFiles maps a source basename to one disk. Use a
                # different basename on disk two, with the same cabinet name.
                data = data.replace(b'EXTRA.DAT,SOURCE.DLL,,0', b'EXTRA.DAT,SECOND.DLL,,0')
                data = data.replace(b'[SourceDisksNames]', f'SECOND.DLL=2,{subdir},0\n[SourceDisksNames]'.encode())
                data += f'2="Second disk",{tag},,{disk}\n'.encode()
                directory = root / 'two' / disk.replace('\\', '/') / subdir.replace('\\', '/')
                if use_cab:
                    (root / 'two' / disk.replace('\\', '/') / tag).write_bytes(cabinet([
                        ('SECOND.DLL', b'Second disk bytes', 0)]))
                else:
                    (directory / 'SOURCE.DLL').rename(directory / 'SECOND.DLL')
                files.append(('extra.dat', 'second.dll', disk, subdir, 2, tag, 'Second disk'))
            inf = infroot / 'Printer.INF'; inf.write_bytes(data)
            entries = [(i, flags, root / path) for i, flags, path in maps]
            if configure: configure(root)
            mapfile = root / 'disks'; mapfile.write_text(''.join(f'{i} {flags} {path}\n' for i, flags, path in entries))
            # Mutation hook either edits/removes the declared root tag or
            # introduces a new root shadow over a tag selected in disk_path.
            changed = root / 'one' / tag
            command = [str(binary), str(inf), 'Authored Printer', str(stage), fault,
                       str(-error), str(root / 'bytes'), str(mapfile), str(changed)]
            if browse:
                command.append(str(root / 'two'))
                entries.append((2, 0 if browse == 'fixed' else 1, root / 'two'))
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, (count, result.stdout, result.stderr))
            test.assertEqual(list(stage.iterdir()), [], count)
            if need:
                test.assertIn('NEED:' + need + '\n', result.stdout)
            if error:
                test.assertFalse((root / 'bytes').exists())
            else:
                test.assertEqual((root / 'bytes').read_bytes(), payload + (b'Second disk bytes' if extra else b''))
                if oracle:
                    test.assertIn('BINDING:' + binding(data, infroot, entries, files), result.stdout)
            return int(re.search(r'polls=(\d+)', result.stdout)[1])

    # One cabinet set split across two mounted removable disks: the first
    # cabinet's link names the second, which the plan declares on disk two.
    def split_run(*, maps=((1, 1, 'one'), (2, 1, 'two')), fault='ok', error=0, absent=False, flags=None, ghost=False):
        nonlocal count
        count += 1
        second = b'Second disk bytes'
        with tempfile.TemporaryDirectory(prefix='disk-set-split-', dir=out) as tmp:
            root = Path(tmp); infroot = root / 'inf'; infroot.mkdir()
            stage = root / 'stage'; stage.mkdir()
            test.assertGreater(len(payload), 150)
            parts, _ = split_set([('SOURCE.DLL', payload), ('SECOND.DLL', second)], 0, [(2, 0.5)], chunk=64,
                                 names=['drivers.cab', 'drivers2.cab'])
            for name, tag, data in (('one', 'drivers.cab', parts[0]), ('two', 'drivers2.cab', parts[1])):
                (root / name / 'files').mkdir(parents=True)
                if not (absent and name == 'two'):
                    (root / name / 'files' / tag).write_bytes(data)
            data = media_inf(disk='files', tag='drivers.cab')
            data = data.replace(b'MODEL.DRV,SOURCE.DLL,,0', b'MODEL.DRV,SOURCE.DLL,,0\nEXTRA.DAT,SECOND.DLL,,0')
            extras = ()
            if ghost:
                # Disk two is only a SourceDisksNames entry: the plan files all
                # live on disk one and the continuation names drivers2.cab.
                data = data.replace(b'[SourceDisksNames]', b'SECOND.DLL=1,,0\n[SourceDisksNames]')
                data += b'2="Second disk",drivers2.cab,,files\n'
                files = [('model.drv', 'source.dll', 'files', '', 1, 'drivers.cab', 'Authored disk'),
                         ('extra.dat', 'second.dll', 'files', '', 1, 'drivers.cab', 'Authored disk')]
                extras = ((2, 'Second disk', 'drivers2.cab', 'files'),)
            else:
                data = data.replace(b'[SourceDisksNames]', b'SECOND.DLL=2,,0\n[SourceDisksNames]')
                data += b'2="Second disk",drivers2.cab,,files\n'
                files = [('model.drv', 'source.dll', 'files', '', 1, 'drivers.cab', 'Authored disk'),
                         ('extra.dat', 'second.dll', 'files', '', 2, 'drivers2.cab', 'Second disk')]
            inf = infroot / 'Printer.INF'; inf.write_bytes(data)
            entries = [(i, f, root / path) for i, f, path in maps]
            mapfile = root / 'disks'; mapfile.write_text(''.join(f'{i} {f} {path}\n' for i, f, path in entries))
            command = [str(binary), str(inf), 'Authored Printer', str(stage), fault, str(-error),
                       str(root / 'bytes'), str(mapfile), str(root / 'one' / 'drivers.cab')]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, (count, result.stdout, result.stderr))
            test.assertEqual(list(stage.iterdir()), [], count)
            if error:
                test.assertFalse((root / 'bytes').exists())
            else:
                test.assertEqual((root / 'bytes').read_bytes(), payload + second)
                test.assertIn('BINDING:' + binding(data, infroot, entries, files, extras), result.stdout)
            return int(re.search(r'polls=(\d+)', result.stdout)[1])

    split_run()
    split_run(maps=((1, 0, 'one'), (2, 0, 'two')))
    split_run(maps=((2, 1, 'two'), (1, 1, 'one')))
    split_run(absent=True, error=errno.ENOENT)
    split_run(maps=((1, 1, 'one'),), error=errno.ENOENT)
    # A continuation disk no plan file references (plan disk table, digest 5).
    split_run(ghost=True)
    split_run(ghost=True, maps=((1, 0, 'one'), (2, 0, 'two')))
    split_run(ghost=True, maps=((2, 1, 'two'), (1, 1, 'one')))
    split_run(ghost=True, absent=True, error=errno.ENOENT)
    split_run(ghost=True, maps=((1, 1, 'one'),), error=errno.ENOENT)  # disk two never mapped
    split_run(ghost=True, maps=((1, 1, 'one'), (2, 1, 'two'), (3, 1, 'two')), error=errno.EINVAL)  # not in the plan
    split_run(ghost=True, fault='tag-mutate', error=errno.ESTALE)
    split_run(fault='tag-mutate', error=errno.ESTALE)
    polls = split_run()
    for point in range(1, polls + 1, max(1, polls // 25)):
        split_run(fault=f'stop={point}', error=errno.ECANCELED)
    # Interactive disk switching: Retry after the tag appears, Browse for a
    # disk the map lacks, and an answer that leaves the media missing.
    run(tag_at='missing', fault='prompt-retry', need='2:1:Authored disk:disk.tag:files:')
    run(extra=True, maps=((1, 1, 'one'),), fault='prompt-browse', browse=True,
        need='1:2:Second disk:disk.tag:files:')
    run(extra=True, maps=((1, 1, 'one'),), fault='prompt-browse-fixed', browse='fixed',
        need='1:2:Second disk:disk.tag:files:')
    run(extra=True, maps=((1, 1, 'one'),), fault='prompt-cancel', browse=True, error=errno.ECANCELED,
        need='1:2:Second disk:disk.tag:files:')
    run(extra=True, maps=((1, 1, 'one'), (2, 1, 'two')), fault='prompt-retry',
        configure=lambda p: (p / 'two' / 'disk.tag').unlink(), error=errno.ENOENT,
        need='2:2:Second disk:disk.tag:files:')
    run()
    run(fault='direct')
    run(fault='maps-mutate')
    run(fault='direct-maps-mutate')
    run(fault='root-rename')
    run(tag_at='disk')
    run(disk='', tag_at='root')
    run(tag='', tag_at='missing')
    run(maps=((1, 0, 'one'),), tag_at='missing')  # fixed sources do not require tags
    run(tag_at='missing', error=errno.ENOENT)
    run(subdir='inner', tag_at='file', error=errno.ENOENT)  # never search per-file subdirs
    run(subdir='inner', tag_at='disk')
    run(subdir='inner', tag_at='root')
    run(tag_at='root', fault='tag-mutate', error=errno.ESTALE)
    run(tag_at='root', fault='tag-same-generation', error=errno.ESTALE)
    run(tag_at='root', fault='tag-remove', error=errno.ENOENT)
    run(tag_at='disk', fault='tag-root-shadow', error=errno.ESTALE)
    run(fault='cancel-sealed', error=errno.ECANCELED)
    run(fault='logoff-sealed', error=errno.EACCES)
    run(fault='clock-back', error=errno.ETIMEDOUT)
    run(fault='timeout', error=errno.ETIMEDOUT)
    run(fault='positive', error=errno.EPROTO)
    run(maps=((2, 1, 'two'),), error=errno.ENOENT)
    run(maps=((1, 1, 'one'), (2, 1, 'two')), error=errno.EINVAL)
    run(maps=((1, 1, 'one'), (1, 1, 'two')), error=errno.EEXIST)
    run(maps=((0, 1, 'one'),), error=errno.EINVAL)
    run(maps=((1, 2, 'one'),), error=errno.EINVAL)
    run(maps=((1, 1, 'missing'),), error=errno.ENOENT)
    run(maps=((1, 1, 'one/../two'),), error=errno.EINVAL)
    run(maps=((1, 1, 'alias'),), error=errno.ENOTDIR,
        configure=lambda p: (p / 'alias').symlink_to(p / 'one', target_is_directory=True))
    run(error=errno.ELOOP, configure=lambda p: ((p / 'one' / 'disk.tag').unlink(),
        (p / 'one' / 'disk.tag').symlink_to(p / 'inf' / 'Printer.INF')))
    run(error=errno.EEXIST, configure=lambda p: (p / 'one' / 'DISK.TAG').write_bytes(b'alias'))
    run(error=errno.EOPNOTSUPP, configure=lambda p: ((p / 'one' / 'disk.tag').unlink(),
        (p / 'one' / 'disk.tag').mkdir()))
    def oversize(p):
        with (p / 'one' / 'disk.tag').open('wb') as f:
            f.truncate(8 * 1024 * 1024 + 1)
    run(error=errno.EFBIG, configure=oversize)
    run(extra=True, maps=((2, 1, 'two'), (1, 1, 'one')))
    run(extra=True, maps=((1, 0, 'one'), (2, 1, 'two')))
    run(extra=True, maps=((1, 1, 'one'),), error=errno.ENOENT)
    run(extra=True, maps=((1, 1, 'one'), (2, 1, 'two')),
        configure=lambda p: (p / 'two' / 'disk.tag').unlink(), error=errno.ENOENT)
    run(use_cab=True, tag='drivers.cab', tag_at='disk')
    run(use_cab=True, tag='drivers.cab', tag_at='disk', configure=lambda p:
        (p / 'one' / 'files' / 'drivers.cab').rename(p / 'one' / 'drivers.cab'))
    run(extra=True, maps=((2, 1, 'two'), (1, 1, 'one')), use_cab=True, tag='drivers.cab', tag_at='disk')
    # A cabinet also acts as the removable tag even when loose files are used.
    run(tag='drivers.cab', tag_at='missing', error=errno.ENOENT)
    run(tag='drivers.cab', tag_at='root')
    polls = run(extra=True, maps=((1, 1, 'one'), (2, 1, 'two')))
    for point in range(1, polls + 1):
        run(extra=True, maps=((1, 1, 'one'), (2, 1, 'two')), fault=f'stop={point}', error=errno.ECANCELED)
    print(f'PASS mounted disk sets: {count} real-file calls, {polls} cancellation boundaries, root-map/manifest oracle, removable tags, distinct same-name cabinets and controller lifetime', flush=True)
