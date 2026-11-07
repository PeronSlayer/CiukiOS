"""Runtime-created rescue disk host fixtures, never an OS image build."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import hashlib
import json
import os
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[3]
class StartupDiskTests(unittest.TestCase):
    def test_internet_policy(self):
        parent=ROOT/'build/host';parent.mkdir(exist_ok=True,parents=True)
        with tempfile.TemporaryDirectory(prefix='internet-policy-',dir=parent) as directory:
            work=Path(directory)
            subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',str(ROOT/'tests/host/desktop/internet_policy_test.c'),'-o',str(work/'test')],check=True)
            subprocess.run([work/'test',work/'internet.cfg'],check=True,env=os.environ)
    def test_graphics_policy(self):
        parent=ROOT/'build/host';parent.mkdir(exist_ok=True,parents=True)
        with tempfile.TemporaryDirectory(prefix='graphics-policy-',dir=parent) as directory:
            binary=Path(directory)/'test'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined','-I'+str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/desktop/graphics_policy_test.c'),'-o',str(binary)],check=True)
            subprocess.run([binary],check=True,env=os.environ)
    def test_pager(self):
        parent=ROOT/'build/host';parent.mkdir(exist_ok=True,parents=True)
        with tempfile.TemporaryDirectory(prefix='manual-pager-',dir=parent) as directory:
            binary=Path(directory)/'test'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined','-I'+str(ROOT/'src/kernel/include'),
                str(ROOT/'tests/host/pager_test.c'),'-o',str(binary)],check=True)
            subprocess.run([binary],check=True,env=os.environ)
    def test_form_submissions(self):
        parent=ROOT/'build/host';parent.mkdir(exist_ok=True,parents=True)
        with tempfile.TemporaryDirectory(prefix='form-policy-',dir=parent) as directory:
            work=Path(directory);tree=work/'netsurf/content/handlers/html';tree.mkdir(parents=True)
            source=ROOT/'build/external/netsurf-all-3.11/netsurf/content/handlers/html/form.c'
            (tree/'form.c').write_bytes(source.read_bytes())
            subprocess.run(['patch','--batch','--fuzz=0','-p1','-i',str(ROOT/'sdk/netsurf/patches/0026-fx-bc-form-policy.patch')],cwd=work,check=True)
            patched=(tree/'form.c').read_text()
            start=patched.index('nserror\nform_submit(')
            end=patched.index('\n\n\n/* exported interface',start)
            # The original production body must fail the denial assertions.
            original=source.read_text();old_start=original.index('nserror\nform_submit(')
            old_end=original.index('\n\n\n/* exported interface',old_start)
            (work/'form_submit.inc').write_text(original[old_start:old_end])
            command=['clang','-std=c17','-DCIUKI_NETSURF','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined','-I'+str(work),
                str(ROOT/'tests/host/desktop/internet_forms_test.c'),'-o',str(work/'old')]
            subprocess.run(command,check=True)
            result=subprocess.run([work/'old'],capture_output=True,text=True,env=os.environ)
            self.assertNotEqual(result.returncode,0)
            self.assertIn('NSERROR_PERMISSION',result.stderr)
            (work/'form_submit.inc').write_text(patched[start:end])
            subprocess.run(['clang','-std=c17','-DCIUKI_NETSURF','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined','-I'+str(work),
                str(ROOT/'tests/host/desktop/internet_forms_test.c'),'-o',str(work/'test')],check=True)
            subprocess.run([work/'test'],check=True,env=os.environ)
    def test_formatter(self):
        parent=ROOT/'build/host';parent.mkdir(exist_ok=True,parents=True)
        with tempfile.TemporaryDirectory(prefix='startup-disk-',dir=parent) as directory:
            work=Path(directory)
            for name,size in (('KERNEL.SYS',110000),('COMMAND.COM',85000)):
                (work/name).write_bytes(bytes((i*7+13)&255 for i in range(size)))
            for src,dest in (('boot12.bin','BOOT12.BIN'),('COPYING','COPYING.TXT')):
                (work/dest).write_bytes((ROOT/'third_party/freedos/1.3'/src).read_bytes())
            from zipfile import ZipFile
            notices=[]
            for row in json.loads((ROOT/'third_party/freedos/1.3/RESCUE.json').read_text()):
                with ZipFile(ROOT/'third_party/drivers'/row['archive']) as z:
                    for name,digest in row['members'].items():
                        data=z.read(name);self.assertEqual(hashlib.sha256(data).hexdigest(),digest)
                        if name.lower().endswith(('.sys','.com')):(work/name.upper()).write_bytes(data)
                        else:notices.append(data)
            (work/'CDNOTICE.TXT').write_bytes(b'\r\n\r\n'.join(notices))
            import runpy
            runpy.run_path(str(ROOT/'scripts/build_image.py'))['startup_disk_tools'](work)
            pin=json.loads((ROOT/'third_party/freedos/1.3/UPSTREAM.json').read_text())['boot']['sha256']
            self.assertEqual(hashlib.sha256((work/'BOOT12.BIN').read_bytes()).hexdigest(),pin)
            baseline=os.environ.get('CIUKI_CP_RESCUE_BASELINE')
            flags=['-DCIUKI_STARTUP_HEADER="'+str(Path(baseline).resolve())+'"'] if baseline else []
            subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',*flags,str(ROOT/'tests/host/desktop/startup_disk_test.c'),'-o',str(work/'test')],check=True)
            if baseline:
                result=subprocess.run([work/'test',work,'2880',work/'old.img'],capture_output=True,text=True,env=os.environ)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('Startup Disk must contain the actual FAT32 checker',result.stderr)
                print('PASS exact pre-review Startup Disk fails FAT32 checker payload assertion')
                return
            exits=[]
            # The complete repair set cannot fit on a 360 KiB diskette.
            result=subprocess.run([work/'test',work,'720',work/'too-small.img'],capture_output=True,text=True,env=os.environ)
            exits.append(result.returncode);print(result.stdout+result.stderr,flush=True)
            self.assertFalse((work/'too-small.img').exists())
            for sectors in (1440,2400,2880,5760):
                image=work/'startup.img'
                result=subprocess.run([work/'test',work,str(sectors),image],capture_output=True,text=True,env=os.environ)
                exits.append(result.returncode);print(result.stdout+result.stderr,flush=True)
                subprocess.run(['fsck.fat','-n',image],check=True,capture_output=True)
                for name in ('KERNEL.SYS','COMMAND.COM','COPYING.TXT','XCDROM.SYS','SHSUCDX.COM','CDNOTICE.TXT','FDISK.EXE','FDISK.INI','FDISKPT.INI','FORMAT.EXE','CHKDSK.EXE','SYS.COM','TOOLS.TXT','DOSFSCK.EXE'):
                    data=subprocess.check_output(['mtype','-i',str(image),'::/'+name])
                    self.assertEqual(data,(work/name).read_bytes(),name)
                config=subprocess.check_output(['mtype','-i',str(image),'::/FDCONFIG.SYS'])
                self.assertIn(b'SHELL=A:\\COMMAND.COM',config)
                self.assertIn(b'1?DEVICE=A:\\XCDROM.SYS /D:CIUKICD',config)
                autoexec=subprocess.check_output(['mtype','-i',str(image),'::/FDAUTO.BAT'])
                self.assertIn(b'IF "%CONFIG%"=="1" A:\\SHSUCDX.COM /D:CIUKICD',autoexec)
                self.assertNotIn(b'CIUKIDF',config)
            print('PASS independent fsck.fat/mtools byte readback of 4 geometries including actual DOSFSCK.EXE; sanitizer exits checked separately',flush=True)
            self.assertEqual(exits,[0]*5,'Formatter sanitizer processes must all exit cleanly')
if __name__=='__main__':unittest.main()
