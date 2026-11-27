"""Host FAT12 system-copy transaction; no boot, emulator or OS image build."""
from pathlib import Path
import hashlib
import importlib.util
import os
import subprocess
import tempfile
import unittest
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[3]

class SystemDiskTests(unittest.TestCase):
    def test_transaction_and_independent_fat_readback(self):
        out=ROOT/'build/host'; out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='fm2-system-',dir=out) as tmp:
            tmp=Path(tmp)
            spec=importlib.util.spec_from_file_location('system_disk_unified',ROOT/'scripts/unified_dos.py')
            u=importlib.util.module_from_spec(spec); spec.loader.exec_module(u)
            # Exercise the staging function with explicit fixture guest bytes;
            # current qualification is deliberately not fabricated here.
            files={'/KERNEL.SYS':b'CIUKIDOS K2043 3'+bytes(range(256))*300,
                   '/COMMAND.COM':bytes(range(255))*300,'/CIUKIDF.SYS':b'local driver fixture',
                   '/D48/SHELL.LIC':b'FreeCOM fixture licence'}
            with patch.object(u,'fork_guest_files',return_value=(files,{'kernel':{'sha256':u.sha(files['/KERNEL.SYS'])}})):
                payloads,identity=u.system_disk_payloads(tmp/'payload')
            self.assertEqual(payloads['KERNEL.SYS'].read_bytes(),files['/KERNEL.SYS'])
            self.assertEqual(identity['payloads']['KERNEL.SYS'],u.sha(files['/KERNEL.SYS']))
            binary=tmp/'syscopy'
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/desktop/system_disk_test.c'),
                str(ROOT/'apps/files/model.c'),'-o',str(binary)],check=True)
            fixture=tmp/'disk.img'; keep=tmp/'KEEP.TXT'; config=tmp/'FDCONFIG.SYS'
            keep.write_bytes(b'Keep these personal bytes\r\n'); config.write_bytes(b'REM existing configuration\r\n')
            for mode in range(9):
                with self.subTest(mode=mode):
                    with fixture.open('wb') as f: f.truncate(1440*1024)
                    subprocess.run(['mkfs.fat','-F','12',str(fixture)],check=True,stdout=subprocess.DEVNULL)
                    subprocess.run(['mcopy','-i',str(fixture),str(keep),'::KEEP.TXT'],check=True)
                    subprocess.run(['mcopy','-i',str(fixture),str(config),'::FDCONFIG.SYS'],check=True)
                    subprocess.run(['mmd','-i',str(fixture),'::SUBDIR'],check=True)
                    subprocess.run(['mcopy','-i',str(fixture),str(keep),'::SUBDIR/INNER.TXT'],check=True)
                    if mode in (6,7):subprocess.run(['mcopy','-i',str(fixture),str(keep),'::KERNEL.SYS'],check=True)
                    original=fixture.read_bytes()
                    if mode in (3,4,6,7,8):
                        b=bytearray(original); reserved=int.from_bytes(b[14:16],'little'); fat=int.from_bytes(b[22:24],'little')
                        roots=int.from_bytes(b[17:19],'little');root=(reserved+fat*2)*512;data=root+(roots*32+511)//512*512
                        def entry(name,offset=root,count=roots):
                            return next(at for at in range(offset,offset+count*32,32) if b[at:at+11]==name)
                        if mode==3: b[(reserved+fat)*512+10]^=1
                        elif mode==4:
                            clusters=(len(b)-data)//(b[13]*512);free=0
                            for cluster in range(2,clusters+2):
                                at=reserved*512+cluster+cluster//2;value=int.from_bytes(b[at:at+2],'little')
                                free+=not ((value>>4 if cluster&1 else value)&0xfff)
                            full=tmp/'FULL.BIN';full.write_bytes(b'F'*(free*b[13]*512))
                            subprocess.run(['mcopy','-i',str(fixture),str(full),'::FULL.BIN'],check=True)
                            b=bytearray(fixture.read_bytes())
                        elif mode in (6,7):
                            source=entry(b'KEEP    TXT')
                            if mode==7:
                                directory=entry(b'SUBDIR     ');cluster=int.from_bytes(b[directory+26:directory+28],'little')
                                source=entry(b'INNER   TXT',data+(cluster-2)*b[13]*512,b[13]*16)
                            target=entry(b'KERNEL  SYS');b[target+26:target+28]=b[source+26:source+28]
                        else:
                            source=entry(b'KEEP    TXT');cluster=int.from_bytes(b[source+26:source+28],'little')
                            for copy in (reserved,reserved+fat):
                                at=copy*512+cluster+cluster//2;value=int.from_bytes(b[at:at+2],'little')
                                value=(value&15)|(cluster<<4) if cluster&1 else (value&0xf000)|cluster
                                b[at:at+2]=value.to_bytes(2,'little')
                        fixture.write_bytes(b); original=bytes(b)
                    result=subprocess.run([str(binary),str(tmp/'payload'),str(fixture),str(mode)],
                        env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'},capture_output=True,text=True)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    if mode==5:
                        expected=bytearray(original);expected[-1]^=1
                        self.assertEqual(fixture.read_bytes(),bytes(expected));continue
                    if mode:
                        self.assertEqual(fixture.read_bytes(),original); continue
                    after=fixture.read_bytes()
                    self.assertEqual(after[11:36],original[11:36]); self.assertEqual(after[37:62],original[37:62])
                    boot=payloads['BOOT12.BIN'].read_bytes(); self.assertEqual(after[62:510],boot[62:510])
                    for name,path in payloads.items():
                        if name=='BOOT12.BIN': continue
                        expected=config.read_bytes() if name=='FDCONFIG.SYS' else path.read_bytes()
                        self.assertEqual(subprocess.check_output(['mtype','-i',str(fixture),'::'+name]),expected)
                    self.assertEqual(subprocess.check_output(['mtype','-i',str(fixture),'::KEEP.TXT']),keep.read_bytes())
                    self.assertEqual(subprocess.check_output(['mtype','-i',str(fixture),'::SUBDIR/INNER.TXT']),keep.read_bytes())
                    subprocess.run(['fsck.fat','-n',str(fixture)],check=True,capture_output=True)
                    # Reinstall exercises replacement chains without lost clusters.
                    subprocess.run([str(binary),str(tmp/'payload'),str(fixture),'0'],check=True,
                        env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0'},capture_output=True)
                    subprocess.run(['fsck.fat','-n',str(fixture)],check=True,capture_output=True)
