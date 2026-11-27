"""EXEC/DPMI file-call matrix on the production DOS Box VM. No QEMU/image build.

The optional negative control links the directive's pre-fix DFV2 adapter;
all other VM code, guest bytes and test assertions are identical.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/dos/quakeopen'
SOURCE = 'tests/host/dos/h57/quakeopen.asm'
BASELINE = '04dbc9433c3b4b13ab1dd0f3544286fd04df0792'
CASES = (
    ('v86', {'V86': 1}, False),
    ('client-stack', {'CLIENT_STACK': 1}, False),
    ('host-stack', {}, True),
    ('ioctl-only', {'IOCTL_ONLY': 1}, True),
    ('cascade', {'CASCADE': 1, 'PATH_KIND': 4}, True),
    ('relative', {'OPEN_ONLY': 1}, False),
    ('absolute', {'OPEN_ONLY': 1, 'PATH_KIND': 1}, False),
    ('slashes', {'OPEN_ONLY': 1, 'PATH_KIND': 2}, False),
    ('path-case', {'OPEN_ONLY': 1, 'PATH_KIND': 3}, False),
    ('drive-case', {'OPEN_ONLY': 1, 'PATH_KIND': 4}, False),
    ('0301', {'CALL_KIND': '0301h'}, True),
    ('0302', {'CALL_KIND': '0302h'}, True),
    ('reflection', {'IOCTL_ONLY': 1, 'REFLECT': 1}, True),
    ('nested-exec', {}, True),
)


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def controls(log):
    """Compare regular-file IOCTL 4400h-4407h with the V86 oracle.

    Handles/addresses vary with the PSP, but error codes, counts and device
    status must agree. 4400h returns the same regular-file information word.
    """
    records = []
    # Only guest record-port lines are authority; the runner also echoes
    # debug records elsewhere. Each complete record fits one 48-byte part.
    for m in re.finditer(r'^  guest: QOCTL ([0-7]) ([0-9A-F]{4}) ([0-9A-F]{4}) ([0-9A-F]{4}) ([01]{4}) ', log, re.M):
        ax, cx, dx = (int(m[i], 16) for i in (2, 3, 4))
        records.append(('440' + m[1], ax, cx, dx if m[1] == '0' else 0, int(m[5])))
    return records


def run(kernel, driver, *, negative_control=False):
    memory = module('quakeopen_memory', 'tests/host/dos/dos_memory.py')
    dos = module('quakeopen_dos', 'scripts/build_dos_image.py')
    OUT.mkdir(parents=True, exist_ok=True)
    memory.OUT = OUT
    memory.VM = list(memory.VM)
    if negative_control:
        before = subprocess.run(['git', 'show', BASELINE + ':src/kernel/vm/dos_unified.c'], cwd=ROOT,
                                capture_output=True, check=True).stdout
        # Keep the previous implementation verbatim except its local include
        # path: it is compiled from scratch outside src/kernel/vm.
        before = before.replace(b'#include "dos_unified.h"',
                                b'#include "' + str(ROOT / 'src/kernel/vm/dos_unified.h').encode() + b'"')
        old = OUT / 'dos_unified_before.c'
        old.write_bytes(before)
        memory.VM[0] = str(old)
    cpu = memory.compile_cpu()
    ref = memory.unified.reference_module()
    folder = memory.h56.release_folder()
    files, identity = ref.reference_files(folder)
    files.update({'/KERNEL.SYS': kernel, '/CIUKIDF.SYS': driver,
                  '/FDCONFIG.SYS': memory.unified.fork_config(ref),
                  '/FDAUTO.BAT': memory.unified.fork_auto(ref),
                  '/CIUKISH.COM': memory.unified.session_shell(),
                  '/CIUKIEMM.SYS': memory.unified.ems_device()})
    # Independent pak header and directory at the shareware file's real
    # offset. No commercial payload and no dependency on local game media.
    pak = bytearray(18254423 + 21696)
    struct.pack_into('<4sII', pak, 0, b'PACK', 18254423, 21696)
    pak[18254423:18254423+12] = b'gfx/pop.lmp\0'
    programs = {'/GAME/QUAKE/ID1/PAK0.PAK': bytes(pak),
                '/DOSREADY.COM': dos.assemble('src/probes/doscompat/dosready.asm', OUT / 'DOSREADY.COM')}
    for i, (_, defines, _) in enumerate(CASES):
        programs[f'/QO{i}.COM'] = dos.assemble(SOURCE, OUT / f'QO{i}.COM', defines)
    programs['/QOPEN.COM'] = programs['/QO2.COM']
    programs['/QORUN.COM'] = dos.assemble(SOURCE, OUT / 'QORUN.COM', {'LAUNCHER': 1})
    image = OUT / 'fixture.IMG'
    prefix = 'before' if negative_control else 'after'
    results = []
    oracle = None
    try:
        ref.build_reference(image, programs, ('D48', 'GAME', 'GAME/QUAKE', 'GAME/QUAKE/ID1'),
                            None, folder, guest=(files, identity))
        env = dict(os.environ, GUEST_KERNEL='unified', GUEST_INT21_TRACE='1',
                   GUEST_FILE_FAILURE_TRACE='1', ASAN_OPTIONS='halt_on_error=1',
                   UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1', GUEST_BUDGET='100000000')
        for i, (name, _, affected) in enumerate(CASES):
            program = 'QORUN.COM' if name == 'nested-exec' else f'QO{i}.COM'
            log = OUT / f'{prefix}-{name}.log'
            with log.open('w') as stream:
                result = subprocess.run([str(cpu), str(image), '\\' + program, 'QOPEN'], cwd=ROOT,
                                        env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=900)
            text = log.read_text()
            expected_failure = negative_control and affected
            semantic = ('QOPEN FAIL stage=' + ('3' if name == 'cascade' else '2') in text
                        if expected_failure else '-> QOPEN PASS' in text and 'guest runner: PASS' in text)
            if name == 'cascade' and expected_failure:
                semantic = semantic and all(re.search(pattern, text, re.M) for pattern in (
                    r'^I21 .*src=dpmi0300 ax=4400 .*-> ax=001f .*cf=1',
                    r'^I21 .*src=dpmi0300 ax=3d00 .*path="c:/game/quake/id1/pak0.pak" -> ax=0001 .*cf=1'))
            audit = controls(text)
            if name == 'v86':
                oracle = audit
                semantic = semantic and len(audit) == 8
            elif name in ('client-stack', 'host-stack', '0301', '0302', 'nested-exec') and not expected_failure:
                semantic = semantic and audit == oracle
            row = dict(case=name, expected_failure=expected_failure, semantics=semantic,
                       exit=result.returncode, log=str(log.relative_to(ROOT)), ioctl=audit)
            results.append(row)
            print(f'QOPEN {prefix}/{name}: semantics={semantic} exit={result.returncode} log={row["log"]}', flush=True)
        (OUT / f'{prefix}-results.json').write_text(json.dumps(results, indent=2) + '\n')
        # A sanitizer shutdown failure is not a green test, even if every
        # functional assertion has completed. Expected guest failures may
        # make the negative-control runner return nonzero.
        return all(r['semantics'] and (r['expected_failure'] or r['exit'] == 0) for r in results)
    finally:
        image.unlink(missing_ok=True)
        image.with_suffix('.SHA').unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fork-build', type=Path, required=True, help='matching source/hash-checked fork build')
    parser.add_argument('--negative-control', action='store_true')
    args = parser.parse_args()
    deice = module('quakeopen_deice', 'tests/host/dos/deice.py')
    kernel, driver = deice.cached_fork(args.fork_build)
    return 0 if run(kernel, driver, negative_control=args.negative_control) else 1


if __name__ == '__main__':
    raise SystemExit(main())
