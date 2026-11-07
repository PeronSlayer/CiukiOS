"""Real rescue checker repair, independent FAT32 readback, no OS image build."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import importlib.util
import os
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[3]
spec=importlib.util.spec_from_file_location('rescue_fsck',ROOT/'scripts/rescue_fsck.py')
recipe=importlib.util.module_from_spec(spec);spec.loader.exec_module(recipe)


class RescueFsck(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        cls.folder=tempfile.TemporaryDirectory(prefix='rescue-fsck-',dir=parent)
        cls.work=Path(cls.folder.name)
        cls.source=recipe.prepare(cls.work/'source')
        cls.binary=cls.work/'fsck-host'
        cls.flags=['clang','-D_GNU_SOURCE','-std=gnu17','-O1','-g',
                   '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                   '-Wno-format','-Wno-pointer-sign','-Wno-parentheses',
                   '-Wno-deprecated-non-prototype','-Wno-empty-body',
                   '-I'+str(cls.source)]
        subprocess.run([*cls.flags,*[str(cls.source/(n+'.c')) for n in recipe.UNITS],'-o',str(cls.binary)],check=True)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def fixture(self):
        volume=self.work/'volume.fat'
        with volume.open('wb') as f:
            # Canonical 512 MiB disk's FAT32 partition geometry (LBA2048).
            f.truncate(512*1024*1024-2048*512)
        subprocess.run(['mkfs.fat','--invariant','-a','-F','32','-S','512','-s','8','-R','160',str(volume)],check=True,capture_output=True)
        self.good=bytes(range(251))*83
        self.cut=bytes(range(199))*55
        (self.work/'good.txt').write_bytes(self.good);(self.work/'cut.bin').write_bytes(self.cut)
        for name in ('good.txt','cut.bin'):
            subprocess.run(['mcopy','-i',str(volume),str(self.work/name),'::/'+name],check=True)
        subprocess.run(['mmd','-i',str(volume),'::/SYSTEM'],check=True)
        subprocess.run(['mcopy','-i',str(volume),str(self.work/'good.txt'),'::/SYSTEM/BOOT.LOG'],check=True)
        with volume.open('rb') as f:
            b=f.read(512)
        self.reserved=struct.unpack_from('<H',b,14)[0];self.fatsize=struct.unpack_from('<I',b,36)[0]
        self.data=(self.reserved+2*self.fatsize)*512;self.spc=b[13]
        return volume

    def change_fat(self,volume,cluster,value,copy=None):
        with volume.open('r+b') as f:
            for index in range(2) if copy is None else (copy,):
                f.seek((self.reserved+index*self.fatsize)*512+cluster*4);f.write(struct.pack('<I',value))

    def run_repair(self,volume,*flags):
        result=subprocess.run([self.binary,*flags,volume],capture_output=True,text=True,env=os.environ)
        print(result.stdout,flush=True)
        # Upstream uses exit 1 for changed volumes, including no-write check.
        # LSan fatal messages must still fail the gate, even if exit is 1.
        self.assertNotIn('Sanitizer',result.stderr,result.stderr)
        self.assertIn(result.returncode,(0,1),result.stdout+result.stderr)
        self.assertIn('clusters',result.stdout,result.stdout+result.stderr)
        return result

    def independent(self,volume):
        result=subprocess.run(['fsck.fat','-n',volume],capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual(subprocess.check_output(['mtype','-i',str(volume),'::/good.txt']),self.good)
        self.assertEqual(subprocess.check_output(['mtype','-i',str(volume),'::/cut.bin']),self.cut)
        self.assertEqual(subprocess.check_output(['mtype','-i',str(volume),'::/SYSTEM/BOOT.LOG']),self.good)

    def corrupt(self,volume,defect):
        with volume.open('rb') as f:
            f.seek(self.data);root=f.read(self.spc*512)
        cut=next(root[i:i+32] for i in range(0,len(root),32) if root[i:i+11]==b'CUT     BIN')
        cluster=(struct.unpack_from('<H',cut,20)[0]<<16)|struct.unpack_from('<H',cut,26)[0]
        if defect=='lost-chain':
            self.change_fat(volume,10000,10001);self.change_fat(volume,10001,0x0fffffff)
        elif defect=='bad-tail':self.change_fat(volume,cluster+2,0x0ffffff0)
        elif defect=='loop':self.change_fat(volume,cluster+2,cluster)
        elif defect=='fat-copy':self.change_fat(volume,10000,0x0fffffff,1)
        else:
            with volume.open('r+b') as f:
                f.seek(512+484);f.write(bytes(8))

    def test_canonical_fat32_repair(self):
        for defect in ('lost-chain','bad-tail','loop','fat-copy','fsinfo'):
            with self.subTest(defect=defect):
                volume=self.fixture();self.corrupt(volume,defect)
                before=volume.stat().st_mtime_ns
                self.run_repair(volume,'-n')
                self.assertEqual(volume.stat().st_mtime_ns,before,'read-only check wrote the volume')
                self.run_repair(volume,'-aV')
                self.independent(volume)
                clean=self.run_repair(volume,'-n');self.assertEqual(clean.returncode,0)

    def test_dos_target(self):
        binary=recipe.build()
        self.assertEqual(binary.read_bytes()[:2],b'MZ')
        self.assertLess(binary.stat().st_size,512*1024)
        print('PASS standalone Open Watcom 32-bit DOS checker with embedded CauseWay',flush=True)

    def test_reject_wrapped_metadata_extent(self):
        volume=self.fixture()
        with volume.open('r+b') as f:
            f.seek(36);f.write(struct.pack('<I',0x80000001))
            f.seek(0);before=f.read(4096)
        result=subprocess.run([self.binary,'-aw',volume],capture_output=True,text=True,env=os.environ)
        self.assertNotEqual(result.returncode,0)
        self.assertIn('Invalid FAT extent; refusing repair',result.stderr)
        with volume.open('rb') as f:self.assertEqual(f.read(4096),before)
        # Even the deliberate invalid-input exit must retain the leak gate.
        self.assertNotIn('LeakSanitizer',result.stderr,result.stderr)

    def test_dos_file_repair(self):
        # This runs a DOS application against a file, never a boot image.
        # Keep real BIOS/FreeDOS physical-volume qualification lead-owned.
        if not shutil.which('dosbox'):
            self.skipTest('DOSBox host application runner unavailable')
        binary=recipe.build();shutil.copy2(binary,self.work/'FSCK.EXE')
        cfg=self.work/'dosbox.conf'
        for defect in ('lost-chain','bad-tail','loop','fat-copy','fsinfo'):
            with self.subTest(defect=defect):
                volume=self.fixture();self.corrupt(volume,defect)
                cfg.write_text('[sdl]\noutput=surface\n[dosbox]\nmemsize=16\n[mixer]\nnosound=true\n[cpu]\ncycles=max\n[autoexec]\nmount c '+str(self.work)+'\nc:\nFSCK -aV volume.fat > repair.txt\nFSCK -n volume.fat >> repair.txt\nexit\n')
                result=subprocess.run(['dosbox','-conf',str(cfg)],env={**os.environ,'SDL_VIDEODRIVER':'dummy','SDL_AUDIODRIVER':'dummy'},capture_output=True,text=True,timeout=90)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                log=self.work/'REPAIR.TXT'
                if not log.exists():log=self.work/'repair.txt'
                text=log.read_text(errors='replace');print(defect,text,flush=True)
                self.assertIn('Starting verification pass',text)
                self.assertNotIn('Aborting',text)
                self.independent(volume)
                print('PASS actual DOS checker repair and independent readback:',defect,flush=True)


if __name__=='__main__':unittest.main()
