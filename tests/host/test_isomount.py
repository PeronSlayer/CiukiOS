"""fx-isomount: authored media, real file provider and production native/Win32 paths."""
from pathlib import Path
import ast
import os
import importlib.util
import json
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ImageMountTests(unittest.TestCase):
    def test_native_entrypoints_compile(self):
        sdk=Path(os.environ.get('CIUKI_TEST_SDK',ROOT/'build/tools/ciuki-sdk'))
        if not (sdk/'manifest.json').is_file(): self.skipTest('installed Ciuki SDK absent; set CIUKI_TEST_SDK')
        manifest=json.loads((sdk/'manifest.json').read_text())
        clang=manifest['tools']['clang']['path']
        resource=subprocess.check_output([clang,'-print-resource-dir'],text=True).strip()
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='isomount-native-',dir=parent) as scratch:
            out=Path(scratch); include=out/'include/ciuki'; include.mkdir(parents=True)
            (include/'abi.h').symlink_to(ROOT/'src/kernel/include/ciuki/abi.h')
            for index,unit in enumerate(('apps/files/files.c','apps/terminal/diskcmds_native.c')):
                subprocess.run([clang,*manifest['flags'],'-nostdinc','-I'+str(out/'include'),
                    '-isystem',str(sdk/'sysroot/include'),'-isystem',resource+'/include',
                    '-O2','-Wall','-Wextra','-Werror','-c',unit,'-o',str(out/f'{index}.o')],cwd=ROOT,check=True)
        print('PASS native i686 entry points: Files CLI/devctl and Terminal native media adapter')

    def test_i686_kernel_units_compile(self):
        # Read the canonical flags without executing the image builder.
        tree=ast.parse((ROOT/'scripts/build_kernel.py').read_text())
        values={'ROOT':ROOT}
        for node in tree.body:
            if isinstance(node,ast.Assign) and len(node.targets)==1 and isinstance(node.targets[0],ast.Name):
                name=node.targets[0].id
                if name in ('KERNEL_FRAME_LIMIT','CFLAGS'):
                    values[name]=eval(compile(ast.Expression(node.value),'build flags','eval'),{'__builtins__':{}},values)
        parent=ROOT/'build/host'; parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='isomount-i686-',dir=parent) as scratch:
            units=['drivers/isomount.c','drivers/optical.c','drivers/media_dev.c','fs/mount.c','fs/vfs.c',
                   'fs/network_provider.c','proc/posixpath.c','proc/security.c','proc/win32/files.c','vm/dos_file_vm.c']
            for index,unit in enumerate(units):
                subprocess.run(['clang',*values['CFLAGS'],'-Isrc/kernel/include','-c','src/kernel/'+unit,
                                '-o',str(Path(scratch)/f'{index}.o')],cwd=ROOT,check=True)
        print('PASS i686: ten kernel units, canonical compiler flags and 4096-byte frame gate')

    def test_files_controller(self):
        spec = importlib.util.spec_from_file_location('isomount_deskui', ROOT / 'tests/host/desktop/test_deskui.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.DeskuiTests.setUpClass()
        with tempfile.TemporaryDirectory(prefix='files-isomount-', dir=module.DeskuiTests.parent) as scratch:
            out=Path(scratch)
            include=out/'include/ciuki'; include.mkdir(parents=True)
            for name in ('channel.h','surface.h'):
                shutil.copy2(ROOT/'sdk/sysroot-overlay/include/ciuki'/name,include/name)
            sources=['tests/host/desktop/files_isomount_test.c','tests/host/desktop/fake_vfs.c',
                     'apps/files/app.c','apps/files/model.c','apps/files/transfer.c',
                     'apps/desktop/settings.c',*module.TOOLKIT]
            binary=out/'files-isomount'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-D_POSIX_C_SOURCE=200809L','-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
                '-pthread','-Iapps/libdeskui','-Iapps/files','-I'+str(out/'include'),'-Isrc/kernel/include',
                *module.ICONS.defines(),*sources,'-o',str(binary)],cwd=ROOT,check=True)
            result=subprocess.run([binary],cwd=ROOT,capture_output=True,text=True,timeout=60)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('PASS Files ISO:',result.stdout)
            print(result.stdout,end='')

    def test_device_and_frontends(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='isomount-', dir=parent) as scratch:
            out = Path(scratch)
            source = out / 'source'
            source.mkdir()
            (source / 'HELLO.TXT').write_bytes(b'hello mounted ISO\n')
            (source / 'AUTORUN.INF').write_bytes(b'[autorun]\nopen=SETUP.EXE\nlabel=Mounted fixture\n')
            (source / 'SETUP.EXE').write_bytes(b'authored placeholder; never executed\n')
            subprocess.run(['python3', 'scripts/test/iso_fixtures.py', '--source', str(source),
                            '--out', str(out / 'iso'), '--joliet'], cwd=ROOT, check=True, capture_output=True)
            fat = out / 'source-fat.img'
            with fat.open('wb') as stream:
                stream.truncate(32 * 1024 * 1024)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '16', str(fat)], check=True, capture_output=True)
            ntfs=out/'source-ntfs.img'
            exfat=out/'source-exfat.img'
            for path,command in ((ntfs,['mkntfs','-F','-q','-T','-s','512','-c','4096']),
                                 (exfat,['mkfs.exfat','-q'])):
                with path.open('wb') as stream: stream.truncate(32*1024*1024)
                subprocess.run([*command,str(path)],check=True,capture_output=True)
            subprocess.run(['ntfscp','-q',str(ntfs),str(out/'iso/fixture.iso'),'disc.iso'],check=True,capture_output=True)
            exfat_objects=subprocess.check_output(['bash','src/kernel/fs/exfat/host_objects.sh'],cwd=ROOT,text=True).splitlines()
            sources = ['tests/host/fs/test_isomount.c', 'tests/host/proc/signal_legacy.c',
                       'tests/host/proc/desktop_legacy.c', 'src/kernel/drivers/isomount.c', 'src/kernel/drivers/optical.c',
                       'src/kernel/fs/mount.c', 'src/kernel/fs/partition.c',
                       'src/kernel/drivers/blkpart.c', 'src/kernel/fs/ntfs_fs.c', 'src/kernel/fs/ntfs_ro.c',
                       'src/kernel/fs/network_provider.c',
                       'src/kernel/fs/fs_port.c', 'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c',
                       'src/kernel/fs/path.c', 'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c',
                       'src/kernel/fs/fs_ro.c', 'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
                       'src/kernel/fs/security_policy.c',
                       'src/kernel/fs/owner_wire.c',
                       'src/kernel/probes/f2_probes_files.c']
            # Compile the exact production sweep, with only its devctl boundary
            # redirected to the real host kernel dispatcher.
            desktop=(ROOT/'apps/desktop/desktop.c').read_text()
            start=desktop.index('        for (unsigned i=3;ok && i<26;i++) {',desktop.index('static void *media_run'))
            end=desktop.index('        for (unsigned i=0;ok && i<4;i++) {',start)
            (out/'desktop_volume_sweep.h').write_text(
                'static int desktop_volume_sweep(int fd,struct ciuki_media_volume volumes[26]) { int ok=1;\n'
                +desktop[start:end]+'return ok; }\n')
            binary = out / 'isomount'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-Wl,--wrap=storage_get', '-Wl,--wrap=task_create_kernel',
                            '-Wl,--wrap=np_mapped_drive_mask', '-Wl,--wrap=np_with_mapped_drive_mask',
                            '-Wl,--wrap=fs_ro_check', '-Wl,--wrap=fs_ro_read', '-Wl,--wrap=fs_ro_unmount', '-Wl,--wrap=cache_reserve', '-Wl,--wrap=cache_reserve_ordered',
                            '-DFS_HOST', '-DCIUKI_OPTICAL_HOST_LIFECYCLE', '-DNATIVE_DISK_TEST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-I'+str(out), '-Isrc/kernel/include', '-Isrc/kernel/fs', *sources, *exfat_objects, '-o', str(binary)],
                           cwd=ROOT, check=True)
            env=dict(os.environ,CIUKI_TEST_MEDIA_SNAPSHOT=str(out/'media-snapshots.bin'))
            result = subprocess.run([binary, fat, out / 'iso/fixture.iso', ntfs, exfat], cwd=ROOT, env=env,
                                    capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')
            subprocess.run(['python3','-B','tests/host/desktop/test_autoplay.py'],cwd=ROOT,env=env,check=True)


if __name__ == '__main__':
    unittest.main()
