"""fx-cxsmb: native password sheet and shared LPT capture store. No guest."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT))
from tests.host.desktop.test_deskui import TOOLKIT
from tests.host.desktop import frame_review

OUT = ROOT / 'build/host/cxsmb'


class NetworkPasswordTests(unittest.TestCase):
    def test_target_frontends(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sysroot = ROOT/'build/tools/ciuki-sdk/sysroot/include'
        self.assertTrue((sysroot/'reent.h').is_file(), 'prepared SDK headers required')
        resource = Path(subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip())/'include'
        flags = ['--target=i686-unknown-elf', '-march=pentiumpro', '-mno-sse', '-mno-sse2', '-mno-mmx',
                 '-std=c17', '-O2', '-Wframe-larger-than=4096', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
                 '-D__CIUKIOS__=1', '-D_DEFAULT_SOURCE=1', '-D__DYNAMIC_REENT__', '-nostdinc', '-isystem', str(resource),
                 '-I'+str(ROOT/'sdk/sysroot-overlay/include'), '-I'+str(ROOT/'sdk/win32/include'),
                 '-I'+str(ROOT/'src/kernel/include'), '-isystem', str(sysroot)]
        for source in ('apps/libdeskui/dialog.c', 'apps/terminal/network.c', 'apps/terminal/admin_users.c'):
            command = ['clang', *flags, '-c', str(ROOT/source), '-o', str(OUT/(Path(source).stem+'.o'))]
            print('COMMAND:', ' '.join(command), flush=True)
            subprocess.run(command, check=True)
        peflags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin',
                   '-fno-stack-protector', '-O1', '-Wall', '-Wextra', '-Werror',
                   '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include')]
        subprocess.run(['clang', *peflags, '-c', str(ROOT/'sdk/win32/kernel32/files.c'), '-o', str(OUT/'files.obj')], check=True)
        from scripts.win32 import mpr
        self.assertEqual(mpr.build(OUT/'mpr-pe', 0x73000000, peflags)['name'], 'mpr.dll')

    def test_capture_store(self):
        OUT.mkdir(parents=True, exist_ok=True)
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                   '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-I'+str(ROOT/'src/kernel/include'),
                   *[str(ROOT/p) for p in ('tests/host/net/capture_store_test.c', 'apps/libprint/print.c', 'apps/libprint/render.c')],
                   '-o', str(OUT/'capture-store')]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as scratch:
            subprocess.run([OUT/'capture-store', Path(scratch)/'spool'], check=True, timeout=60,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))

    def test_native_password_dialog(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = ['tests/host/net/network_dialog_test.c', *TOOLKIT]
        command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-DDU_NETWORK_PASSWORD',
                   '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all', '-pthread', '-Wl,--wrap=open',
                   '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                   '-I'+str(ROOT/'src/kernel/include'), '-I'+str(ROOT/'apps/libdeskui'),
                   *[str(ROOT/p) for p in sources], '-o', str(OUT/'native-password')]
        print('COMMAND:', ' '.join(command), flush=True)
        subprocess.run(command, check=True)
        from scripts import l10n
        cfg=l10n.load_config(ROOT)
        errors, _, entries=l10n.check_domain(ROOT,cfg,'libdeskui','it')
        self.assertFalse(errors,errors)
        locale=OUT/'locale/it/LC_MESSAGES'
        locale.mkdir(parents=True,exist_ok=True)
        (locale/'libdeskui.mo').write_bytes(l10n.mo_bytes(l10n.header_text('libdeskui','it',cfg['languages']['it']['plural_forms']),entries))
        digests = {}
        results=[]
        for language in ('en','it'):
            folder=OUT/language
            folder.mkdir(exist_ok=True)
            result = subprocess.run([OUT/'native-password', folder], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1',LC_ALL=language,
                                             CIUKI_LOCALE_DIR=str(OUT/'locale')), timeout=60)
            print(language,result.stdout+result.stderr, end='', flush=True)
            results.append(result.returncode)
            for name in ('native-password', 'native-password-retry'):
                path=folder/(name+'.xrgb')
                if path.exists():
                    data=path.read_bytes();key=name+('-it' if language=='it' else '')
                    frame_review.capture(key,data,800,600);digests[key]=hashlib.sha256(data).hexdigest()
            self.assertEqual((folder/'native-password.xrgb').read_bytes(),(folder/'native-password-mask-equivalent.xrgb').read_bytes())
        self.assertEqual(results,[0,0])
        self.assertEqual(digests, json.loads((ROOT/'tests/host/net/cxsmb-goldens.json').read_text()))


if __name__ == '__main__':
    unittest.main()
