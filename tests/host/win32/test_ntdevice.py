"""fx-safedisc round 4 (path B): kernel32's \\\\.\\Secdrv service and NT SCSI pass-through (ntdevice.c through
files.c) over a model of the native calls, i686 (-m32), ASan/UBSan/LSan."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class Kernel32NtDeviceTests(unittest.TestCase):
    def test_device_native_status_translation(self):
        """H0 executes NTDLL's exported status conversion for optical failures."""
        out=ROOT/'build/host/win32/ntdevice';out.mkdir(parents=True,exist_ok=True)
        program=out/'rtl-status'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/ntdevice_status_test.c'),str(ROOT/'sdk/win32/ntdll/rtl.c'),
            '-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,env=os.environ)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS R25 RtlNtStatusToDosError optical statuses',result.stdout)

    def test_device_completion_status_decoding(self):
        """H0 checks the production shared decoder used when npipe is linked."""
        out=ROOT/'build/host/win32/ntdevice';out.mkdir(parents=True,exist_ok=True)
        program=out/'io-status'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-DW32_HOST_MODEL','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/io_status_test.c'),str(ROOT/'sdk/win32/kernel32/npipe.c'),
            '-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,env=os.environ)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS R24 production shared GetOverlappedResult',result.stdout)

    def test_native_cdrom_policy_persistence(self):
        """H0 runs the production policy handler and FAT/VFS, including remount."""
        out=ROOT/'build/host/win32/ntdevice/policy';out.mkdir(parents=True,exist_ok=True)
        subprocess.run(['python3','-B',str(ROOT/'tests/host/fs/fixtures.py'),'--out',str(out/'fat')],check=True)
        program=out/'policy'
        sources=['tests/host/win32/cdrom_policy_test.c','src/kernel/drivers/media_cd_policy.c',
                 'tests/host/fs/fake.c']+[f'src/kernel/fs/{name}.c' for name in (
                     'fs_port','blkreq','cache','path','fat','vfs','fs_ro','iso9660')]
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread',
            '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'src/kernel/fs'),
            *[str(ROOT/p) for p in sources],'-o',str(program)],check=True)
        result=subprocess.run([program,out/'fat/fat32.img'],capture_output=True,text=True,timeout=120,env=os.environ)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS R23 optical policy:',result.stdout)

    def test_xp_cdrom_device_class(self):
        """H0 executes class IOCTLs; only the native packet boundary is fake."""
        out=ROOT/'build/host/win32/ntdevice';out.mkdir(parents=True,exist_ok=True)
        program=out/'cdrom-xp'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',
            '-DW32_HOST_MODEL','-DNTDEVICE_TEST','-pthread','-ffunction-sections','-fdata-sections',
            '-fuse-ld=lld','-Wl,--gc-sections','-fno-pie','-no-pie',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/kernel32_cdrom_test.c'),
            *[str(ROOT/p) for p in ('tests/host/win32/npipe_unused.c','sdk/win32/kernel32/ntdevice.c',
                'sdk/win32/kernel32/files.c','sdk/win32/kernel32/text.c','sdk/win32/kernel32/wide.c')],
            '-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,env=os.environ)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual(result.stdout.count('PASS R18'),2,result.stdout)
        for case in ('lifetime-read','lifetime-seek','offset','raw-bounds','media-types','adapter','configuration'):
            with self.subTest(case=case):
                result=subprocess.run([program,case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R19 '+case,result.stdout)
        for case in ('raw-cdda','raw-modes','raw-failures','media-ua','media-feature-error','media-cache',
                     'duplicate-close','duplicate-reuse','duplicate-flags'):
            with self.subTest(case=case):
                result=subprocess.run([program,'r20',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R20 '+case,result.stdout)
        for case in ('media-ua','media-last-retry','media-unresolved','media-error'):
            with self.subTest(case=case):
                result=subprocess.run([program,'r21',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R21 '+case,result.stdout)

        for code in ('2402c','24034','24014','24028','24018','24004','24008','2400c','24010',
                     '20040','7405c','74004','70048','7400c','70050','70024','74800','70c00','2d0c14',
                     '2d4808','2d480c','2d080c','24808','2480c','74808','7480c',
                     '2d4810','2d4814','24810','24814','74810','74814','74804','2d0c10',
                     '4100c','41010','4d008','4d0008','4d0000',
                     '335000','335004','335008','33d018','33500c','335010','335014','335140','24060','24064','edges'):
            with self.subTest(round=22,code=code):
                result=subprocess.run([program,'r22',code],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R22 '+code,result.stdout)

        for case in ('dvd-types','class-access','dvd-structure','buffered-input','mount-completion',
                     'ejection','mcn','streaming','device-ids','read-ahead','rescan','hotplug'):
            with self.subTest(round=23,case=case):
                result=subprocess.run([program,'r23',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R23 '+case,result.stdout)

        for case in ('dvd-invalidate','physical','physical-partial','speed-short','class-status'):
            with self.subTest(round=24,case=case):
                result=subprocess.run([program,'r24',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R24 '+case,result.stdout)

        for case in ('configuration','raw-medium','raw-crc','cooked-medium','cooked-crc',
                     'aborted-crc','passthrough-read10','passthrough-readcd'):
            with self.subTest(round=25,case=case):
                result=subprocess.run([program,'r25',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R25 '+case,result.stdout)

        for case in ('rpc-0','rpc-1','rpc-2','rpc-255','session-0','session-1','session-2','session-3'):
            with self.subTest(round=26,case=case):
                result=subprocess.run([program,'r26',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R26 '+case,result.stdout)

        for case in ('port','miniport','history','properties'):
            with self.subTest(round=27,case=case):
                result=subprocess.run([program,'r27',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R27 '+case,result.stdout)

        for case in ('raw-history','spti-history'):
            with self.subTest(round=28,case=case):
                result=subprocess.run([program,'r28',case],capture_output=True,text=True,timeout=120,env=os.environ)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn('PASS R28 '+case,result.stdout)

    def test_secdrv_native_protocol(self):
        """H0 protocol only; SPTI's pointer-bearing x86 ABI stays in H1."""
        out=ROOT/'build/host/win32/ntdevice';out.mkdir(parents=True,exist_ok=True)
        source=out/'secdrv-native.c'
        source.write_text((ROOT/'tests/host/win32/kernel32_ntdevice_test.c').read_text().replace(
            '  scsi_pass_through();\n',''))
        program=out/'secdrv-native'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',
            '-DW32_HOST_MODEL','-DNTDEVICE_TEST','-ffunction-sections','-fdata-sections',
            '-fuse-ld=lld','-Wl,--gc-sections','-fno-pie','-no-pie',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),str(source),
            *[str(ROOT/p) for p in ('tests/host/win32/npipe_unused.c','sdk/win32/kernel32/ntdevice.c',
                'sdk/win32/kernel32/files.c','sdk/win32/kernel32/text.c','sdk/win32/kernel32/wide.c')],
            '-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,env=os.environ)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS R17 boot169 Secdrv:',result.stdout)

    def test_secdrv_and_scsi_pass_through(self):
        out=ROOT/'build/host/win32/ntdevice';out.mkdir(parents=True,exist_ok=True)
        program=out/'kernel32-ntdevice'
        k32='sdk/win32/kernel32/'
        sources=['tests/host/win32/kernel32_ntdevice_test.c','tests/host/win32/npipe_unused.c',
                 k32+'ntdevice.c',k32+'files.c',k32+'text.c',k32+'wide.c']
        subprocess.run(['clang','-m32','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL','-DNTDEVICE_TEST',
                        '-ffunction-sections','-fdata-sections','-fuse-ld=lld','-Wl,--gc-sections',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True)
        result=subprocess.run([program],capture_output=True,text=True,timeout=120,
                              env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for part in ('round 4 regression','round 4 \\\\.\\Secdrv','round 4 NT SCSI pass-through','round 4 kernel32 ntdevice host model',
                     'round 6 protection records','round 10 Secdrv oracle'):
            self.assertIn('PASS fx-safedisc '+part,result.stdout)
        self.assertIn('TimeOutValue passed to the kernel (round 5',result.stdout)
        print(result.stdout,end='')
if __name__=='__main__':unittest.main()
