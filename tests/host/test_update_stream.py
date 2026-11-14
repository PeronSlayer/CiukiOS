"""fx-cupsize: large package through production streaming reader and staging.
Only host FAT fixtures and fake block I/O; no OS image build or QEMU.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class UpdateStreamTests(unittest.TestCase):
    def test_large_stream(self):
        self.run_stream("address,undefined")

    def test_large_stream_ubsan(self):
        self.run_stream("undefined")

    def run_stream(self, sanitizers):
        out = ROOT / "build/host"
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="update-stream-", dir=out) as tmp:
            work = Path(tmp)
            env = dict(os.environ, TMPDIR=tmp)
            sources = [f"src/kernel/fs/{name}.c" for name in (
                "fs_port", "blkreq", "cache", "partition", "path", "fat", "vfs", "fs_ro", "iso9660",
                "ntfs_fs", "ntfs_ro", "mount", "update", "update_manifest", "update_delta")]
            sources += ["src/kernel/core/bootlog.c", "src/kernel/core/blackbox.c", "src/kernel/drivers/blkpart.c",
                        "src/kernel/probes/fat_probes.c", "src/kernel/lib/sha256.c", "src/kernel/lib/fmt.c",
                        "tests/host/fs/fake.c", "tests/host/fs/scan.c", "tests/host/fs/test_update_stream.c"]
            binary = work / "test_update_stream"
            subprocess.run(["clang", "-std=c17", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                            f"-fsanitize={sanitizers}", "-fno-sanitize-recover=all", "-DFS_HOST",
                            "-D_POSIX_C_SOURCE=200809L", "-pthread", "-I", str(ROOT / "src/kernel/include"),
                            "-I", str(ROOT / "src/kernel/fs"), *[str(ROOT / s) for s in sources],
                            "-o", str(binary)], check=True, env=env)
            chunk = b"Z" * 4096
            digest = hashlib.sha256()
            for _ in range((33 << 20) // len(chunk)):
                digest.update(chunk)
            manifest = ("cup=1\nversion=stream-test\ncreated=fixture\nbase_image_sha256=unknown\n"
                        f"base_identity={'aa' * 32}\ntarget_identity={'bb' * 32}\n"
                        f"file add {33 << 20} {digest.hexdigest()} /System/assets/large.bin\n").encode("ascii")
            package = work / "large.cup"
            with package.open("wb") as f:
                f.write(struct.pack("<4sIII", b"CUP1", len(manifest), 2, 33 << 20))
                f.write(manifest + b"OK")
                for _ in range((33 << 20) // len(chunk)):
                    f.write(chunk)
            volume = work / "fat32.img"
            with volume.open("wb") as f:
                f.truncate(128 << 20)
            for command in (["mkfs.fat", "--invariant", "-F", "32", "-s", "2", str(volume)],
                            ["mmd", "-i", str(volume), "::/System"],
                            ["mcopy", "-i", str(volume), str(package), "::/large.cup"]):
                subprocess.run(command, check=True, capture_output=True, env=env)
            result = subprocess.run([str(binary), str(volume)], env=env, capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end="")
            self.assertIn("PASS fx-cupsize", result.stdout)


if __name__ == "__main__":
    unittest.main()
