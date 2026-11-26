"""Permanent boot backing: real code, early use, failed and successful promotion."""
from pathlib import Path
import json
import runpy
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host'


def run(command):
    result = subprocess.run(list(map(str, command)), cwd=ROOT, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
    if result.returncode:
        print(result.stdout, end='')
        raise SystemExit(f'FAILED ({result.returncode}): {" ".join(map(str, command))}')
    return result.stdout


def main():
    main_source = (ROOT / 'src/kernel/core/main.c').read_text()
    main_source = main_source[main_source.index('void kmain('):]
    hooks = set(re.findall(r'int (\w+_reserve)\(void\);',
                           (ROOT / 'src/kernel/include/ciuki/boot_buffers.h').read_text()))
    table = main_source[main_source.index('residents[]'):main_source.index('};', main_source.index('residents[]'))]
    assert hooks == set(re.findall(r'{(\w+_reserve),', table))
    assert (main_source.index('kheap_init();') < main_source.index('residents[i].reserve()') <
            main_source.index('sched_init();') < main_source.index('sti();'))
    print(f'startup: {len(hooks)} reservations after heap, before scheduling/IRQs PASS', flush=True)
    OUT.mkdir(parents=True, exist_ok=True)
    flags = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
             '-pthread', '-D_POSIX_C_SOURCE=200809L', '-I', ROOT / 'src/kernel/include']
    with tempfile.TemporaryDirectory(prefix='bootmap2-', dir=OUT) as directory:
        for case in ('CONSOLE', 'BOOTLOG', 'BLACKBOX', 'SERIAL', 'BANDS'):
            command = flags + [f'-DTEST_{case}']
            if case in ('BOOTLOG', 'BLACKBOX'):
                command += ['-DFS_HOST', '-D_POSIX_C_SOURCE=200809L']
            command += ['tests/host/bootmap2_logs_test.c']
            if case == 'SERIAL':
                command += ['src/kernel/lib/fmt.c']
            if case == 'BANDS':
                command += ['src/kernel/vm/vga_presenter.c']
            binary = Path(directory) / case.lower()
            run(command + ['-o', binary])
            output = run([binary])
            print(f'{case}: {output.splitlines()[-1]}', flush=True)
        units = {'STORAGE': 'fs/mount', 'OWNER': 'fs/owner_system',
                 'AUDIO_VM': 'audio/vm_source', 'PNP': 'drivers/audiomore/pnp_port',
                 'LEASE': 'proc/lease_input', 'PAGEFILE': 'fs/mount',
                 'JOYSTICK': 'drivers/joystick_settings', 'MIDI': 'audio/midi_service',
                 'NETLOG': 'core/netlog', 'CDAUDIO': 'vm/dosvm_cdaudio',
                 'PROGRAM': 'vm/dosvm_programs', 'SELFTEST': 'probes/selftest',
                 'ATA': 'drivers/ata', 'DESKTOP_PROBE': 'probes/f2_probes_desktop',
                 'INSTALLER_PROBE': 'probes/f2_probes_desktop',
                 'FILE_PROBE': 'probes/f2_probes_files', 'TITLE_PROBE': 'probes/f3_probes_titles',
                 'REGISTRY': 'core/registry', 'REGISTRY_FIXTURE': 'probes/registry_probe',
                 'NEGATIVE_CACHE': 'proc/posixpath', 'PLAY': 'probes/play_observer',
                 'FAT_PROBE': 'probes/fat_probes', 'IMAGE_CACHE': 'proc/win32/imagecache',
                 'HARDWARE_STORAGE': 'core/hardware_check_storage', 'DEVICES': 'core/devices',
                 'ACTIVITY': 'proc/win32/syscall'}
        selectors = []
        with (ROOT / 'src/kernel/include/ciuki/cpu.h').open() as cpu_header:
            for line in cpu_header:
                if line.startswith('#define SEL_'):
                    _, name, value = line.split()
                    selectors.append(f'-D{name}={value}')
        for case, unit in units.items():
            binary = Path(directory) / case.lower()
            # Keep heap/stack ASan and UBSan on the full production unit.
            # Global registration would retain cold callback tables and their
            # unrelated hardware backends despite --gc-sections. Complete runtime
            # fixture suites retain their normal global instrumentation.
            command = flags + selectors + ['-mllvm', '-asan-globals=0', f'-DTEST_{case}', '-DNETLOG_HOST', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                               '-include', 'ciuki/abi.h', '-include', 'tests/host/bootmap2_cpu_shim.h',
                               '-I', 'src/kernel/drivers/audiomore/compat',
                               '-Wl,--wrap=calloc', 'tests/host/bootmap2_state_test.c',
                               f'src/kernel/{unit}.c', '-o', binary]
            run(command)
            print(f'{case}: {run([binary]).strip()}', flush=True)
    print('bootmap2: 31 production backing tests PASS')


def core():
    OUT.mkdir(parents=True, exist_ok=True)
    flags = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-I', ROOT / 'src/kernel/include']
    gc = ['-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections']
    with tempfile.TemporaryDirectory(prefix='bootmap2-core-', dir=OUT) as folder:
        folder = Path(folder)
        cases = {
            'sync': (['tests/host/kernel_sync_test.c', 'tests/host/entropy/unavailable_stub.c'], []),
            'devices': (['tests/host/devices_test.c', 'src/kernel/drivers/ac97_codec.c'], gc),
            'init': (['tests/host/runtime_init_test.c'], []),
            'ledger': (['tests/host/ledger_test.c'], gc),
            'ledger-strict': (['tests/host/ledger_test.c'], gc + ['-DCIUKI_LEDGER_STRICT']),
            'pmm-contig': (['tests/host/pmm_contig_test.c'], []),
        }
        for name, (sources, extra) in cases.items():
            binary = folder / name
            run(flags + extra + [ROOT / source for source in sources] + ['-o', binary])
            print(name + ': ' + run([binary]).splitlines()[-1], flush=True)
        # The ATA fixture includes optical read cases; these are synthetic host
        # filesystems, not a kernel or operating-system image build.
        run(['python3', '-B', 'scripts/test/iso_fixtures.py', '--out', OUT / 'optical', '--joliet'])
        sources = ['tests/host/ata_test.c', 'tests/host/ata_amd_oracle.c',
                   'tests/host/entropy/unavailable_stub.c']
        sources += ['src/kernel/fs/' + name + '.c' for name in (
            'partition', 'fs_port', 'blkreq', 'cache', 'fat', 'path', 'vfs', 'fs_ro',
            'iso9660', 'ntfs_fs', 'ntfs_ro', 'mount', 'pagefile')]
        sources += ['src/kernel/core/bootlog.c', 'src/kernel/probes/fat_probes.c',
                    'src/kernel/lib/sha256.c', 'src/kernel/lib/fmt.c']
        binary = folder / 'ata'
        run(flags + ['-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                     '-I', 'tests/host/ata_amd_linux', *sources, '-o', binary])
        print('ata: ' + run([binary]).splitlines()[-1], flush=True)
        for family in ('piix', 'via', 'sis', 'ali', 'nv', 'amd', 'amd-timing',
                       'amd-power', 'resources', 'transaction', 'power-device',
                       'addin-promise', 'addin-highpoint', 'addin-resources',
                       'addin-raid', 'addin-faults', 'addin-transactions'):
            print('ata ' + family + ': ' + run([binary, family]).splitlines()[-1], flush=True)
        binary = folder / 'cdaudio'
        run(flags + gc + ['-pthread', '-I', 'src/kernel/fs',
                         'tests/host/vm/cdaudio_test.c',
                         'src/kernel/vm/dosvm_mscdex.c',
                         'src/kernel/drivers/optical_cd.c',
                         'src/kernel/lib/fmt.c', '-o', binary])
        print('cdaudio: ' + run([binary]).splitlines()[-1], flush=True)
        binary = folder / 'play'
        run(flags + gc + ['tests/host/play_observer_test.c',
                         'src/kernel/lib/fmt.c', '-o', binary])
        for mode in ('trace', 'no-intro', 'forced', 'audio', 'audio-frontier',
                     'input', 'stop', 'identity', 'window', 'resident', 'off', 'budget'):
            run([binary, mode])
            print('play ' + mode + ': PASS', flush=True)
        binary = folder / 'play-lifetime'
        run(flags + gc + ['tests/host/proc/play_lifetime_test.c',
                         'tests/host/proc/signal_legacy.c',
                         'tests/host/proc/desktop_legacy.c',
                         'src/kernel/lib/fmt.c', '-o', binary])
        run([binary])
        print('play process lifetime: PASS', flush=True)
    print('bootmap2: full-instrumentation core regressions PASS')


def measure():
    """Compile only the touched units; the lead owns the complete kernel link."""
    OUT.mkdir(parents=True, exist_ok=True)
    baseline = 'e1bb10b45'  # fx-bootmap2 directive's integration head
    flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
    units = ['core/console', 'core/bootlog', 'core/blackbox', 'core/serial',
             'core/main', 'core/init', 'core/hardware_check', 'core/display_present', 'core/netlog',
             'drivers/joystick_settings', 'audio/midi_service',
             'vm/dosvm_cdaudio', 'vm/dosvm_programs', 'probes/selftest', 'drivers/ata',
             'probes/f2_probes_desktop', 'probes/f2_probes_files', 'probes/f3_probes_titles',
             'probes/f4_probes_media', 'core/registry', 'probes/registry_probe',
             'proc/posixpath', 'probes/play_observer', 'probes/fat_probes',
             'proc/win32/imagecache', 'core/hardware_check_storage', 'core/devices',
             'proc/win32/syscall', 'fs/mount', 'fs/owner_system',
             'audio/vm_source', 'proc/lease_input', 'drivers/audiomore/pnp_port']
    rows = []
    globals_by_unit = {}
    with tempfile.TemporaryDirectory(prefix='bootmap2-target-', dir=OUT) as directory:
        directory = Path(directory)
        for fragment in ('f5_restart_observer.inc', 'installer_probe.inc',
                         'installer_title_probe.inc', 'play_title_probe.inc'):
            (directory / fragment).write_text(run(['git', 'show', f'{baseline}:src/kernel/probes/{fragment}']))
        (directory / 'registry_before.c').write_text(run(['git', 'show', f'{baseline}:src/kernel/core/registry.c']))
        for unit in units:
            source = ROOT / f'src/kernel/{unit}.c'
            old = directory / f'{source.stem}_before.c'
            old.write_text(run(['git', 'show', f'{baseline}:{source.relative_to(ROOT)}']).replace('../core/registry.c', 'registry_before.c'))
            row = {'unit': unit}
            for name, path in [('before', old), ('after', source)]:
                obj = directory / f'{source.stem}_{name}.o'
                run(['clang', *flags, '-DCIUKI_BUILD_EPOCH=0LL',
                     '-I', ROOT / 'src/kernel/include', '-iquote', source.parent,
                     '-I', ROOT / 'src/kernel/drivers/audiomore/compat',
                     '-c', path, '-o', obj])
                sizes = {}
                for line in run(['llvm-size', '-A', obj]).splitlines():
                    parts = line.split()
                    if len(parts) >= 2:
                        for category in ('.bss', '.data', '.text', '.rodata'):
                            if parts[0] == category or parts[0].startswith(category + '.'):
                                sizes[category] = sizes.get(category, 0) + int(parts[1])
                row[name] = sizes
                if name == 'after':
                    globals_by_unit[unit] = {line.split()[-1] for line in run(['llvm-nm', '-g', '--defined-only', obj]).splitlines() if len(line.split()) >= 3}
                    assert 'play_runtime' not in run(['llvm-nm', '-u', obj]).split(), unit
            rows.append(row)
            delta = row['before'].get('.bss', 0) - row['after'].get('.bss', 0)
            print(f'{unit}: BSS {row["before"].get(".bss", 0)} -> {row["after"].get(".bss", 0)}; reduction={delta}', flush=True)
    duplicates = sorted(globals_by_unit['core/registry'] & globals_by_unit['probes/registry_probe'])
    if duplicates:
        raise SystemExit(f'registry twin defines duplicate globals: {duplicates}')
    print('registry/include-C twin nm: no duplicate external definitions')
    reduction = sum(r['before'].get('.bss', 0) - r['after'].get('.bss', 0) for r in rows)
    report = ROOT / 'build/codex/bootmap2-bss.json'
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps({'baseline': baseline, 'units': rows, 'bss_reduction': reduction,
                                 'registry_nm_duplicates': duplicates}, indent=2) + '\n')
    print(f'Total target BSS reduction: {reduction} bytes; full-link measurement belongs to the lead')


if __name__ == '__main__':
    if sys.argv[1:] == ['--core']:
        core()
    elif sys.argv[1:] == ['--measure']:
        measure()
    else:
        main()
