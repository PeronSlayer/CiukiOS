#!/usr/bin/env python3
"""Import the exact NV 2.1.17 archive after authenticating shared tag files.

No download, timestamp, index change or generated-code modification. Run the
view generator and host gates afterwards. The archive stays in third_party/.
"""
from pathlib import Path, PurePosixPath
import hashlib
import json
import shutil
import sys
import tarfile

ROOT=Path(__file__).resolve().parent.parent
NAME='xf86-video-nv-2.1.17.tar.bz2'
PREFIX='xf86-video-nv-2.1.17/'

def main():
    if len(sys.argv)!=2:
        raise SystemExit(f'usage: {sys.argv[0]} <local path to {NAME}>')
    archive=Path(sys.argv[1])
    if archive.name!=NAME or not archive.is_file():
        raise SystemExit(f'exact release archive unavailable: {archive}')
    if archive.stat().st_size>4*1024*1024:
        raise SystemExit('unexpectedly large release archive')
    data=archive.read_bytes()
    record=json.loads((ROOT/'UPSTREAM.json').read_text())
    digest=hashlib.sha256(data).hexdigest()
    if record.get('archive_sha256') and digest!=record['archive_sha256']:
        raise SystemExit('archive SHA-256 differs from the pinned value')
    files={}
    with tarfile.open(archive,'r:bz2') as source:
        for member in source.getmembers():
            if member.isdir():
                continue
            path=PurePosixPath(member.name)
            if (not member.isfile() or not member.name.startswith(PREFIX) or '..' in path.parts or
                path.as_posix()!=member.name or member.size>2*1024*1024):
                raise SystemExit(f'non-regular or unsafe archive member: {member.name}')
            name=member.name[len(PREFIX):]
            if not name or name in files:
                raise SystemExit(f'duplicate/empty archive member: {name}')
            content=source.extractfile(member).read()
            expected=record['git_blobs'].get(name)
            actual=hashlib.sha1(b'blob '+str(len(content)).encode()+b'\0'+content).hexdigest()
            if expected and actual!=expected:
                raise SystemExit(f'release/tag source mismatch: {name}')
            files[name]=content
            if sum(map(len,files.values()))>16*1024*1024:
                raise SystemExit('unexpectedly large expanded release')
    required={'COPYING','configure.ac','src/Makefile.am','src/nv_const.h'}
    # git_blobs stores full source paths. Every NV03 unit/header is required.
    required|={name for name in record['git_blobs'] if name.startswith('src/riva_')}
    if not required<=files.keys():
        raise SystemExit(f'incomplete release: missing {sorted(required-files.keys())}')
    # All validation precedes replacing this task's vendor source directory.
    upstream=ROOT/'upstream'
    if upstream.exists():
        shutil.rmtree(upstream)
    for name,content in files.items():
        dest=upstream/name
        dest.parent.mkdir(parents=True,exist_ok=True)
        dest.write_bytes(content)
    if archive.resolve()!=(ROOT/NAME).resolve():
        (ROOT/NAME).write_bytes(data)
    record['archive_sha256']=digest
    record['archive_status']='Exact X.Org release archive imported; shared release-tag blobs match.'
    record['files']={'upstream/'+name:hashlib.sha256(content).hexdigest() for name,content in sorted(files.items())}
    (ROOT/'UPSTREAM.json').write_text(json.dumps(record,indent=2)+'\n')
    sums={NAME:digest,**record['files']}
    (ROOT/'SHA256SUMS').write_text(''.join(f'{value}  {name}\n' for name,value in sorted(sums.items())))
    print(f'{NAME}: SHA-256 {digest}; {len(files)} files, release-tag overlap authenticated')

if __name__=='__main__':
    main()
