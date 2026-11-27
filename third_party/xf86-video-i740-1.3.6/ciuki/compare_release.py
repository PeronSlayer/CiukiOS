#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read-only release/tag comparison, not an archive authenticity assertion."""
import argparse
import bz2
import hashlib
import io
import json
from pathlib import Path
import tarfile

ROOT = Path(__file__).resolve().parent.parent
PREFIX = 'xf86-video-i740-1.3.6'
MAX_ARCHIVE_BYTES = 16 * 1024 * 1024
MAX_MEMBER_BYTES = 4 * 1024 * 1024
MAX_TOTAL_BYTES = 16 * 1024 * 1024
MAX_MEMBERS = 256
MAX_TAR_BYTES = MAX_TOTAL_BYTES + MAX_MEMBERS * 1024 + 10240
TAG_ONLY = {'.gitignore', 'autogen.sh'}
GENERATED = {'configure', 'config.h.in', 'Makefile.in', 'src/Makefile.in',
             'man/Makefile.in', 'ChangeLog', 'INSTALL'}


def compare_release(path):
    record = json.loads((ROOT / 'UPSTREAM.json').read_text())
    expected = {}
    for name, blob in record['git_blobs'].items():
        data = (ROOT / 'upstream' / name).read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        git_id = hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()
        if digest != record['files']['upstream/' + name] or git_id != blob:
            raise ValueError(f'retained tag file mismatch: {name}')
        expected[name] = digest
    with Path(path).open('rb') as stream:
        original = stream.read(MAX_ARCHIVE_BYTES + 1)
    if len(original) > MAX_ARCHIVE_BYTES:
        raise ValueError('archive exceeds size bound')
    # Bound decompression before tarfile processes PAX/GNU metadata too.
    decoder = bz2.BZ2Decompressor()
    expanded = decoder.decompress(original, max_length=MAX_TAR_BYTES + 1)
    if len(expanded) > MAX_TAR_BYTES:
        raise ValueError('archive exceeds expanded-tar bound')
    if not decoder.eof or decoder.unused_data:
        raise ValueError('incomplete or trailing bzip2 stream')
    files, seen, total = {}, set(), 0
    # No extraction: names and member types are checked before any file read.
    with tarfile.open(fileobj=io.BytesIO(expanded), mode='r:') as archive:
        for index, member in enumerate(archive):
            if index >= MAX_MEMBERS:
                raise ValueError('archive exceeds member-count bound')
            name = member.name
            if member.isdir() and name.endswith('/'):
                name = name[:-1]
            parts = name.split('/')
            if (parts[0] != PREFIX or any(p in ('', '.', '..') for p in parts)
                    or '\\' in name or name in seen):
                raise ValueError(f'noncanonical or duplicate member: {member.name}')
            seen.add(name)
            if member.isdir():
                continue
            if not member.isfile() or len(parts) < 2 or member.sparse is not None:
                raise ValueError(f'unsupported member type: {name}')
            total += member.size
            if member.size < 0 or member.size > MAX_MEMBER_BYTES or total > MAX_TOTAL_BYTES:
                raise ValueError(f'archive exceeds expanded-size bound: {name}')
            with archive.extractfile(member) as stream:
                data = stream.read(MAX_MEMBER_BYTES + 1)
            if len(data) != member.size:
                raise ValueError(f'incomplete member: {name}')
            relative = '/'.join(parts[1:])
            digest = hashlib.sha256(data).hexdigest()
            if relative in expected:
                git_id = hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()
                if digest != expected[relative] or git_id != record['git_blobs'][relative]:
                    raise ValueError(f'release/tag mismatch: {relative}')
            files[relative] = digest
        # tarfile stops at the first zero header. Do not silently omit a
        # concatenated tar or other nonzero payload after that terminator.
        tail = expanded[archive.offset:]
        if len(tail) < 1024 or any(tail):
            raise ValueError('missing tar terminator or trailing tar payload')
    missing = (expected.keys() - TAG_ONLY | GENERATED) - files.keys()
    if missing:
        raise ValueError('missing release files: ' + ', '.join(sorted(missing)))
    return {
        'status': 'source-comparison-only; original release provenance still required',
        'archive_sha256': hashlib.sha256(original).hexdigest(),
        'tag_commit': record['commit'],
        'matching_tag_files': sorted(expected.keys() & files.keys()),
        'omitted_tag_only_files': sorted(expected.keys() - files.keys()),
        'release_only_files': sorted(files.keys() - expected.keys()),
        'files': {'upstream/' + name: digest for name, digest in sorted(files.items())},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    args = parser.parse_args()
    try:
        result = compare_release(args.archive)
    except (OSError, ValueError, tarfile.TarError, EOFError) as error:
        parser.exit(1, f'release comparison refused: {error}\n')
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
