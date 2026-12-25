#!/usr/bin/env python3
"""Small synthetic CD source, using the actual on-disc f9-01 manifest schema."""
# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import json
from pathlib import Path
import sys
out = Path(sys.argv[1])
root = Path(__file__).resolve().parents[2]
components = json.loads((root/'config/cd-components.json').read_text())['components']
system_components = {c['id'] for c in components if c.get('system_component', False)}
required_paths = {'/system/licenses/jitterentropy-LICENSE.txt': 'jitterentropy',
                  '/system/licenses/lwip-LICENSE.txt': 'lwip',
                  '/System/firmware/R100_cp.bin': 'radeon-firmware'}
def annotate(records):
    for record in records:
        record['system_component'] = record['component'] in system_components
if '--native' in sys.argv:
    import importlib.util
    root = Path(__file__).resolve().parents[2]
    spec = importlib.util.spec_from_file_location('setup_image', root/'scripts/native_layout_image.py')
    image = importlib.util.module_from_spec(spec); spec.loader.exec_module(image)
    paths = ['/Documents/Pictures/Wallpapers/ciuki.bmp', '/Documents/Developer/API/ciuki-abi.h.txt',
             '/system/VMM.ELF', '/System/NETWORK.INI', '/System/HWPROF.CFG', '/System/DOSBOOT.CFG', '/System/DOS/KERNEL.SYS',
             '/System/DOS/COMMAND.COM', '/system/SFC.LST', '/system/SETUP.LST', '/System/BUILD.TXT',
             '/System/Win32/kernel32.dll', '/System/Win16/KRNL386.EXE', '/System/Services/accounts',
             '/system/licenses/GPL-2.0.txt', '/system/fonts/ui.ttf', '/system/icons/computer.png',
             '/System/hwids/pci.ids', '/System/Security/Registry/Machine/SYSTEM.CRG',
             '/WINDOWS/SYSTEM/KERNEL32.DLL', '/WINDOWS/FONTS/arial.ttf',
             '/WINDOWS/WIN.INI', '/WINDOWS/COMMAND/EDIT.COM', '/WINDOWS/COMMAND/ls',
             '/WINDOWS/Start Menu/Programs/Tools.lnk', '/Windows/Profiles/Default/Settings/desktop.cfg',
             '/Programs/terminal/terminal', '/Programs/ThirdParty/readme.txt',
             '/Program Files/Common Files/shared.dll', '/Documents/Readme.txt',
             '/Documents/Desktop/Welcome.lnk', '/Documents/Music/tune.mid', '/tmp/keep.txt',
             '/System/tests/lua-5.4.8-tests/probe.txt']
    paths.extend(required_paths)
    paths.extend(f'/System/tests/aliases/ciuki-{i:03}.h.txt' for i in range(1,20))
    paths.extend('/System/tests/aliases/'+name for name in ('ciuki-present_abi.h.txt','ciuki-priority.h.txt'))
    paths.append('/System/tests/high/longname hint.txt')
    raw = out/'native-source'; raw.mkdir(exist_ok=True)
    sources = {}
    for i,p in enumerate(paths):
        source=raw/str(i); source.write_text(p); sources[p]=source
    cfg=raw/'cfg'; cfg.write_text('version=1 serial=1 setup=1\n'); sources['/system/BOOT.CFG']=cfg
    release=raw/'release'; release.write_text('{"disk_image_sha256":"'+'1'*64+'"}\n'); sources['/system/RELEASE.JSON']=release
    _, dirs, marker, report=image.plan(sources, set(), bundled=['/Programs/terminal'],
                                      is_native=lambda p: p==sources['/WINDOWS/COMMAND/ls'])
    mark=raw/'marker'; mark.write_bytes(marker); sources[image.MARKER]=mark; report['placed'][image.MARKER]=image.MARKER
    records=[]
    for logical,source in sources.items():
        physical=report['placed'][logical]
        host='system'+physical[7:] if physical.startswith('/System/') else physical[1:]
        target=out/'C'/host; target.parent.mkdir(parents=True,exist_ok=True); target.write_bytes(source.read_bytes())
        records.append(dict(path=logical,physical_path=physical,size=source.stat().st_size,
                            sha256=hashlib.sha256(source.read_bytes()).hexdigest(),component=required_paths.get(logical,'system'),attributes=32))
    records.sort(key=lambda f:f["physical_path"])
    annotate(records)
    for directory in dirs:
        host='system'+directory[7:] if directory.startswith('/System/') else 'system' if directory=='/System' else directory[1:]
        (out/'C'/host).mkdir(parents=True,exist_ok=True)
    loader=(out/'loader.bin').read_bytes()
    (out/'D').mkdir(exist_ok=True); (out/'D/CIUKBOOT.IMG').write_bytes(bytes(512)+loader)
    archive=b'corresponding sources fixture\n'
    (out/'D/SOURCES').mkdir(exist_ok=True)
    (out/'D/SOURCES/CIUKIOS.ZIP').write_bytes(archive)
    manifest=dict(schema_version=1,build=dict(disk_image_sha256='1'*64,loader_sha256=hashlib.sha256(loader).hexdigest()),
                  boot_image=dict(image_layout=1,iso_path='CIUKBOOT.IMG',bytes=512+len(loader),
                  boot_options=cfg.read_text(),boot_cfg_template='version=1 serial=1\n',
                  boot_cfg_sha256=hashlib.sha256(b'version=1 serial=1\n').hexdigest(),files=records,
                  directories=[dict(path=p,attributes=22 if p=='/System' else 16,component='system')
                               for p in sorted(dirs,key=lambda p:(p.count('/'),p))]),iso_tree=[dict(
                      path='SOURCES/CIUKIOS.ZIP',physical_path='/CiukiOS/System/Sources/CIUKIOS.ZIP',
                      size=len(archive),sha256=hashlib.sha256(archive).hexdigest(),attributes=32)])
    (out/'D/CDMANIFE.JSN').write_text(json.dumps(manifest,sort_keys=True))
    # Generated network settings intentionally differ from their source payload.
    (out/'logical.txt').write_text(''.join(p+'\n' for p in paths if p.lower()!='/system/network.ini'))
    print('PASS native Setup fixture: image planner, pinned anchors, native command and bundled entry views')
    sys.exit(0)
(out / 'C/system').mkdir(parents=True, exist_ok=True)
(out / 'D/SOURCES').mkdir(parents=True, exist_ok=True)
records = []
def put(path, data, component='system', attributes=32):
    native_path = 'system' + path[6:] if path[:6].lower() == 'system' and path[6:7] in ('', '/') else path
    (out / 'C' / native_path).parent.mkdir(parents=True, exist_ok=True)
    (out / 'C' / native_path).write_bytes(data)
    records.append(dict(path='/' + path, size=len(data), sha256=hashlib.sha256(data).hexdigest(), component=component, attributes=attributes))
for i in range(220):
    put(f'Tree/Directory {i % 9}/Long filename number {i:03d}.bin', bytes((i + j) % 256 for j in range(4100 if i % 7 == 0 else i * 3)), attributes=33 if i % 2 else 38)
for i in range(1,20):
    put(f'system/tests/aliases/ciuki-{i:03}.h.txt', b'alias regression\n')
for name in ('ciuki-present_abi.h.txt','ciuki-priority.h.txt'):
    put('system/tests/aliases/'+name,b'alias regression\n')
records[0]['component'] = 'lwip'
records[1]['component'] = 'jitterentropy'
records[2]['component'] = 'radeon-firmware'
annotate(records)
put('system/NETWORK.INI', b'enabled=0\n')
put('system/RELEASE.JSON', b'{"disk_image_sha256":"' + b'1' * 64 + b'"}\n')
put('system/BOOT.CFG', b'version=1 serial=1 setup=1\n')
# These must never be copied, even if a future manifest includes them.
put('SYSTEM/PAGEFILE.SWP', b'never copy a live swap file')
put('Optional/DOS component.txt', b'DOS personality', 'dos-unified')
put('Games/CIUKIGAM.IMG', b'synthetic shareware image fixture', 'games')
# Sparse read-only source makes the 1 GiB destination fail preflight without
# allocating a large host buffer or copying a disk image.
huge = out / 'C/Optional/Too large.bin'
with huge.open('wb') as f:
    f.truncate(1024 * 1024 * 1024)
zero = bytes(65536)
digest = hashlib.sha256()
for _ in range(16384):
    digest.update(zero)
records.append(dict(path='/Optional/Too large.bin', size=1024*1024*1024,
                    sha256=digest.hexdigest(), component='devtools', attributes=32))
source = b'corresponding sources fixture\n'
(out / 'D/SOURCES/CIUKIOS.ZIP').write_bytes(source)
loader = (out / 'loader.bin').read_bytes()
(out / 'D/CIUKBOOT.IMG').write_bytes(bytes(512) + loader)
directories = [dict(path='/Empty directory', attributes=16, component='system'),
               dict(path='/System', attributes=16, component='system')]
(out / 'C/Empty directory').mkdir(exist_ok=True)
manifest = dict(schema_version=1, build=dict(disk_image_sha256='1' * 64, loader_sha256=hashlib.sha256(loader).hexdigest()), boot_image=dict(iso_path='CIUKBOOT.IMG', bytes=512+len(loader), boot_options='version=1 serial=1 setup=1\n', boot_cfg_template='version=1 serial=1\n', boot_cfg_sha256=hashlib.sha256(b'version=1 serial=1\n').hexdigest(), files=records, directories=directories), iso_tree=[dict(path='SOURCES/CIUKIOS.ZIP', size=len(source), sha256=hashlib.sha256(source).hexdigest())])
(out / 'D/CDMANIFE.JSN').write_text(json.dumps(manifest, sort_keys=True))
print('PASS libsetup source fixture: 220 long-name files, attributes, nested/empty directories, optional DOS and sources')
