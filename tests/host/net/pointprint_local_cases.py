"""Authored filesystem media and byte oracle, no original vendor payloads."""
# SPDX-License-Identifier: MIT
import errno
from pathlib import Path
import re
import subprocess
import tempfile
from pointprint_binary_cases import ne
from pointprint_cab_cases import cabinet
from pointprint_media_cases import media_inf, szdd


def local_cases(test, binary, out):
    cases = 0
    payload = bytes(ne())

    def run(*, data=None, source=None, fault='ok', error=0, model='Authored Printer',
            layout=None, configure=None, path=None, browse=None, need=None):
        nonlocal cases
        cases += 1
        with tempfile.TemporaryDirectory(prefix='local-media-', dir=out) as tmp:
            root = Path(tmp)
            media = root / 'media'; media.mkdir()
            stage = root / 'temp'; stage.mkdir()
            (media / 'disk').mkdir()
            inf = media / 'Printer.INF'
            inf.write_bytes(media_inf() if data is None else data)
            (media / 'disk' / 'SOURCE.DLL').write_bytes(payload if source is None else source)
            if layout is not None:
                (media / 'Layout.INF').write_bytes(layout)
            if configure:
                configure(media)
            selected = path(media) if path else inf
            command = [str(binary), str(selected), model, str(stage), fault, str(-error), str(root / 'bytes')]
            if browse:
                # No disk map: argv[7] is an absent map (empty file), argv[8] a tag path, argv[9] the Browse root.
                (root / 'map').write_text('')
                command += [str(root / 'map'), str(root / 'tag'), str(browse(root))]
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, (cases, result.stdout, result.stderr))
            test.assertEqual(list(stage.iterdir()), [], (cases, result.stdout))
            if need:
                test.assertIn('NEED:' + need + '\n', result.stdout)
            if not error:
                test.assertEqual((root / 'bytes').read_bytes(), payload)
            else:
                test.assertFalse((root / 'bytes').exists())
            return int(re.search(r'polls=(\d+)', result.stdout)[1])

    run(fault='server-less')   # continuation 21: the preparation without a server (Have Disk, AddPrinterDriver)
    polls = run()
    run(fault='direct')
    run(fault='caller-mutate')
    run(fault='cancel-sealed', error=errno.ECANCELED)
    run(fault='logoff-sealed', error=errno.EACCES)
    run(fault='inf-mutate', error=errno.ESTALE)
    run(fault='clock-back', error=errno.ETIMEDOUT)
    run(fault='timeout', error=errno.ETIMEDOUT)
    run(fault='positive', error=errno.EPROTO)
    run(fault='foreign', error=errno.EINVAL)
    run(fault='retry', configure=lambda p: (p / 'disk' / 'SOURCE.DLL').rename(p / 'disk' / 'saved'))
    # Every poll boundary includes input, directory scans, copy, snapshot,
    # sealed handoff and late package transfer. No special source adapter.
    for point in range(1, polls + 1):
        run(fault=f'stop={point}', error=errno.ECANCELED)
    run(model='Other Printer', error=errno.ENOENT)
    run(source=b'not a driver', error=errno.ENOEXEC)
    run(data=b'[Version]\nSignature="$Windows NT$"\nClass=Printer\n', error=errno.EOPNOTSUPP)
    run(data=media_inf().replace(b'SOURCE.DLL=1', b'../SOURCE.DLL=1'), error=errno.ENOENT)
    run(configure=lambda p: (p / 'disk' / 'SOURCE.DLL').unlink(), error=errno.ENOENT)
    run(configure=lambda p: (p / 'disk' / 'source.dll').write_bytes(payload), error=errno.EEXIST)
    run(configure=lambda p: (p / 'printer.inf').write_bytes(media_inf()), error=errno.EEXIST)

    def link_file(p):
        f = p / 'disk' / 'SOURCE.DLL'; f.unlink(); f.symlink_to(p / 'Printer.INF')
    run(configure=link_file, error=errno.ELOOP)

    def link_dir(p):
        (p / 'disk').rename(p / 'elsewhere'); (p / 'disk').symlink_to(p / 'elsewhere', target_is_directory=True)
    run(configure=link_dir, error=errno.ENOTDIR)

    def link_root(p):
        (p.parent / 'alias').symlink_to(p, target_is_directory=True)
    run(configure=link_root, path=lambda p: p.parent / 'alias' / 'Printer.INF', error=errno.ENOTDIR)

    def fifo(p):
        import os
        f = p / 'disk' / 'SOURCE.DLL'; f.unlink(); os.mkfifo(f)
    run(configure=fifo, error=errno.EOPNOTSUPP)

    run(path=lambda p: p / '..' / 'media' / 'Printer.INF', error=errno.EINVAL)
    run(data=media_inf().replace(b'Class=Printer', b'Class=Printer\nLayoutFile=..\\evil.inf'), error=errno.EINVAL)
    run(data=media_inf().replace(b'Class=Printer', b'Class=Printer\nLayoutFile=layout.inf'), error=errno.ENOENT)
    text = media_inf()
    first, disks = text.split(b'[SourceDisksFiles]')
    driver_inf = first.replace(b'Class=Printer', b'Class=Printer\nLayoutFile=LAYOUT.INF')
    run(data=driver_inf, layout=b'[SourceDisksFiles]' + disks)
    run(data=driver_inf, layout=b'[SourceDisksFiles]' + disks,
        configure=lambda p: (p / 'layout.inf').write_bytes(b'[SourceDisksFiles]' + disks), error=errno.EEXIST)

    def compressed(p):
        (p / 'disk' / 'SOURCE.DLL').unlink()
        (p / 'disk' / 'SOURCE.DL_').write_bytes(szdd(list(payload), len(payload)))
    run(configure=compressed)
    for method in (0, 1, 0x0f03):
        def cab(p, method=method):
            (p / 'disk' / 'SOURCE.DLL').unlink()
            (p / 'disk' / 'Drivers.CAB').write_bytes(cabinet([('SOURCE.DLL', payload, 0)], (method,)))
        run(data=media_inf(tag='drivers.cab'), configure=cab)
    # Interactive disk switching without a map (single INF directory): a missing
    # file raises PP_NEED_FILE for disk 1 naming the last path tried; Browse maps
    # the disk to the chosen folder (the rest of the plan keeps the INF folder).
    def alt(root):
        (root / 'alt' / 'disk').mkdir(parents=True)
        (root / 'alt' / 'disk' / 'SOURCE.DLL').write_bytes(payload)
        return root / 'alt'
    gone = lambda p: (p / 'disk' / 'SOURCE.DLL').unlink()
    run(fault='prompt-browse', configure=gone, browse=alt, need='3:1:Authored disk::disk:disk\\source.dll')
    run(fault='prompt-browse-fixed', configure=gone, browse=alt, need='3:1:Authored disk::disk:disk\\source.dll')
    run(fault='prompt-cancel', configure=gone, browse=alt, error=errno.ECANCELED,
        need='3:1:Authored disk::disk:disk\\source.dll')
    # Browse to a folder that still lacks the file: the next attempt asks again.
    run(fault='prompt-browse', configure=gone, browse=lambda r: (r / 'empty').mkdir() or r / 'empty',
        error=errno.ENOENT, need='3:1:Authored disk::disk:disk\\source.dll')
    with tempfile.TemporaryDirectory(prefix='password-flow-', dir=out) as tmp:
        result = subprocess.run([str(binary), '-', 'Authored Printer', tmp, 'password-flow', '0', '-'],
                                text=True, capture_output=True, timeout=30)
        test.assertEqual((result.returncode, result.stdout), (0, 'PASS source password flow\n'), result.stderr)
    result = subprocess.run([str(binary), '-', '-', '-', 'browse-api', '0', '-'], text=True, capture_output=True, timeout=30)
    test.assertEqual((result.returncode, result.stdout), (0, 'PASS browse api\n'), result.stderr)
    print(f'PASS local/removable media: {cases} real-file calls, {polls} cancellation boundaries, exact model, LayoutFile, case aliases, symlinks/FIFO, raw/SZDD/NONE/MSZIP/LZX and owned NE byte snapshots', flush=True)
