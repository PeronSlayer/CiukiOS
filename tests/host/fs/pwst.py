"""Selected swap drive through production boot services and FAT/VFS.

Run via host_fs_tests.sh --pwst to use its lock and sanitizer policy.
SPDX-License-Identifier: MIT
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/fs"


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    with tempfile.TemporaryDirectory(prefix="pwst-", dir=OUT) as tmp:
        work = Path(tmp)
        run("python3", "-B", "tests/host/fs/diskmgmt_fixture.py", "prepare", tmp)
        run("mmd","-i",str(work/"disk.img")+"@@1048576","::SYSTEM")
        sources = ["tests/host/fs/diskmgmt2_paths.c", "tests/host/proc/signal_legacy.c", "tests/host/proc/desktop_legacy.c",
                   "src/kernel/fs/fs_port.c", "src/kernel/fs/blkreq.c", "src/kernel/fs/cache.c", "src/kernel/fs/path.c",
                   "src/kernel/fs/fat.c", "src/kernel/fs/vfs.c", "src/kernel/fs/fs_ro.c", "src/kernel/fs/iso9660.c",
                   "src/kernel/fs/ntfs_ro.c", "src/kernel/fs/ntfs_fs.c", "src/kernel/fs/partition.c", "src/kernel/fs/mount.c",
                   "src/kernel/fs/disklease.c", "src/kernel/fs/pagefile.c", "src/kernel/drivers/blkpart.c",
                   "src/kernel/core/bootlog.c", "tests/host/fs/fake.c", "src/kernel/probes/f2_probes_files.c"]
        program = work / "paths"
        run("clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-Wl,--wrap=cache_reserve",
            "-DFS_HOST", "-D_POSIX_C_SOURCE=200809L", "-pthread", "-Isrc/kernel/include", "-Isrc/kernel/fs", *sources, "-o", str(program))
        run(str(program), str(work / "disk.img"),"--pwst")
        # Run the same production pager model as host_kernel_tests, under
        # this runner's explicit ASan/UBSan policy and common filesystem lock.
        pager=work/"pager"
        run("clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror",
            "-ffunction-sections","-fdata-sections","-Wl,--gc-sections","-fsanitize=address,undefined",
            "-Isrc/kernel/include","tests/host/pager_test.c","-o",str(pager))
        run(str(pager))
        # Small independent mkfs fixtures; production native syscall path.
        for bits,mib in ((32,40),(16,16)):
            image=work/f"fat{bits}.img"
            with image.open("wb") as f: f.truncate(mib*1024*1024)
            run("mkfs.fat","--invariant","-F",str(bits),"-s","1" if bits==32 else "2",str(image))
        native=work/"cleanup"
        sources=["tests/host/proc/pwst_test.c","tests/host/proc/signal_legacy.c","tests/host/proc/media_legacy.c",
                 "tests/host/proc/desktop_legacy.c","src/kernel/fs/fs_port.c","src/kernel/fs/blkreq.c",
                 "src/kernel/fs/cache.c","src/kernel/fs/path.c","src/kernel/fs/fat.c","src/kernel/fs/vfs.c",
                 "src/kernel/fs/fs_ro.c","src/kernel/fs/iso9660.c","tests/host/fs/fake.c","src/kernel/probes/f2_probes_files.c"]
        run("clang","-std=c17","-O1","-g","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",
            "-ffunction-sections","-fdata-sections","-Wl,--gc-sections","-DFS_HOST","-D_POSIX_C_SOURCE=200809L",
            "-pthread","-Isrc/kernel/include","-Isrc/kernel/fs",*sources,"-o",str(native))
        run(str(native),str(work/"fat32.img"),str(work/"fat16.img"))
        for bits in (32,16): run("fsck.fat","-n",str(work/f"fat{bits}.img"))
        print("PASS pwst storage: selected D: waits for integrity, binds the real pagefile; absent Z: has no fallback")


if __name__ == "__main__":
    main()
