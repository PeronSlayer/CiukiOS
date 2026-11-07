"""Production selected-drive boot service with real FAT and pager backing.
Run through host_fs_tests.sh --control-performance for its common lock/policy.
SPDX-License-Identifier: MIT
"""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/"build/host/fs"

def run(*args):
    subprocess.run(args,cwd=ROOT,check=True)

def main():
    with tempfile.TemporaryDirectory(prefix="cp-boot-swap-",dir=OUT) as temporary:
        work=Path(temporary)
        run("python3","-B","tests/host/fs/diskmgmt_fixture.py","prepare",temporary)
        run("mmd","-i",str(work/"disk.img")+"@@1048576","::SYSTEM")
        sources=["tests/host/fs/diskmgmt2_paths.c","tests/host/proc/signal_legacy.c","tests/host/proc/desktop_legacy.c",
                 "src/kernel/fs/fs_port.c","src/kernel/fs/blkreq.c","src/kernel/fs/cache.c","src/kernel/fs/path.c",
                 "src/kernel/fs/fat.c","src/kernel/fs/vfs.c","src/kernel/fs/fs_ro.c","src/kernel/fs/iso9660.c",
                 "src/kernel/fs/ntfs_ro.c","src/kernel/fs/ntfs_fs.c","src/kernel/fs/partition.c","src/kernel/fs/mount.c",
                 "src/kernel/fs/disklease.c","src/kernel/fs/pagefile.c","src/kernel/drivers/blkpart.c",
                 "src/kernel/core/bootlog.c","tests/host/fs/fake.c","src/kernel/probes/f2_probes_files.c"]
        program=work/"paths"
        run("clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",
            "-fno-sanitize-recover=all","-ffunction-sections","-fdata-sections","-Wl,--gc-sections","-Wl,--wrap=cache_reserve",
            "-DFS_HOST","-D_POSIX_C_SOURCE=200809L","-pthread","-Isrc/kernel/include","-Isrc/kernel/fs",*sources,"-o",str(program))
        run(str(program),str(work/"disk.img"),"--control-performance")
    print("PASS selected swap: deferred fixed FAT, absent and removable refusals; fixture cleaned")

if __name__=="__main__":
    main()
