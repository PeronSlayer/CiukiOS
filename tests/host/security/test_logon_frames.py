"""fx-logoncursor: system scenes use the production desktop renderer."""
import os
import runpy
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
SOURCES = ('tests/host/security/logon_frame_test.c', 'apps/logon/frame.c', 'apps/logon/ui.c',
           'apps/logon/logon_proto.c', 'apps/logon/render_hooks.c', 'apps/libdeskui/screen.c', 'apps/libdeskui/draw.c',
           # fx-cursors: the compositor decodes .cur/.ani pointers (pointer_image.h)
           # with the libdeskui ICO/CUR decoder, as libdeskui.a links it.
           'apps/libdeskui/keymap.c', 'apps/libdeskui/iconx.c', 'apps/desktop/compositor.c', 'apps/desktop/protocol.c',
           'apps/desktop/theme.c', 'apps/desktop/firstboot.c')


class LogonFrameTests(unittest.TestCase):
    def test_native_loop(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'native-loop'
        sources = ['tests/host/security/logon_native_loop_test.c',
                   *(s for s in SOURCES if not s.startswith('tests/'))]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'), '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True)

    def test_syscall_dispatch(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'pointer-dispatch'
        subprocess.run(['clang', '-std=c17', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        '-flto', '-fuse-ld=lld', '-mllvm', '-inline-threshold=10000',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/security/pointer_dispatch_test.c'), '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True)

    def test_i686(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        sdk = ROOT / 'build/tools/ciuki-sdk'
        cc = sdk / 'bin/ciuki-cc'
        self.assertTrue(cc.is_file(), 'prepared SDK required; no image build is performed')
        include = out / 'include/ciuki'
        include.mkdir(parents=True, exist_ok=True)
        (include / 'abi.h').write_bytes((ROOT / 'src/kernel/include/ciuki/abi.h').read_bytes())
        flags = ['-O2', '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections',
                 '-I', str(include.parent), '-I', str(ROOT / 'sdk/sysroot-overlay/include'),
                 '-I', str(ROOT / 'sdk/libreg/include'), '-I', str(ROOT / 'sdk/private'),
                 '-idirafter' + str(ROOT / 'src/kernel/include')]
        for source in ('apps/desktop/desktop.c', 'apps/desktop/input.c', 'apps/desktop/firstboot_native.c',
                       'apps/desktop/compositor.c'):
            subprocess.run([str(cc), *flags, '-c', str(ROOT / source), '-o',
                            str(out / (Path(source).stem + '.o'))], check=True)
        sources = ['apps/logon/ui_main.c', 'apps/logon/client_ciuki.c',
                   *(s for s in SOURCES if not s.startswith('tests/') and s != 'apps/desktop/firstboot.c')]
        subprocess.run([str(cc), *flags, *(str(ROOT / s) for s in sources), '-Wl,--gc-sections',
                        '-o', str(out / 'logon-ui')], check=True)
        # A static link can succeed with unresolved weak shell hooks. Shipped
        # LOGON_UI must satisfy the same strict ELF check as the app builder.
        checker = runpy.run_path(str(ROOT / 'sdk/tests/check_sdk.py'))
        checker['inspect'](out / 'logon-ui')
        self.assertEqual(subprocess.check_output(['nm', '-u', str(out / 'logon-ui')], text=True).strip(), '')
        # Reused compositor embeds upstream region code with internal linkage.
        # Neither it nor any new toolkit definition may collide with the SDK.
        def exports(path):
            lines = subprocess.check_output(['nm', '-g', '--defined-only', str(path)], text=True).splitlines()
            return {line.split()[-1] for line in lines if len(line.split()) >= 3}
        symbols = exports(out / 'compositor.o')
        self.assertFalse(any(s.startswith('pixman_region') for s in symbols))
        # fx-l10n: the header-only intl runtime (sdk/libciuki/intl_runtime.h)
        # defines weak symbols on purpose; a weak definition yields to the
        # SDK's and cannot collide, so only strong definitions are compared.
        weak = {line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-g', '--defined-only', str(out / 'compositor.o')], text=True).splitlines()
                if len(line.split()) >= 3 and line.split()[-2] in ('W', 'V')}
        sdk_symbols = set().union(*(exports(p) for p in (sdk / 'sysroot/lib').glob('*.a')))
        self.assertFalse((symbols - weak) & sdk_symbols, sorted((symbols - weak) & sdk_symbols))
        kernel_flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        for source in ('grants', 'syscalls_file'):
            subprocess.run(['clang', *kernel_flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                            str(ROOT / f'src/kernel/proc/{source}.c'), '-o', str(out / (source + '.o'))], check=True)
        print('i686 logon link, desktop/input/firstboot/grants compilation and nm symbol audit PASS')

    def test_shared_frames(self):
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'frames'
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                   '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                   *(str(ROOT / source) for source in SOURCES),
                   str(ROOT / 'tests/host/security/trusted_render_grant.c'), '-pthread', '-o', str(program)]
        subprocess.run(command, check=True)
        subprocess.run([str(program)], check=True, env=dict(os.environ))

    def test_latency(self):
        """fx-logon-latency: settle re-query, hover/typing damage-only redraw,
        static-layer cache invalidation and the T23 first-frame cost bound."""
        out = ROOT / 'build/host/security/logon_frames'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'latency'
        sources = ['tests/host/security/logon_latency_test.c', *(s for s in SOURCES if not s.startswith('tests/'))]
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        *(str(ROOT / s) for s in sources), '-pthread', '-o', str(program)], check=True)
        subprocess.run([str(program)], check=True)


if __name__ == '__main__':
    unittest.main()
