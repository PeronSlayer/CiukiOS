"""fx-gap61 w32r3/w32r4: FAT, fs_ro (NTFS-class, CD-ROM media) and network-share directory change notifications (vfs_watch_*) on the production VFS and FAT code
(FAT12/16/32 fixtures, ASan/UBSan). The kernel32 service on top is exercised by
tests/host/win32/test_kernel32.py::test_drive_service_on_real_vfs."""
import os
from pathlib import Path
import shutil
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[3]
class FsNotifyTests(unittest.TestCase):
    def test_directory_watches(self):
        out=ROOT/'build/host/fs/fsnotify';out.mkdir(parents=True,exist_ok=True)
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=1')
        subprocess.run(['python3',str(ROOT/'tests/host/fs/fixtures.py'),'--out',str(out/'fat')],check=True,env=env,capture_output=True)   # fx-redssys: a private set; fake.c writes the images in place
        sources=['src/kernel/fs/fs_port.c','src/kernel/fs/blkreq.c','src/kernel/fs/cache.c','src/kernel/fs/partition.c',
                 'src/kernel/fs/path.c','src/kernel/fs/fat.c','src/kernel/fs/vfs.c','src/kernel/fs/fs_ro.c',
                 'src/kernel/fs/iso9660.c','src/kernel/fs/network_provider.c','src/kernel/fs/vfs_network.c',
                 'tests/host/fs/fake.c','tests/host/fs/scan.c','tests/host/fs/test_fsnotify.c']
        program=out/'test_fsnotify'
        subprocess.run(['clang','-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-std=c17','-Wall','-Wextra','-Werror','-g','-O1',
                        '-fsanitize=address,undefined','-fno-omit-frame-pointer','-pthread',
                        '-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'src/kernel/fs'),
                        *[str(ROOT/s) for s in sources],'-o',str(program)],check=True,env=env)
        images=[]
        for name in ('fat16','fat32','fat12'):
            image=out/(name+'.img');shutil.copyfile(out/'fat'/(name+'.img'),image);images.append(str(image))
        result=subprocess.run([program,*images],capture_output=True,text=True,timeout=120,env=env)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        for bits in (12,16,32):
            self.assertIn('PASS FAT%d fsnotify'%bits,result.stdout)
            self.assertIn('PASS FAT%d fx-duke3dperf subtree watch arming'%bits,result.stdout)   # fx-duke3dperf
            self.assertIn('PASS FAT%d fx-q3cpu2 level watch'%bits,result.stdout)   # fx-q3cpu2 round 2
        self.assertIn('PASS fs_ro fsnotify',result.stdout)     # fx-gap61 w32r4
        self.assertIn('PASS network fsnotify',result.stdout)
        print(result.stdout,end='')
        for image in images:Path(image).unlink()
        # fx-integfix11: build/host/fs is measured by the host_fs_tests artifacts budget; drop the
        # private fixture set (72 MB, fx-redssys) and the ASan binary after a pass (fx-redsw32).
        shutil.rmtree(out/'fat');program.unlink()
if __name__=='__main__':unittest.main()
