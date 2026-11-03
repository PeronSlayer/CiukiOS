#!/usr/bin/env python3
"""Authored three-track CD acceptance medium, with hashes for every input.

Multi-file CUE: cooked ISO data, then two distinct S16LE CD-DA tracks.
Master with a track-aware tool; never attach the BIN as a QEMU ISO.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import tempfile

from scripts.test import iso_directory


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def generate(directory):
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    # Keep mastering inputs independent of private game media and copyrighted music.
    with tempfile.TemporaryDirectory(prefix='cd-source-', dir=directory) as scratch:
        source = Path(scratch)
        (source / 'README.TXT').write_bytes(b'CiukiOS authored mixed-mode CD audio acceptance\r\n')
        data = iso_directory.build(source, directory / 'data.iso')
    audio = directory / 'audio.bin'
    sectors = 8 * 75
    tracks = [{'number': 1, 'type': 'MODE1/2048', 'index01_lba': 0,
               'sectors': data['size'] // 2048}]
    with audio.open('wb') as stream:
        stream.write(bytes(150 * 2352))
        for number in (2, 3):
            # Distinct stereo square waves; channel order and track changes are audible.
            period = 32 if number == 2 else 64
            second = b''.join(struct.pack('<hh', 6000 if i // period % 2 else -6000,
                                         3000 if i // (period + 16) % 2 else -3000)
                              for i in range(44100))
            for _ in range(8):
                stream.write(second)
            tracks.append({'number': number, 'type': 'AUDIO',
                           'index01_lba': tracks[0]['sectors'] + 150 + (number - 2) * sectors,
                           'sectors': sectors,
                           'pcm_sha256': hashlib.sha256(second * 8).hexdigest()})
    cue = directory / 'disc.cue'
    cue.write_text('FILE "data.iso" BINARY\n TRACK 01 MODE1/2048\n INDEX 01 00:00:00\n'
                   'FILE "audio.bin" BINARY\n TRACK 02 AUDIO\n INDEX 00 00:00:00\n'
                   ' INDEX 01 00:02:00\n TRACK 03 AUDIO\n INDEX 01 00:10:00\n', encoding='ascii')
    manifest = {'schema_version': 1, 'format': 'cue-multifile',
                'provenance': 'CiukiOS authored data and integer stereo square waves',
                'rate': 44100, 'channels': 2, 'sample_format': 'S16LE',
                'tracks': tracks, 'leadout_lba': tracks[-1]['index01_lba'] + sectors,
                'files': {p.name: {'bytes': p.stat().st_size, 'sha256': sha(p)}
                          for p in (cue, directory / 'data.iso', audio)},
                'data': data, 'runtime': 'physical track-aware drive; standard QEMU ide-cd unsupported'}
    (directory / 'manifest.json').write_text(json.dumps(manifest, indent=2, sort_keys=True) + '\n')
    return manifest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(generate(args.out), indent=2, sort_keys=True))
