#!/usr/bin/env python3
"""XF-6 target compile, SDK wrapper -lzip link and symbol collision audit.

The installed SDK is a read-only reference; only small objects and symlinks are
created in this worktree. No SDK rebuild or target execution.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class SDKZip(unittest.TestCase):
    def test_target_family_and_wrapper(self):
        # The tree's installed SDK, as every other i686 host test; CIUKI_SDK overrides it (fx-integfix11).
        sdk = Path(os.environ.get('CIUKI_SDK', ROOT / 'build/tools/ciuki-sdk'))
        manifest = json.loads((sdk / 'manifest.json').read_text())
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xf6-sdk-', dir=ROOT / 'build/host') as tmp:
            out = Path(tmp)
            inc = out / 'sysroot/include'; inc.mkdir(parents=True)
            lib = out / 'sysroot/lib'; lib.mkdir()
            for p in (sdk / 'sysroot/include').iterdir(): (inc / p.name).symlink_to(p)
            for p in (sdk / 'sysroot/lib').iterdir():
                if p.name != 'libzip.a': (lib / p.name).symlink_to(p)
            if (inc / 'ciukizip.h').exists(): (inc / 'ciukizip.h').unlink()
            shutil.copy2(ROOT / 'sdk/libzip/ciukizip.h', inc / 'ciukizip.h')
            clang = manifest['tools']['clang']['path']
            resource = subprocess.check_output([clang, '-print-resource-dir'], text=True).strip() + '/include'
            objects = []
            for source in sorted((ROOT / 'sdk/libzip').glob('*.c')):
                obj = out / (source.stem + '.o')
                subprocess.run(['nice', '-n', '19', clang, *manifest['flags'], '-Werror', '-nostdinc',
                                '-isystem', resource, '-I', str(inc), '-DUSE_FILE32API', '-c', str(source),
                                '-o', str(obj)], check=True)
                objects.append(obj)
            subprocess.run([manifest['tools']['llvm-ar']['path'], 'rcsD', str(lib / 'libzip.a'), *map(str, objects)], check=True)
            for unit in ('zip.c', 'app.c', 'files.c'):
                subprocess.run(['nice', '-n', '19', clang, *manifest['flags'], '-Werror', '-nostdinc',
                                '-isystem', resource,
                                # Compile the integration head against its current ABI/overlay;
                                # the read-only installed SDK can predate desktop records.
                                '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                                '-I', str(ROOT / 'src/kernel/include'),
                                '-I', str(inc), '-c', str(ROOT / 'apps/files' / unit),
                                '-o', str(out / ('files-' + unit + '.o'))], check=True)
            # Inspect every external strong definition, including the FreeType
            # archive whose gzip unit includes .c files. Weak symbols may co-exist.
            def symbols(path):
                text = subprocess.check_output(['nm', '-g', '--defined-only', str(path)], text=True)
                return {s[-1] for line in text.splitlines() if len(s := line.split()) >= 3 and s[-2] in 'TDBRSG'}
            ours = symbols(lib / 'libzip.a')
            for path in sorted((sdk / 'sysroot/lib').glob('*.a')):
                if path.name != 'libzip.a': self.assertFalse(ours & symbols(path), f'{path.name}: {ours & symbols(path)}')
            (out / 'manifest.json').write_text(json.dumps(manifest))
            (out / 'bin').mkdir(); wrapper = out / 'bin/ciuki-cc'
            shutil.copy2(ROOT / 'sdk/bin/ciuki-cc', wrapper); wrapper.chmod(0o755)
            source = ROOT / 'sdk/tests/zip_smoke.c'
            subprocess.run(['nice', '-n', '19', str(wrapper), str(source), '-lzip', '-o', str(out / 'consumer.elf')], check=True)
            self.assertIn('libzip.a', (out / 'consumer.elf.map').read_text())
            print('PASS i686 -nostdinc -Werror, installed header, ciuki-cc -lzip, nm archive collision audit')


if __name__ == '__main__':
    unittest.main(verbosity=2)
