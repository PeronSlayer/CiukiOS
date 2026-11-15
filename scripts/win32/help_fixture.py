"""Authored whole-viewer runtime acceptance payload; never an OS build/run."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import runpy
import subprocess

ROOT = Path(__file__).resolve().parents[2]
INSTALL = '/System/Win32/Fixtures/Help'
SOURCE = ROOT / 'tests/host/win32/wine/whole_viewer.c'


def inputs():
    from scripts.win32.wine_upper import sha
    paths = (Path(__file__), SOURCE, ROOT/'tests/host/desktop/help_fixtures.py',
             ROOT/'tests/host/win32/wine/help_fixtures.py')
    return {str(p.relative_to(ROOT)): sha(p) for p in paths}


def verify(output):
    from scripts.win32.wine_upper import sha
    folder = Path(output)/'fixtures'
    record = json.loads((folder/'manifest.json').read_text())
    if record['inputs'] != inputs() or set(record['files']) != {'whole-viewer.exe','authored.hlp','authored.chm'}:
        raise ValueError('Help acceptance fixture recipe differs')
    for name,digest in record['files'].items():
        if sha(folder/name) != digest:
            raise ValueError('Help acceptance fixture changed: '+name)
    return record


def build(output):
    from scripts.win32.wine_upper import dump, sha
    formats=runpy.run_path(str(ROOT/'tests/host/desktop/help_fixtures.py'))
    hlp,chm=formats['hlp'],formats['chm']
    binary_members=runpy.run_path(str(ROOT/'tests/host/win32/wine/help_fixtures.py'))['binary_members']
    output=Path(output);folder=output/'fixtures';folder.mkdir(exist_ok=True)
    try:
        return verify(output)
    except (OSError,ValueError,KeyError):
        pass
    source=output/'source';objects=output/'objects'
    obj=folder/'whole-viewer.obj';exe=folder/'whole-viewer.exe'
    subprocess.run(['clang','--target=i686-windows','-D__WINESRC__','-D__WINE_PE_BUILD','-march=pentiumpro',
                    '-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-sse','-mno-sse2','-mno-mmx',
                    '-O1','-Wall','-Wextra','-Werror','-Wno-pragma-pack',
                    '-I'+str(source/'include'),'-I'+str(objects/'include'),'-I'+str(source/'include/msvcrt'),
                    '-c',str(SOURCE),'-o',str(obj)],check=True)
    subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/subsystem:windows,4.0',
                    '/nodefaultlib','/safeseh:no','/fixed','/base:0x400000','/timestamp:0',
                    '/out:'+str(exe),str(obj),
                    *(str(objects/'dlls'/n/'i386-windows'/('lib'+n+'.a'))
                      for n in ('kernel32','user32','gdi32','msvcrt'))],check=True)
    obj.unlink()
    (folder/'authored.hlp').write_bytes(hlp(rich=True,keywords=True))
    members=binary_members()
    members['/first.htm']=b'<html><head><title>First topic</title><style>body{margin:0;background:#123456}</style></head><body>Authored first topic</body></html>'
    members['/sub/second.htm']=b'<html><head><title>Second topic</title></head><body>Related destination</body></html>'
    (folder/'authored.chm').write_bytes(chm(compressed=True,extras=members))
    record={'inputs':inputs(),'files':{name:sha(folder/name) for name in
            ('whole-viewer.exe','authored.hlp','authored.chm')},'runtime_qualified':False}
    dump(folder/'manifest.json',record)
    return record
