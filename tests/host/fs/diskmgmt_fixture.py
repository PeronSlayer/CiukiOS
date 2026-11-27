"""Sparse file-backed disk with an existing system partition; independent oracles."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import hashlib
import struct
import subprocess
import sys

folder = Path(sys.argv[2])
disk = folder / "disk.img"
if sys.argv[1] == "prepare":
    folder.mkdir(parents=True, exist_ok=True)
    with disk.open("wb") as f:
        f.truncate(1024 * 1024 * 1024)
        mbr = bytearray(512)
        mbr[:16] = b"NATIVE-BOOT-CODE!"
        struct.pack_into("<B3sB3sII", mbr, 446, 0x80, b"\xfe\xff\xff", 0x0C, b"\xfe\xff\xff", 2048, 131072)
        mbr[510:] = b"\x55\xaa"
        f.write(mbr)
    subprocess.run(["mkfs.fat", "-F", "32", "-s", "1", "-h", "2048", "--offset", "2048", "-n", "SYSTEM", str(disk), "65536"], check=True)
    source = folder / "KEEP.TXT"
    source.write_bytes(b"Existing system data must survive every partition edit.\n")
    subprocess.run(["mcopy", "-i", f"{disk}@@{2048*512}", str(source), "::KEEP.TXT"], check=True)
    with disk.open("rb") as f:
        f.seek(2048*512)
        digest = hashlib.sha256(f.read(131072*512)).hexdigest()
    (folder / "system.sha256").write_text(digest)
    # An actual NTFS volume makes the delete/remount regression meaningful:
    # stale retained records would otherwise still parse and mount it.
    ntfs = folder / "ntfs.img"
    with ntfs.open("wb") as f:
        f.truncate(32 * 1024 * 1024)
    subprocess.run(["mkntfs", "-F", "-Q", "-s", "512", "-L", "NTFS_TARGET", str(ntfs)], check=True)
    with ntfs.open("rb") as source, disk.open("r+b") as target:
        target.seek(1700000 * 512)
        for block in iter(lambda: source.read(4096), b""):
            if any(block):
                target.write(block)
            else:
                target.seek(len(block), 1)
    ntfs.unlink()
else:
    with disk.open("rb") as f:
        f.seek(2048*512)
        assert hashlib.sha256(f.read(131072*512)).hexdigest() == (folder / "system.sha256").read_text()
        for start, label in ((262144, "GAMES"), (526336, "LOGICAL")):
            part = folder / "partition.img"
            f.seek(start*512)
            with part.open("wb") as output:
                for _ in range(131072//8):
                    block = f.read(4096)
                    if block != bytes(4096):
                        output.write(block)
                    else:
                        output.seek(4096, 1)
                output.truncate(131072*512)
            subprocess.run(["fsck.fat", "-n", str(part)], check=True)
            listing = subprocess.check_output(["mdir", "-i", str(part), "::"], text=True)
            assert label in listing, listing
            payload = subprocess.check_output(["mtype", "-i", str(part), "::KEPT.BIN"])
            expected = bytes((i * 17 + start // 2048) & 255 for i in range(512))
            assert hashlib.sha256(payload).digest() == hashlib.sha256(expected).digest()
            part.unlink()
    preserved = subprocess.check_output(["mtype", "-i", f"{disk}@@{2048*512}", "::KEEP.TXT"])
    assert preserved == (folder / "KEEP.TXT").read_bytes()
    print("PASS independent fsck.fat/mtools: populated primary/logical FAT32 volumes clean, labels and file SHA-256 correct, entire system partition SHA-256 and original file unchanged")
