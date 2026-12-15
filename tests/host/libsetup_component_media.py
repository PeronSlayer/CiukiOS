#!/usr/bin/env python3
"""Production CD writer -> Setup sizes -> actual libsetup copy/FAT chains.

Tiny payloads only; synthetic destination volumes stay in the host runner's
directory and are removed after the run. SPDX-License-Identifier: MIT
"""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('component_media', ROOT/'tests/host/test_setup_system_components.py')
fixture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fixture)


def main():
    out = Path(sys.argv[1]).resolve()
    binary = (out/'test').resolve()
    loader = (out/'loader.bin').read_bytes()
    fixture.ManifestAvailability.setUpClass()
    try:
        case = fixture.ManifestAvailability()
        for layout in (0, 1):
            for edition in ('base', 'games'):
                with tempfile.TemporaryDirectory(prefix='component-media-', dir=out) as temp:
                    work = Path(temp)/'source'
                    manifest, _, _ = case.manifest(work, layout=layout, games_edition=edition == 'games')
                    data = json.loads(manifest.read_text())
                    data['build']['loader_sha256'] = fixture.cd.sha256_bytes(loader)
                    data['boot_image']['bytes'] = 512 + len(loader)
                    manifest.write_text(json.dumps(data))
                    # Preserve the production writer's source bytes. Its
                    # numbered names and shared boot subextent use the same
                    # host stand-ins; no image/ISO build or private payload.
                    sources = {fixture.cd.sha256_file(p): p for p in work.iterdir() if p.is_file()}
                    sources.update({fixture.cd.sha256_file(p): p for p in (work/'catalogue').iterdir() if p.is_file()})
                    sources.update({fixture.cd.sha256_file(p): p for p in (work/'iso').rglob('*') if p.is_file()})
                    for folder in data['boot_image']['directories']:
                        path = folder['path'].lstrip('/')
                        if path == 'System' or path.startswith('System/'):
                            path = 'system' + path[6:]
                        (work/'C'/path).mkdir(parents=True, exist_ok=True)
                    for drive, records in (('C', data['boot_image']['files']), ('D', data['iso_tree'])):
                        for record in records:
                            path = record.get('physical_path', record['path']) if drive == 'C' else record['path']
                            path = path.lstrip('/')
                            if drive == 'C' and (path.lower() == 'system' or path.lower().startswith('system/')):
                                path = 'system' + path[6:]
                            target = work/drive/path
                            target.parent.mkdir(parents=True, exist_ok=True)
                            target.write_bytes(sources[record['sha256']].read_bytes())
                    (work/'D/CIUKBOOT.IMG').write_bytes(bytes(512)+loader)
                    # The mounted native boot volume supplies its System
                    # view. The POSIX source adapter needs this identity
                    # lookup alias; payload records still use physical paths.
                    if layout:
                        (work/'C/system/RELEASE.JSON').write_bytes(
                            (work/'C/CiukiOS/System/RELEASE.JSON').read_bytes())
                    (work/'D/CDMANIFE.JSN').write_bytes(manifest.read_bytes())
                    accounting = subprocess.check_output([case.binary, manifest], text=True).splitlines()
                    (work/'component-expect.txt').write_text('\n'.join(accounting[1:])+'\n')
                    subprocess.run([binary, work, '--component-media', str(layout)], check=True)
                    print(f'PASS production manifest transaction: {edition}, layout {layout}', flush=True)
    finally:
        fixture.ManifestAvailability.tearDownClass()


if __name__ == '__main__':
    main()
