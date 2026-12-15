#!/usr/bin/env python3
"""Bind the host planner regression to actual, hash-checked build outputs.

Only read the ISO and disk image; keep a few geometry numbers, never copies.
The C harness reads CDMANIFE.JSN and the source files from the ISO itself.
"""
# SPDX-License-Identifier: GPL-2.0-only
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import build_cd as cd


def main():
    out, iso, image = map(Path, sys.argv[1:])
    manifest = json.loads((image.parent / 'build-manifest.json').read_text())
    cd_manifest = json.loads((iso.parent / 'cd-manifest.json').read_text())
    iso_sha, image_sha = cd.sha256_file(iso), cd.sha256_file(image)
    cd.require(iso_sha == cd_manifest['iso']['sha256'], 'real ISO differs from cd-manifest.json')
    cd.require(image_sha == manifest['image_sha256'], 'real disk image differs from build-manifest.json')
    with iso.open('rb') as stream:
        root = cd.read_block(stream, 16)[156:190]
        files = {}
        cd.iso_tree(stream, cd.both32(root, 2, 'root'), cd.both32(root, 10, 'root'), '', files, [])
        extent, size = files['CDMANIFE.JSN']
        stream.seek(extent * cd.CD_BLOCK)
        on_disc = json.loads(stream.read(size))
        cd.require(on_disc['build']['disk_image_sha256'] == image_sha, 'ISO/disk image release mismatch')
        cd.require(on_disc['boot_image']['image_layout'] == 1, 'real regression needs the native-layout CD')
        boot = files['CIUKBOOT.IMG'][0] * cd.CD_BLOCK
        stream.seek(boot)
        mbr = stream.read(512)
        part, sectors = struct.unpack_from('<II', mbr, 454)
        cd.require(mbr[510:] == b'\x55\xaa' and part and sectors, 'invalid real CD boot MBR')
        stream.seek(boot + part * 512)
        cd_bpb = stream.read(512)
    with image.open('rb') as stream:
        mbr = stream.read(512)
        stream.seek(struct.unpack_from('<I', mbr, 454)[0] * 512)
        disk_bpb = stream.read(512)
    cd.require(cd_bpb[510:] == disk_bpb[510:] == b'\x55\xaa', 'invalid FAT boot sector')
    (out / 'real-media.txt').write_text(f'{boot // 512 + part} {sectors} {extent * cd.CD_BLOCK} {size}\n')
    print(f'Real ISO SHA-256: {iso_sha}\nReal disk SHA-256: {image_sha}')


if __name__ == '__main__':
    main()
