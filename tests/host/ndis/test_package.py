"""f6-07 synthetic local pack import and production target compilation."""
import os
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/package'

class PackageTests(unittest.TestCase):
    def test_machine_locale_strings_and_staged_identity(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'inf-locales'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'apps/control/driver_pack_io.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', 'tests/host/ndis/inf_locale_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            subprocess.run([binary, temp], cwd=ROOT, check=True, env=dict(os.environ), timeout=60)

    def test_coinstallers(self):
        """Round 13: DDInstall.CoInstallers helper records (NDP v7), capture application, staged comparison."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'coinstallers'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'tests/host/ndis/coinstaller_test.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:]+result.stderr[-4000:])
        self.assertIn('PASS fx-ndis round 13 co-installer', result.stdout)

    def test_bounded_source_streams(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'source-streams'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', 'tests/host/ndis/pack_stream_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True, env=dict(os.environ), timeout=60)

    def test_inf_operations(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'inf-operations'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'tests/host/ndis/inf_operations_test.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True, env=dict(os.environ), timeout=60)

    def bus_inf_binary(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'bus-inf'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'tests/host/ndis/bus_inf_test.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', '-o', str(binary)], cwd=ROOT, check=True)
        return binary

    def test_bus_packages(self):
        """Round 26 (lead decision 3): WDM bus packages and the NDIS package of a bus driver's child device."""
        result = subprocess.run([self.bus_inf_binary()], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:]+result.stderr[-4000:])
        self.assertIn('PASS fx-ndis round 26 bus packages', result.stdout)
        # Round 30 (Intel ANS stage (b)): NetTrans and virtual components by component ID, NetCfg binding.
        self.assertIn('PASS fx-ndis round 30 components', result.stdout)
        # Round 32: NetClient and NetService components, Windows 98-only components refused naming their VxD.
        self.assertIn('PASS fx-ndis round 32 client and service components', result.stdout)
        self.assertIn('PASS fx-ndis round 32 bus package on a devnode', result.stdout)

    def test_win98se_component_infs(self):
        """Round 32: Windows 98 SE's own NetClient/NetService/NetTrans INFs (ignored input, read only, skipped without it)."""
        folder = Path(os.environ.get('CIUKI_WIN98SE_INF', '/home/peronslayer/Desktop/CiukiOS/build/win98se/inf'))
        if not (folder / 'netcli.inf').is_file():
            self.skipTest('Windows 98 SE INFs not present')
        result = subprocess.run([self.bus_inf_binary(), '--win98se', str(folder)], cwd=ROOT, capture_output=True, text=True,
                                timeout=120, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:]+result.stderr[-4000:])
        self.assertIn('PASS fx-ndis round 32 Windows 98 SE components', result.stdout)
        print(result.stdout.strip())

    def test_pack_bus_packages(self):
        """Round 26: the owner's pack nvnetbus.inf / nvenetfd.inf (read-only, skipped without it)."""
        pack = Path(os.environ.get('CIUKI_DRIVER_PACK',
                    ROOT / 'third_party/Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)')).resolve()   # a worktree's pack is a symlink; the pack reader refuses linked roots
        if not (pack / 'UIU' / 'nvnetbus.inf').is_file():
            self.skipTest('owner driver pack not present')
        result = subprocess.run([self.bus_inf_binary(), str(pack / 'UIU')], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:]+result.stderr[-4000:])
        self.assertIn('PASS fx-ndis round 26 pack bus packages', result.stdout)
        print(result.stdout.strip())

    def test_pack_windows98_selection(self):
        """Round 17: Windows 98 install preference and NT fallback on the owner's pack INFs (read-only, skipped without it)."""
        pack = Path(os.environ.get('CIUKI_DRIVER_PACK',
                    ROOT / 'third_party/Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)')).resolve()   # a worktree's pack is a symlink; the pack reader refuses linked roots
        if not (pack / 'added').is_dir():
            self.skipTest('owner driver pack not present')
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'pack-selection'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'apps/control/driver_pack_io.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', 'tests/host/ndis/pack_selection_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            result = subprocess.run([binary, str(pack), temp], cwd=ROOT, capture_output=True, text=True, timeout=300,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:]+result.stderr[-4000:])
        self.assertIn('PASS fx-ndis round 17 pack selection', result.stdout)

    def test_setup_files(self):
        """Round 11: DIRIDs, VS_FIXEDFILEINFO and CopyFiles/DelFiles decisions (setup_files.c)."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'setup-files'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/setup_files_test.c',
                        'src/kernel/ndis/setup_files.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS setup files', result.stdout)

    def test_lossless_inf_encodings(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'inf-encodings'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'tests/host/ndis/inf_encoding_test.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True, env=dict(os.environ), timeout=60)

    def test_parser_allocation_failures(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'parser-allocations'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/parser_allocation_test.c',
                        'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c', '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True)

    def test_installed_kernel_gate_undefined(self):
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/package_kernel.c', 'src/kernel/ndis/package.c', 'src/kernel/ndis/reg_effects.c', 'src/kernel/ndis/isa_cm.c',
                        'src/kernel/lib/sha256.c', 'tests/host/ndis/package_gate_test.c',
                        '-o', str(OUT/'gate')], cwd=ROOT, check=True)
        r = subprocess.run([OUT/'gate'], cwd=ROOT, text=True, capture_output=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout+r.stderr)
        self.assertIn('PASS installed NDIS gate:', r.stdout)
        print(r.stdout.strip())

    def test_native_control_sources_compile_with_installed_sdk(self):
        sdk = Path(os.environ.get('CIUKI_SDK_ROOT', ROOT/'build/tools/ciuki-sdk'))
        if not (sdk/'manifest.json').exists():
            self.skipTest('set CIUKI_SDK_ROOT to an installed read-only SDK')
        manifest = json.loads((sdk/'manifest.json').read_text())
        clang = manifest['tools']['clang']['path']
        resource = subprocess.check_output([clang, '-print-resource-dir'], text=True).strip()
        out = OUT/'target'; out.mkdir(parents=True, exist_ok=True)
        current = out/'include/ciuki'; current.mkdir(parents=True, exist_ok=True)
        (current/'abi.h').write_bytes((ROOT/'src/kernel/include/ciuki/abi.h').read_bytes())
        for source in ('apps/control/main.c', 'apps/control/app.c', 'apps/control/driver_pack_ui.c',
                       'apps/control/driver_pack.c', 'apps/control/driver_pack_io.c',
                       'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c',
                       'apps/registry/driver_pack.c', 'apps/registry/driver_pack_checkpoint.c', 'apps/registry/driver_pack_capture.c', 'apps/registry/broker.c',
                       'apps/registry/kernel_adapter.c',
                       'apps/registry/main.c',
                       'apps/registry/server.c', 'apps/accounts/kernel_sys_ciuki.c', 'apps/w32srv/registry.c',
                       'apps/w32srv/storage.c', 'src/kernel/ndis/reg_effects.c'):
            subprocess.run([clang, *manifest['flags'], '--sysroot='+str(sdk/'sysroot'),
                            '-nostdinc', '-isystem', str(sdk/'sysroot/include'),
                            '-isystem', resource+'/include', '-DDP_NATIVE_VFS',
                            # Compile this head's declarations with the local
                            # read-only toolchain; its sysroot can be older.
                            '-I', str(out/'include'),
                            '-D_POSIX_C_SOURCE=200809L',
                            '-I', str(ROOT/'sdk/sysroot-overlay/include'),
                            # as apps/desktop/build_desktop.py: kernel headers after the SDK's (G30b system_settings.h)
                            '-I', str(ROOT/'apps/desktop'), '-I', str(ROOT/'sdk/win32/include'),
                            '-idirafter', str(ROOT/'src/kernel/include'),
                            '-c', source, '-o', str(out/(source.replace('/', '_').replace('.c', '.o')))],
                           cwd=ROOT, check=True)

    def packages(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = ['apps/control/driver_pack.c', 'apps/control/driver_pack_io.c',
                   'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c',
                   'tests/host/ndis/package_test.c']
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
                   '-I.', '-Isrc/kernel/include', *sources, '-o', str(OUT/'packages')]
        subprocess.run(command, cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            r = subprocess.run([OUT/'packages', temp], cwd=ROOT, text=True,
                               capture_output=True, timeout=60,
                               env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
            self.assertEqual(r.returncode, 0, r.stdout+r.stderr)
            self.assertIn('PASS driver packs:', r.stdout)
            print(r.stdout.strip())

    def test_packages_under_address_undefined_and_leak_sanitizers(self):
        self.packages('address,undefined')

    def test_packages_under_undefined_sanitizer(self):
        self.packages('undefined')
