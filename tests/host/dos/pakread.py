"""H57 high-offset Quake file sequence over the production cached VM provider.

Archive independent; no QEMU or canonical image. --fork-build is supplemental
evidence with strictly matching artifacts, never a new fork qualification.
SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import importlib.util
import os
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[3]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def payload(size=54 * 1024 * 1024 + 123):
    # Each byte depends on all four position bytes; 16/32 MiB aliases fail.
    block = bytes((i ^ (i >> 8) ^ 0x5a) & 255 for i in range(65536))
    data = bytearray()
    for at in range(0, size, 65536):
        key = (at >> 16) ^ (at >> 24)
        table = bytes((i ^ key) & 255 for i in range(256))
        data.extend(block.translate(table)[:min(65536, size - at)])
    struct.pack_into('<4sII', data, 0, b'PACK', 18254423, 21696)
    return data


def run(h57, cpu, kernel, driver):
    data = payload()
    asm = ROOT / 'tests/host/dos/h57/pakread.asm'
    parent = h57.h56.assemble(asm, h57.OUT / 'programs/PAKREAD.COM')
    child_path = h57.OUT / 'programs/SESSION.COM'
    subprocess.run(['nasm', '-f', 'bin', '-DCHILD=1', '-o', str(child_path), str(asm)], check=True)
    for mode in ('pakread', 'pakread-late-header', 'pakread-late-directory'):
        result = h57.boot(cpu, mode, kernel, 'PAKREAD.COM',
                          {'/CIUKIDF.SYS': driver, '/PAKREAD.COM': parent,
                           '/SESSION.COM': child_path.read_bytes(), '/QUAKE/ID1/PAK0.PAK': data},
                          directories=('QUAKE', 'QUAKE/ID1'), args=('--' + mode, '--trace-ints'))
        h57.check(h57.passed(result, 'pakread') and result.field('CPU')['stop'] == '0',
                  mode + ': exact length/header/directory and 16/32/54 MiB bytes, before/after three sessions')
        h57.check(h57.field(result, 'IO')['int13_after'] == '0', mode + ': all post-activation I/O uses IFS')
        h57.released(result, mode)
    # Match the real pak's length as well as its calls. Place it after a
    # 34 MiB owned file, so directory bytes are near the ~54.6 MB base end.
    size = 18254423 + 21696
    exact_parent, exact_child = h57.OUT / 'programs/EXACT.COM', h57.OUT / 'programs/EXACTCH.COM'
    for output, defines in ((exact_parent, ()), (exact_child, ('-DCHILD=1',))):
        subprocess.run(['nasm', '-f', 'bin', '-DFILE_SIZE=' + str(size), *defines,
                        '-o', str(output), str(asm)], check=True)
    for name, mode in (('pakread-exact', 'pakread'), ('pakread-exact-late', 'pakread-late-directory')):
        result = h57.boot(cpu, name, kernel, 'PAKREAD.COM',
                          {'/CIUKIDF.SYS': driver, '/PAKREAD.COM': exact_parent.read_bytes(),
                           '/SESSION.COM': exact_child.read_bytes(), '/PRELOAD.BIN': bytes(34 * 1024 * 1024),
                           '/QUAKE/ID1/PAK0.PAK': payload(size)}, directories=('QUAKE', 'QUAKE/ID1'),
                          args=('--' + mode, '--trace-ints', '--chaincache-exact'))
        h57.check(h57.passed(result, 'pakread') and result.field('CPU')['stop'] == '0',
                  name + ': exact Quake length and directory near physical base end, before/after sessions')
        h57.check(h57.field(result, 'IO')['int13_after'] == '0', name + ': all post-activation I/O uses IFS')
        h57.released(result, name)
    print('H57 pakread byte oracle: ' + ('PASS' if not h57.failures else 'FAIL'), flush=True)
    return not h57.failures


def run_dpmi(kernel, driver):
    memory = module('pakread_memory', 'tests/host/dos/dos_memory.py')
    memory.OUT = ROOT / 'build/host/dos/pakread-dpmi'
    memory.OUT.mkdir(parents=True, exist_ok=True)
    ref = memory.unified.reference_module()
    files, identity = ref.reference_files(memory.h56.release_folder())
    files.update({'/KERNEL.SYS': kernel, '/CIUKIDF.SYS': driver,
                  '/FDCONFIG.SYS': memory.unified.fork_config(ref), '/FDAUTO.BAT': memory.unified.fork_auto(ref),
                  '/CIUKISH.COM': memory.unified.session_shell(), '/CIUKIEMM.SYS': memory.unified.ems_device()})
    parent, child = memory.OUT / 'PAKREAD.COM', memory.OUT / 'SESSION.COM'
    asm = ROOT / 'tests/host/dos/h57/pakread.asm'
    for output, define in ((parent, 'DPMI'), (child, 'CHILD')):
        subprocess.run(['nasm', '-f', 'bin', '-D' + define + '=1', '-o', str(output), str(asm)], check=True)
    ready = memory.h56.assemble(ROOT / 'src/probes/doscompat/dosready.asm', memory.OUT / 'DOSREADY.COM')
    programs = {'/DOSREADY.COM': ready, '/PAKREAD.COM': parent.read_bytes(), '/SESSION.COM': child.read_bytes(),
                '/QUAKE/ID1/PAK0.PAK': payload()}
    image = memory.OUT / 'fixture.IMG'
    try:
        ref.build_reference(image, programs, ('D48', 'QUAKE', 'QUAKE/ID1'), None,
                            memory.h56.release_folder(), guest=(files, identity))
        cpu = memory.compile_cpu()
        log = memory.OUT / 'dpmi.log'
        env = dict(os.environ, GUEST_KERNEL='unified', GUEST_INT21_TRACE='1', GUEST_TRACE='1',
                   GUEST_FILE_FAILURE_TRACE='1', GUEST_BUDGET='100000000',
                   ASAN_OPTIONS='halt_on_error=1', UBSAN_OPTIONS='halt_on_error=1')
        with log.open('w') as stream:
            result = subprocess.run([str(cpu), str(image), 'C:\\PAKREAD.COM', 'PAKREAD'], cwd=ROOT,
                                    env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=900)
        text = log.read_text()
        passed = (result.returncode == 0 and '-> PAKREAD PASS' in text and 'guest runner: PASS' in text
                  and 'src=dpmi0300 ax=3f00' in text)
        print(f'PAKREAD DPMI: exit={result.returncode} passed={passed} log={log.relative_to(ROOT)}', flush=True)
        if not passed:
            print('PAKREAD DPMI first failure: ' + next((line for line in text.splitlines()
                  if 'PAKREAD FAIL' in line or 'NO-VERDICT' in line or 'unexpected:' in line or 'LeakSanitizer' in line),
                  'required high-offset DPMI evidence absent'), flush=True)
        return passed
    finally:
        image.unlink(missing_ok=True)
        image.with_suffix('.SHA').unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fork-build', type=Path, required=True)
    parser.add_argument('--dpmi', action='store_true', help='replay on the production VM/DPMI guest CPU harness')
    args = parser.parse_args()
    deice = module('pakread_deice', 'tests/host/dos/deice.py')
    h57 = deice.h57
    h57.OUT = ROOT / 'build/host/dos/pakread'
    h57.OUT.mkdir(parents=True, exist_ok=True)
    kernel, driver = deice.cached_fork(args.fork_build)
    if args.dpmi:
        return 0 if run_dpmi(kernel, driver) else 1
    return 0 if run(h57, h57.compile_ifs(), kernel, driver) else 1


if __name__ == '__main__':
    raise SystemExit(main())
