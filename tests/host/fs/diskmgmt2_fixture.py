"""Sparse 64 GB host media and independent FAT32 oracles; no guest image."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import hashlib
import os
import struct
import subprocess
import sys

folder = Path(sys.argv[2])
start = 1048576
sectors = 123996848
capacity = 64023257088


def system_hash(path):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        f.seek(2048 * 512)
        for _ in range(1046528 // 2048):
            digest.update(f.read(2048 * 512))
    return digest.hexdigest()


if sys.argv[1] == "prepare":
    folder.mkdir(parents=True, exist_ok=True)
    for name in ("large", "trial"):
        disk = folder / (name + ".img")
        with disk.open("wb") as f:
            f.truncate(capacity)
            mbr = bytearray(512)
            struct.pack_into("<B3sB3sII", mbr, 446, 0x80, bytes(3), 0x0C, bytes(3), 2048, 1046528)
            if name == "trial":
                struct.pack_into("<B3sB3sII", mbr, 462, 0, bytes(3), 0x0C, bytes(3), start, sectors)
            mbr[510:] = b"\x55\xaa"
            f.write(mbr)
        subprocess.run(["mkfs.fat", "-a", "-F", "32", "-s", "8", "-h", "2048", "--offset", "2048", "-n", "SYSTEM", str(disk), "523264"], check=True)
        (folder / (name + ".system.sha256")).write_text(system_hash(disk))
    # Independent construction of the actual pathological geometry. Only
    # nonzero metadata occupies host blocks: both ~466 MiB FATs are holes.
    fat = 968726
    clusters = (sectors - 32 - 2 * fat)
    assert clusters == 122059364
    boot = bytearray(512)
    boot[:3] = b"\xeb\x58\x90"
    boot[3:11] = b"MSWIN4.1"
    struct.pack_into("<HBHB", boot, 11, 512, 1, 32, 2)
    boot[21] = 0xF8
    struct.pack_into("<HHIII", boot, 24, 63, 255, start, sectors, fat)
    struct.pack_into("<IHH", boot, 44, 2, 1, 6)
    boot[64] = 0x80
    boot[66] = 0x29
    boot[71:82] = b"NO NAME    "
    boot[82:90] = b"FAT32   "
    boot[510:] = b"\x55\xaa"
    info = bytearray(512)
    struct.pack_into("<I", info, 0, 0x41615252)
    struct.pack_into("<IIII", info, 484, 0x61417272, clusters - 1, 12345, 0)
    struct.pack_into("<I", info, 508, 0xAA550000)
    first = bytearray(512)
    struct.pack_into("<III", first, 0, 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)
    with (folder / "trial.img").open("r+b") as f:
        for lba, block in ((0, boot), (6, boot), (1, info), (7, info), (32, first), (32 + fat, first)):
            f.seek((start + lba) * 512)
            f.write(block)
else:
    for name in ("large", "trial"):
        disk = folder / (name + ".img")
        assert system_hash(disk) == (folder / (name + ".system.sha256")).read_text()
    disk = folder / "large.img"
    with disk.open("rb") as f:
        f.seek(start * 512)
        boot = f.read(512)
        assert boot[13] == 64
        fat = struct.unpack_from("<I", boot, 36)[0]
        assert fat * 512 < 8 * 1024 * 1024
        end = (32 + 2 * fat + 64) * 512
        f.seek(start * 512)
        part = folder / "large-partition.img"
        with part.open("wb") as target:
            target.truncate(sectors * 512)
            for _ in range((end + 4095) // 4096):
                block = f.read(4096)
                if any(block):
                    target.write(block)
                else:
                    target.seek(4096, os.SEEK_CUR)
    subprocess.run(["fsck.fat", "-n", str(part)], check=True)
    listing = subprocess.check_output(["mdir", "-i", str(part), "::"], text=True)
    assert "NEW GAMES" in listing
    payload = folder / "PAYLOAD.BIN"
    payload.write_bytes(bytes(range(256)) * 257)
    subprocess.run(["mcopy", "-i", str(part), str(payload), "::PAYLOAD.BIN"], check=True)
    assert subprocess.check_output(["mtype", "-i", str(part), "::PAYLOAD.BIN"]) == payload.read_bytes()
    subprocess.run(["fsck.fat", "-n", str(part)], check=True)
    part.unlink()
    print(f"PASS independent large FAT32 fsck.fat/mtools: clusters=32768 bytes, FAT={fat*512} bytes, label, payload round trip, both system partition SHA-256 unchanged")
