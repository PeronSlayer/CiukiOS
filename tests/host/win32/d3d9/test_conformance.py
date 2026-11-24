"""fx-d3dsav round 14 (lead decision 4, D2): the Wine 9 ddraw/d3d8/d3d9 conformance units of the
backported batches on the H1 adapter (production loader, confined i386 process).

The programs come from tests/host/win32/d3d9/conformance.py (a separate test build of the prepared
source; the PE recipe keeps --disable-tests). Each unit runs in its own adapter process with the
current core builtin store, the reused Wine upper DLLs and the recorded Wine 9 graphics PEs staged as
in the image (Wine's DirectDraw as wineddraw.dll). The adapter has no GL provider, so WineD3D refuses
its adapter: Direct3D requests through DirectDraw reach Wine's DirectDraw and come back to the
authored DirectDraw without a HAL, and Direct3D 8/9 objects sit over the NO3D adapter
(CreateDevice D3DERR_NOTAVAILABLE). The units' device tests therefore skip there; their DirectDraw 2D
tests run against the authored DirectDraw. Each unit runs as `game-exec` with the host's services
(display, files, registry, windows), as test_d3dsav runs d3dsav.exe. The outcome of every unit is
recorded (build/win32/d3d9-tests/conformance.json: completed, executed, failures, skips, crashes; the
unit's own failure and skip lines in build/win32/d3d9-tests/units/), not asserted to pass; GPU
rendering evidence is the fixture matrix (backport.c) and the trial machine.

Run (lead, outside the Codex sandbox):
nice -n 19 python3 -m tests.host.win32.d3d9.conformance
nice -n 19 python3 -m unittest -v tests.host.win32.d3d9.test_conformance
SPDX-License-Identifier: LGPL-2.1-or-later
"""
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from scripts.win32 import wine9_d3d, wine_upper as wu
from tests.host.win32.d3d9 import conformance

ROOT = wine9_d3d.ROOT
PROGRAMS = conformance.OUTPUT / 'pe' / 'index.json'


SUMMARY = re.compile(r'(\w+): (\d+) tests executed \((\d+) marked as todo, (\d+) as flaky, (\d+) failures\), '
                     r'(\d+) skipped')


def unit_record(code, output):
    """The unit's outcome from its winetest summary line and the adapter's exit."""
    lines = output.splitlines()
    record = {'failed_checks_reported': sum('Test failed' in l for l in lines),
              'skips_reported': sum('Tests skipped' in l for l in lines)}
    summary = next((m for m in map(SUMMARY.search, lines) if m), None)
    if summary:
        record.update(dict(zip(('executed', 'todo', 'flaky', 'failures', 'skipped'), map(int, summary.groups()[1:]))))
    crash = next((re.search(r'unhandled exception ([0-9a-f]+)', l) for l in lines if 'unhandled exception' in l), None)
    record['outcome'] = ('timeout' if code is None else 'crashed' if crash else
                         'completed' if summary else 'exited')
    record['exit_code'] = code
    if crash:
        record['exception'] = crash.group(1)
    return record


class H1ConformanceTests(unittest.TestCase):
    def test_backport_units_on_the_adapter(self):
        if not (wu.CORE_DIR / 'builtin-store.json').is_file() or not (wu.CACHE / 'pe').is_dir():
            self.skipTest('core builtin store or reused Wine upper PEs absent')
        if not wine9_d3d.pes_match(wine9_d3d.OUTPUT, json.loads(wine9_d3d.RECORD.read_text())):
            self.skipTest('Wine 9 graphics PEs absent or not the recorded ones')
        if not PROGRAMS.is_file():
            self.skipTest('conformance programs absent (python3 -m tests.host.win32.d3d9.conformance)')
        data = json.loads(PROGRAMS.read_text())
        if data['platform_patch_sha256'] != wu.sha(wine9_d3d.VENDOR / 'ciuki-platform.patch'):
            self.skipTest('conformance programs built from another platform patch (rebuild them)')
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.d3d9.test_d3dsav import H1Tests
        from tests.host.win32.wine import test_wine_upper as harness
        from scripts.win32 import upper_fixture
        results = {}
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host/win32') as directory:
            directory = Path(directory)
            (directory / 'upper_h1.c').write_bytes((ROOT / 'tests/host/win32/wine/upper_h1.c').read_bytes())
            (directory / 'h1_shared.h').write_bytes((ROOT / 'tests/host/win32/wine/h1_shared.h').read_bytes())
            ntdll = harness.build_h1_ntdll(directory / 'ntdll')
            (directory / 'upper_h1_store.h').write_text(harness.store_header('h1_store', H1Tests.rows(None, ntdll)))
            (directory / 'upper_fixture_src.h').write_text('#include "' +
                    str(ROOT / 'src/probes/win32_upper/exercise.c') + '"\n')
            (directory / 'upper_table.h').write_text(upper_fixture.table_header(upper_fixture.staged_table()))
            services = ROOT / 'tests/host/win32/installers'
            program = adapter.build(directory / 'core', directory / 'upper_h1.c', windows=False,
                    extra_sources=[services / 'h1_services.c', services / 'h1_game.c'],
                    extra_flags=['-DH1_INSTALLERS', '-I' + str(services)])
            harness.require_h1_sandbox(self, program)
            from tests.host.win32.installers import host_services
            library, _, _ = host_services.build_bridge(directory / 'services')
            (conformance.OUTPUT / 'units').mkdir(exist_ok=True)
            for module, info in sorted(data['programs'].items()):
                exe = conformance.OUTPUT / 'pe' / info['program']
                self.assertEqual(wu.sha(exe), info['sha256'])
                for unit in info['units']:
                    # game-exec: the program in its own adapter process with the host's services
                    # (display, files, registry, windows), as test_d3dsav runs d3dsav.exe.
                    service = host_services.Services(directory / f'root-{module}-{unit}', library, program)
                    target = service.root / 'C/Tests' / info['program']
                    target.parent.mkdir(parents=True)
                    shutil.copyfile(exe, target)
                    guest = 'C:\\Tests\\' + info['program']
                    try:
                        child = service.start_adapter(['game-exec', guest, f'"{guest}" {unit}'],
                                                      'Wine 9 conformance unit', cwd='C:\\Tests')
                        try:
                            code, output = child.finish(300)
                        except subprocess.TimeoutExpired as exc:
                            code, output = None, str(exc)
                    finally:
                        service.close()
                    results[f'{module}:{unit}'] = record = unit_record(code, output)
                    lines = [l for l in output.splitlines() if ': Test' in l or 'skip' in l.lower()
                             or ' tests executed' in l or 'unhandled exception' in l]
                    (conformance.OUTPUT / 'units' / f'{module}-{unit}.txt').write_text('\n'.join(lines[:300]) + '\n')
                    print(f'{module}:{unit}', record, flush=True)
            wu.dump(conformance.OUTPUT / 'conformance.json',
                    {'platform_patch_sha256': data['platform_patch_sha256'],
                     'graphics_pe_sha256': {n: r['sha256'] for n, r in
                                            json.loads(wine9_d3d.RECORD.read_text())['dlls'].items()},
                     'adapter_ntdll_sha256': wu.sha(ntdll), 'programs': data['programs'], 'units': results})
        self.assertEqual(set(results), {f'{m}:{u}' for m, units in conformance.UNITS.items() for u in units})
        self.assertFalse(all(r['outcome'] == 'refused' for r in results.values()),
                         'no conformance program could bind: ' + repr(results))


if __name__ == '__main__':
    unittest.main()
