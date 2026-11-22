#!/usr/bin/env python3
"""fx-usbstick: removable-medium images for tests/host/fs/test_removable_media.c.

Every file system is made by its own upstream tool (mkfs.fat/mcopy, mkntfs/
ntfscp, mkfs.exfat from exfatprogs); partition tables by sgdisk (GPT) and
sfdisk (MBR). A partition is formatted as its own image and copied into the
sparse disk image at its offset, so no loop device or mount is needed.
Images live in build/host/fs/removable/ and are rebuilt on every run.
SPDX-License-Identifier: GPL-2.0-only
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / "build/host/fs/removable"
HELLO = b"hello from a removable medium\n"
MiB = 1024 * 1024


def run(*cmd, **kw):
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **kw)


def sparse(path, size):
    path.unlink(missing_ok=True)
    with open(path, "wb") as f:
        f.truncate(size)


def splice(disk, part, start_lba):
    with open(part, "rb") as src, open(disk, "r+b") as dst:
        dst.seek(start_lba * 512)
        while True:
            chunk = src.read(4 * MiB)
            if not chunk:
                break
            if chunk.count(0) == len(chunk):
                dst.seek(len(chunk), os.SEEK_CUR)  # keep the image sparse
            else:
                dst.write(chunk)
    part.unlink()


def fat_part(path, sectors, fat_bits, label):
    sparse(path, sectors * 512)
    run("mkfs.fat", "-F", str(fat_bits), "-n", label, "-i", "1234abcd", str(path))
    hello = OUT / "HELLO.TXT"
    hello.write_bytes(HELLO)
    run("mcopy", "-i", str(path), str(hello), "::HELLO.TXT")
    hello.unlink()


def ntfs_part(path, sectors, label):
    sparse(path, sectors * 512)
    run("mkntfs", "-F", "-Q", "-q", "-L", label, "-p", "2048", "-H", "255", "-S", "63", str(path))
    hello = OUT / "hello.txt"
    hello.write_bytes(HELLO)
    run("ntfscp", "-f", "-q", str(path), str(hello), "HELLO.TXT")
    hello.unlink()


def exfat_part(path, sectors, label):
    sparse(path, sectors * 512)
    run("mkfs.exfat", "-L", label, str(path))


def main():
    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir(parents=True)
    made = []
    # 1. GPT: an EFI System Partition (FAT16, never lettered on removable
    # media) and a Basic Data partition (FAT32) with HELLO.TXT.
    disk = OUT / "gpt.img"
    sparse(disk, 128 * MiB)
    run("sgdisk", "-n", "1:2048:+16M", "-t", "1:ef00", "-n", "2:0:0", "-t", "2:0700", str(disk))
    out = subprocess.run(["sgdisk", "-i", "2", str(disk)], check=True, capture_output=True, text=True).stdout
    first = int(out.split("First sector: ")[1].split()[0]); last = int(out.split("Last sector: ")[1].split()[0])
    esp = OUT / "esp.part"; fat_part(esp, 32768, 16, "ESP"); splice(disk, esp, 2048)
    data = OUT / "data.part"; fat_part(data, last - first + 1, 32, "GPTSTICK"); splice(disk, data, first)
    made.append(("gpt", disk, first))
    # 2. The same GPT with its primary header destroyed: the alternate
    # header at the last LBA is used (Linux find_valid_gpt).
    backup = OUT / "gpt_backup.img"
    shutil.copyfile(disk, backup)
    with open(backup, "r+b") as f:
        f.seek(512); f.write(b"\0" * 512)
    made.append(("gpt_backup", backup, first))
    # 3. MBR partition above LBA28 (128 GiB): sparse 140 GiB stick, type 0Ch.
    big = OUT / "mbr_big.img"
    sparse(big, 140 * 1024 * MiB)
    start = (1 << 28) + 2048
    run("sfdisk", "--no-reread", "--no-tell-kernel", "-q", str(big),
        input=f"label: dos\nstart={start}, size={163840}, type=c\n".encode())
    part = OUT / "big.part"; fat_part(part, 163840, 32, "BIGSTICK"); splice(big, part, start)
    made.append(("mbr_big", big, start))
    # 4. NTFS stick (MBR type 07h).
    ntfs = OUT / "ntfs.img"
    sparse(ntfs, 64 * MiB)
    run("sfdisk", "--no-reread", "--no-tell-kernel", "-q", str(ntfs), input=b"label: dos\nstart=2048, type=7\n")
    part = OUT / "ntfs.part"; ntfs_part(part, 64 * 2048 - 2048, "NTFSSTICK"); splice(ntfs, part, 2048)
    made.append(("ntfs", ntfs, 2048))
    # 5. exFAT stick as shipped (MBR type 07h, exfatprogs) and an exFAT
    # superfloppy (no partition table).
    exf = OUT / "exfat.img"
    sparse(exf, 256 * MiB)
    run("sfdisk", "--no-reread", "--no-tell-kernel", "-q", str(exf), input=b"label: dos\nstart=2048, type=7\n")
    part = OUT / "exfat.part"; exfat_part(part, 256 * 2048 - 2048, "EXSTICK"); splice(exf, part, 2048)
    made.append(("exfat", exf, 2048))
    sf = OUT / "exfat_whole.img"; exfat_part(sf, 128 * 2048, "EXWHOLE")
    made.append(("exfat_whole", sf, 0))
    # 6. fx-usbstick round 2 quick removal: one MBR stick per writable file
    # system, partition at LBA 2048 (the test extracts it for fsck.fat,
    # fsck.exfat, ntfsfix and ntfsinfo).
    for name, mb, kind, maker in (("quiet_fat32", 72, 0x0C, lambda p, n: fat_part(p, n, 32, "QUIETFAT")),
                                  ("quiet_exfat", 72, 0x07, lambda p, n: exfat_part(p, n, "QUIETEX")),
                                  ("quiet_ntfs", 40, 0x07, lambda p, n: ntfs_part(p, n, "QUIETNTFS"))):
        disk = OUT / f"{name}.img"
        sparse(disk, mb * MiB)
        run("sfdisk", "--no-reread", "--no-tell-kernel", "-q", str(disk),
            input=f"label: dos\nstart=2048, type={kind:x}\n".encode())
        part = OUT / f"{name}.part"; maker(part, mb * 2048 - 2048); splice(disk, part, 2048)
        made.append((name, disk, 2048))
    # 7. fx-usbstick round 2 card reader: a FAT16 card without a partition
    # table (as cameras format SD cards up to 2 GB) with HELLO.TXT.
    card = OUT / "card_fat16.img"; fat_part(card, 32 * 2048, 16, "CARD")
    made.append(("card_fat16", card, 0))
    for name, path, start in made:
        print(f"fixture {name}: {path.name} start={start} bytes={path.stat().st_size}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
