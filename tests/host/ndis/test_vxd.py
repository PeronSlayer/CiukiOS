"""fx-ndis round 33: Windows 9x network VxDs (LE) in the isolated NDIS host.

le.c/vxd.c under the sanitizers (model layout, fixups, DDB, link census,
refusals, a bounded mutation run), the converted model through the
production NT-image loader, the converted model executed as i386 code, and
the census of the Windows 98 SE VxDs when the owner's media are extracted
(ignored input, read-only; skipped otherwise)."""
import os
import signal
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT/'build/host/ndis'
WIN98SE = Path(os.environ.get('CIUKI_WIN98SE_VXDS', ROOT/'build/win98se/vxd'))
# The Windows 98 SE NIC VxDs: every .vxd/.386 an adapter INF of the media
# names in DeviceVxDs with DevLoader *ndis (protocols, clients and services
# excluded).
NICS = ('am1500t ce2ndis3 cendis cm2ndis3 cpqndis3 ctndw declan e100isa e30n3 e31n3 elnk16 elnkii elnkmc '
        'elpc3 epro hpeisa hpfend hpisa hpmca ibmfei ibmtok irmatrac mhzc92 ne100i nice octk32 otceth pe3ndis '
        'proteon setp3 smc80pc smc8100w smc8232w smc9000 spendis t20n3 t30n3 tctokch tlnk3 ubnei xpsndis').split()
SOURCES = ['sdk/pe/pe.c', 'sdk/win32/ldr/pe.c', 'tests/host/ndis/user_policy.c',
           'src/kernel/ndis/ntimage.c', 'src/kernel/ndis/exports.c', 'src/kernel/ndis/callback.c',
           'src/kernel/ndis/scan.c', 'src/kernel/ndis/flags.c', 'src/kernel/ndis/userhost.c',
           'src/kernel/ndis/nt_runtime.c', 'src/kernel/lib/sha256.c', 'src/kernel/ndis/le.c',
           'src/kernel/ndis/vxd.c', 'src/kernel/ndis/vxd_provider.c']


class VxdTests(unittest.TestCase):
    def test_native_system_vm(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for sanitizer in ('address,undefined', 'undefined'):
            binary = OUT/('system-vm-native-'+sanitizer.replace(',', '-'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-fsanitize='+sanitizer,
                            '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                            'src/kernel/ndis/system_vm.c', 'src/kernel/ndis/vxd_backend.c',
                            'src/kernel/ndis/vxd_provider.c', 'src/kernel/ndis/vxd.c',
                            'src/kernel/vm/v86.c', 'src/kernel/vm/dosvm_pic.c',
                            'tests/host/ndis/system_vm_native_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                           cwd=ROOT, check=True)
            subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_system_vm(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for sanitizer in ('address,undefined', 'undefined'):
            binary = OUT/('system-vm-'+sanitizer.replace(',', '-'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-fsanitize='+sanitizer,
                            '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                            'src/kernel/ndis/system_vm.c', 'src/kernel/ndis/vxd_backend.c',
                            'src/kernel/ndis/vxd_provider.c', 'src/kernel/ndis/vxd.c',
                            'src/kernel/vm/v86.c', 'src/kernel/vm/dosvm_pic.c',
                            'tests/host/ndis/system_vm_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                           cwd=ROOT, check=True)
            subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_native_register_service_boundary(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'vxd-provider-kernel'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/vxd_provider_kernel_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                       env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_native_card_service_memory(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'card-services-native'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/card_services_native_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                       env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_card_service_packets(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for sanitizer in ('address,undefined', 'undefined'):
            binary = OUT/('card-services-'+sanitizer.replace(',', '-'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-fsanitize='+sanitizer,
                            '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                            'src/kernel/ndis/card_services.c', 'src/kernel/ndis/vxd_backend.c',
                            'tests/host/ndis/card_services_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                           cwd=ROOT, check=True)
            subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_owner_backends(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for sanitizer in ('address,undefined', 'undefined'):
            binary = OUT/('vxd-backend-'+sanitizer.replace(',', '-'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-fsanitize='+sanitizer,
                            '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                            'src/kernel/ndis/vxd.c', 'src/kernel/ndis/vxd_provider.c',
                            'src/kernel/ndis/vxd_backend.c', 'src/kernel/vm/dosvm_pic.c',
                            'tests/host/ndis/vxd_backend_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                           cwd=ROOT, check=True)
            subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_graph_control_and_data(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for sanitizer in ('address,undefined', 'undefined'):
            binary = OUT/('vxd-graph-'+sanitizer.replace(',', '-'))
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DW32_HOST_MODEL', '-DCIUKI_NDIS_HOST_MODEL', '-ffunction-sections', '-fdata-sections',
                            '-fsanitize='+sanitizer, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                            '-Isdk/win32/include', *SOURCES, 'tests/host/ndis/vxd_graph_test.c',
                            '-Wl,--gc-sections', '-o', str(binary)], cwd=ROOT, check=True)
            subprocess.run([binary], cwd=ROOT, check=True, timeout=30,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def build_run(self, sanitizer, name):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/name
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-DCIUKI_NDIS_HOST_MODEL', '-ffunction-sections',
                        '-fdata-sections', '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', '-Isdk/win32/include',
                        *SOURCES, 'tests/host/ndis/vxd_test.c', '-Wl,--gc-sections', '-o', str(binary)],
                       cwd=ROOT, check=True)
        args = [str(binary)]
        census = WIN98SE.is_dir() and any(WIN98SE.glob('*.vxd'))
        if census:
            listing = OUT/'vxd-nics.txt'
            listing.write_text('\n'.join(NICS)+'\n')
            args += [str(WIN98SE), str(listing), str(OUT/(name+'-census.log'))]
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        pack = Path(env.get('CIUKI_DRIVER_PACK', ROOT/'third_party/Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)')).resolve()   # a worktree's pack is a symlink
        if (pack/'Driver').is_dir():
            env['CIUKI_DRIVER_PACK'] = str(pack)
            env['CIUKI_VXD_PACK_LOG'] = str(OUT/(name+'-pack.log'))
        else:
            env.pop('CIUKI_DRIVER_PACK', None)
        result = subprocess.run(args, cwd=ROOT, text=True, capture_output=True, timeout=600, env=env)
        self.assertEqual(result.returncode, 0, result.stdout[-4000:]+result.stderr[-4000:])
        for line in ('PASS round 33 LE model layout, fixups, DDB and link census', 'PASS round 33 LE refusals',
                     'PASS round 33 LE fuzz model', 'PASS round 33 converted VxD through the production NT-image loader',
                     'PASS round 33 LE VxD loader'):
            self.assertIn(line, result.stdout)
        if census:
            self.assertIn('PASS round 33 Windows 98 SE VxDs', result.stdout)
        if 'CIUKI_VXD_PACK_LOG' in env:
            self.assertIn('PASS round 33 driver pack VxDs', result.stdout)
        print(result.stdout.strip())

    def test_original_windows98_vxds(self):
        if not WIN98SE.is_dir() or not any(WIN98SE.glob('*.vxd')):
            self.skipTest('Windows 98 SE VxDs absent from build/win98se/vxd; extract the owner media there or set CIUKI_WIN98SE_VXDS')
        self.build_run('undefined', 'vxd-original')

    def test_le_vxd_address_undefined_leak(self):
        self.build_run('address,undefined', 'vxd-asan')

    def test_le_vxd_undefined(self):
        self.build_run('undefined', 'vxd-ubsan')

    def test_windows98_vxd_adapter_inf(self):
        """The Control Panel's importer: a Windows 98 INF whose DeviceVxDs driver is an LE VxD."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'vxd-package'
        extra = ['src/kernel/ndis/isa_cm.c'] if (ROOT/'src/kernel/ndis/isa_cm.c').exists() else []
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c', *extra,
                        'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c', 'src/kernel/ndis/le.c',
                        'src/kernel/ndis/vxd.c', 'src/kernel/ndis/scan.c', 'src/kernel/ndis/exports.c',
                        'tests/host/ndis/vxd_package_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        args = [str(binary)]
        original = WIN98SE/'elnkii.vxd'
        if original.exists():
            args.append(str(original))
        result = subprocess.run(args, cwd=ROOT, text=True, capture_output=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS round 33 Windows 98 VxD adapter INF', result.stdout)
        print(result.stdout.strip())

    def test_i386_converted_vxd_executes(self):
        """The converted model as i386 code: Sys_Dynamic_Device_Init through Control_Proc, the inline
        NdisGetVersion, VxDJmp thunks into a stdcall export and a cdecl return, the DriverUnload exit,
        an unserved link trapping, a failing init."""
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-m32', '-march=pentiumpro', '-std=c17', '-O1', '-g',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fno-pie', '-no-pie',
                        '-mno-sse', '-mno-sse2', '-mno-mmx', '-Wall', '-Wextra', '-Werror',
                        '-I.', '-Isrc/kernel/include', 'src/kernel/ndis/le.c', 'src/kernel/ndis/vxd.c', 'src/kernel/ndis/scan.c',
                        'tests/host/ndis/vxd_exec_test.c', '-o', str(OUT/'vxd-exec-i386')], cwd=ROOT, check=True)
        result = subprocess.run([OUT/'vxd-exec-i386'], cwd=ROOT, text=True, capture_output=True, timeout=30)
        if result.returncode == -signal.SIGSYS:
            self.skipTest('sandbox blocks i386 syscalls; compiled, no i386 runtime evidence')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS round 33 i386 converted VxD', result.stdout)
        print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main()
