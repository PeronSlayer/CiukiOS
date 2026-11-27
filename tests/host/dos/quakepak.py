"""Independent protected-mode pak open regression; optional pinned Quake replay.

No downloads, QEMU or canonical image. Uses the production VM/DPMI/IFS on
libx86emu, and a disposable private FAT16 fixture. SPDX-License-Identifier: GPL-2.0-only
"""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/dos/quakepak'


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--quake', action='store_true', help='also replay the optional size/SHA-pinned original')
    parser.add_argument('--fork-build', type=Path, help='matching existing fork build (supplemental, no requalification)')
    args = parser.parse_args()
    memory = module('quakepak_memory', 'tests/host/dos/dos_memory.py')
    memory.OUT = OUT
    OUT.mkdir(parents=True, exist_ok=True)
    ref = memory.unified.reference_module()
    if args.fork_build:
        deice = module('quakepak_deice', 'tests/host/dos/deice.py')
        kernel, driver = deice.cached_fork(args.fork_build)
        files, identity = ref.reference_files(memory.h56.release_folder())
        files.update({'/KERNEL.SYS': kernel, '/CIUKIDF.SYS': driver,
                      '/FDCONFIG.SYS': memory.unified.fork_config(ref), '/FDAUTO.BAT': memory.unified.fork_auto(ref),
                      '/CIUKISH.COM': memory.unified.session_shell(), '/CIUKIEMM.SYS': memory.unified.ems_device()})
    else:
        files, identity = memory.guest(ref)
    cpu = memory.compile_cpu()
    dos = module('quakepak_fixture', 'scripts/build_dos_image.py')
    source = 'tests/host/dos/h57/quakepak.asm'
    probe = dos.assemble(source, OUT / 'QUAKEPAK.COM')
    client_stack = dos.assemble(source, OUT / 'QUAKEPKC.COM', {'CLIENT_STACK': 1})
    folder = memory.h56.release_folder()
    programs = {'/QUAKEPAK.COM': probe, '/QUAKEPKC.COM': client_stack,
                '/GAME/QUAKE/ID1/PAK0.PAK': b'PACK independent fixture'}
    if args.quake:
        games = memory.games
        record = games.upstream('quake-shareware')
        common = subprocess.run(['git', 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                                cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()
        primary = Path(common).parent
        source = next((root for root in (ROOT, primary)
                       if (root / 'third_party/games/quake-shareware' / record['archive']).is_file()), None)
        if source is None:
            print('QUAKEPAK original: SKIP (pinned archive absent)', flush=True)
        else:
            _, members = games.unpack(record, games.archive('quake-shareware', record, source))
            programs.update({'/GAME/QUAKE/' + name: data for name, data in members.items()})
            print('QUAKEPAK archive sha256=' + record['sha256'], flush=True)
    image = OUT / 'fixture.IMG'
    try:
        ref.build_reference(image, programs, ('D48', 'GAME', 'GAME/QUAKE', 'GAME/QUAKE/ID1'),
                            None, folder, guest=(files, identity))
        env = dict(os.environ, GUEST_KERNEL='unified', GUEST_INT21_TRACE='1', GUEST_TRACE='1',
                   GUEST_FILE_FAILURE_TRACE='1', ASAN_OPTIONS='halt_on_error=1',
                   UBSAN_OPTIONS='halt_on_error=1', GUEST_BUDGET='100000000')
        commands = [('independent-host-stack', ['\\QUAKEPAK.COM', 'QUAKEPAK']),
                    ('independent-client-stack', ['\\QUAKEPKC.COM', 'QUAKEPAK'])]
        if '/GAME/QUAKE/QUAKE.EXE' in programs:
            commands.append(('original', ['shell:CD \\GAME\\QUAKE', '-',
                                         'play:QUAKE.EXE -nosound -nocdaudio', 'QUAKE']))
        failed = False
        for name, command in commands:
            log = OUT / (name + '.log')
            with log.open('w') as stream:
                result = subprocess.run([str(cpu), str(image), *command], cwd=ROOT, env=env,
                                        stdout=stream, stderr=subprocess.STDOUT, timeout=900)
            print(f'QUAKEPAK {name}: exit={result.returncode} log={log.relative_to(ROOT)}', flush=True)
            text = log.read_text()
            if name.startswith('independent-'):
                passed = ('-> QUAKEPAK PASS' in text and 'guest runner: PASS' in text and
                          'src=dpmi0300 ax=716c' in text and 'path="./id1/pak0.pak"' in text)
            else:
                # This is a file-open frontier, not a graphics/audio verdict.
                passed = (re.search(r'I21 .*ax=3d[0-9a-f]{2} .*path="\./id1/pak0\.pak".*cf=0', text, re.I)
                          is not None and 'couldn\'t load gfx.wad' not in text)
            if result.returncode or not passed:
                failed = True
                print(f'QUAKEPAK {name}: first failure: ' + next(
                    (line for line in text.splitlines() if 'QUAKEPAK FAIL' in line or
                     'unexpected:' in line or 'LeakSanitizer' in line), 'required pak-open evidence absent'), flush=True)
        return 1 if failed else 0
    finally:
        image.unlink(missing_ok=True)
        image.with_suffix('.SHA').unlink(missing_ok=True)


if __name__ == '__main__':
    raise SystemExit(main())
