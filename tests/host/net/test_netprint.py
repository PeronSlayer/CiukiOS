"""fx-netprint: network printing through the spooler, the provider, the kernel
router and SMB client, against the nw2 SMB server in process.

CIUKI_NETPRINT_BASELINE=<rev> additionally builds the fixture over that
revision's spooler/router/SMB/server sources without the provider and
requires every case to fail there (the regression evidence)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/netprint'
CASES = ('deliver', 'cancel', 'offline', 'server-down', 'credentials', 'worker-stop')
SERVER = ['apps/netshare/' + n + '.c' for n in (
    'config', 'secrets', 'locks', 'print', 'auth', 'server', 'metadata',
    'browser', 'election', 'registration', 'browse_client')] + [
    'third_party/bearssl/src/symcipher/des_ct.c',
    'third_party/bearssl/src/symcipher/des_ct_cbcenc.c',
    'third_party/bearssl/src/symcipher/des_support.c']
CLIENT = ['src/kernel/fs/network_provider.c', 'src/kernel/fs/network_smb.c', 'src/kernel/fs/vfs_network.c',
          'apps/files/smb_client.c', 'apps/libprint/print.c']
# Trees the fixture compiles from a baseline revision.
BASELINE = ('src/kernel/fs', 'apps/files', 'apps/libprint', 'apps/netshare')

def build(root, binary, *, old=False):
    sources = [str(root / s) for s in CLIENT + SERVER[:11]] + [str(ROOT / s) for s in SERVER[11:]]
    if not old:
        sources.append(str(root / 'apps/libprint/netprint.c'))
    command = ['clang', '-std=c17', '-DFS_HOST', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L',
               '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all', '-pthread', '-DCP_ROOT="srvspool"',
               *(['-DNETPRINT_OLD'] if old else []),
               '-I' + str(ROOT / 'src/kernel/include'),
               '-I' + str(ROOT / 'third_party/bearssl/src'), '-I' + str(ROOT / 'third_party/bearssl/inc'),
               *sources, str(root / 'tests/host/net/netprint_test.c'), '-o', str(binary)]
    print('COMMAND:', ' '.join(command), flush=True)
    subprocess.run(command, check=True)


def run_case(binary, case, directory):
    work = Path(directory) / case
    work.mkdir()
    return subprocess.run([str(binary), case], cwd=work, capture_output=True, text=True, timeout=120,
                          env=dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1')))


class NetprintTests(unittest.TestCase):
    def test_cases(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'netprint-test'
        build(ROOT, binary)
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            for case in CASES:
                with self.subTest(case=case):
                    result = run_case(binary, case, directory)
                    print(result.stdout + result.stderr, end='', flush=True)
                    self.assertEqual(result.returncode, 0)

    def test_target(self):
        """i686 compilation at the 4 KiB native frame limit; print.c must
        read the provider flag through a relocation (a weak default that
        the compiler folded to 0 would ignore the linked provider)."""
        out = OUT / 'target'
        out.mkdir(parents=True, exist_ok=True)
        sysroot = ROOT / 'build/tools/ciuki-sdk/sysroot/include'
        self.assertTrue((sysroot / 'reent.h').is_file(), 'prepared native SDK headers required')
        resource = Path(subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip()) / 'include'
        flags = ['--target=i686-unknown-elf', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx',
                 '-std=c17', '-O2', '-Wframe-larger-than=4096', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                 '-D__CIUKIOS__=1', '-D_DEFAULT_SOURCE=1', '-D__DYNAMIC_REENT__', '-nostdinc', '-isystem', str(resource),
                 '-I' + str(ROOT / 'sdk/sysroot-overlay/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                 '-I' + str(ROOT / 'src/kernel/include'), '-isystem', str(sysroot)]
        for source in ('apps/libprint/netprint.c', 'apps/libprint/print.c', 'apps/libprint/dialog.c',
                       'apps/printers/main.c', 'apps/printers/spool.c', 'apps/netshare/server.c', 'apps/files/smb_client.c'):
            command = ['clang', *flags, '-c', str(ROOT / source), '-o', str(out / (source.replace('/', '_') + '.o'))]
            print('COMMAND:', ' '.join(command), flush=True)
            subprocess.run(command, check=True)
        relocations = subprocess.check_output(['llvm-objdump', '-r', str(out / 'apps_libprint_print.c.o')], text=True)
        self.assertIn('cp_network_provider', relocations)
        print('PASS netprint i686 units compile within 4096-byte frames; print.c reads cp_network_provider by relocation', flush=True)

    def test_baseline_fails(self):
        revision = os.environ.get('CIUKI_NETPRINT_BASELINE')
        if not revision:
            self.skipTest('set CIUKI_NETPRINT_BASELINE to a revision without fx-netprint')
        OUT.mkdir(parents=True, exist_ok=True)
        # "provider absent": the whole baseline (weak ENETDOWN provider).
        # "old redirector": this provider over the baseline router, SMB
        # client and server. Cancel and offline are provider behaviour; the
        # printer wire protocol, implicit reconnection and printer
        # credentials need the redirector changes as well.
        for mode, current, failing in (('provider absent', (), CASES),
                                       ('old redirector', ('apps/libprint',), ('deliver', 'server-down', 'credentials'))):
            with tempfile.TemporaryDirectory(dir=OUT) as directory:
                old = Path(directory) / 'old'
                old.mkdir()
                archive = subprocess.run(['git', 'archive', revision, *BASELINE], cwd=ROOT, check=True, capture_output=True).stdout
                subprocess.run(['tar', '-x', '-C', str(old)], input=archive, check=True)
                for tree in current:
                    subprocess.run(['rm', '-rf', str(old / tree)], check=True)
                    subprocess.run(['cp', '-r', str(ROOT / tree), str(old / tree)], check=True)
                (old / 'third_party').symlink_to(ROOT / 'third_party')
                (old / 'tests/host/net').mkdir(parents=True)
                (old / 'tests/host/net/netprint_test.c').write_bytes((ROOT / 'tests/host/net/netprint_test.c').read_bytes())
                binary = Path(directory) / 'netprint-old'
                build(old, binary, old=not current)
                for case in failing:
                    with self.subTest(mode=mode, case=case):
                        result = run_case(binary, case, directory)
                        last = result.stderr.strip().splitlines()[-1:]
                        print(f'{mode}: {case} exit {result.returncode} {last[0] if last else ""}', flush=True)
                        self.assertNotEqual(result.returncode, 0)

if __name__ == '__main__':
    unittest.main()
