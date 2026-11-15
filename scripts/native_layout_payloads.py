"""Deterministic detached native payload map; never select a generation.

Only the builder's explicit bundled set can move entries out of Programs.
Installed personal paths require ACCOUNT/OWNER planning, not this map.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STAGED = '/System/Assets/native-layout/payload-map.json'
BUNDLED = '/System/Assets/native-layout/bundled.lst'  # one legacy /Programs/<entry> per line, for the kernel planner
ANCHOR = '/System/Update/NLAY'
FOLDERS = json.loads((ROOT/'config/native-layout-folders.json').read_text())['folders']


def _inside(path, base):
    return path.casefold() == base.casefold() or path.casefold().startswith(base.casefold()+'/')


def _path(value):
    if (not isinstance(value, str) or not value.startswith('/') or len(value.encode()) >= 768 or
            any(not p or p in ('.', '..') or p[-1] in ' .' or
                any(ord(c) < 32 or c in '\\:*?"<>|' for c in p) for p in value[1:].split('/'))):
        raise ValueError('invalid payload path: '+str(value))
    return value


def destination(path, *, bundled=(), native_command=False):
    """Return (immutable folder ID, physical target), with complete components.

    This is a build-map projection, never a runtime pathname resolver. Both
    old and target paths remain data in the detached staging manifest.
    """
    _path(path)
    definitions = FOLDERS
    by_id = {f['id']: f for f in definitions}
    def physical(ident):
        p = by_id[ident]['path']
        return p.replace('Y', '/CiukiOS/System', 1) if p.startswith('Y') else (
            p.replace('S', '/CiukiOS/Shared', 1) if p.startswith('S') else p)
    if _inside(path, ANCHOR):
        return 65, path  # pinned physical replay anchors never need views
    if _inside(path, '/CiukiOS/Users') and path.casefold() != '/ciukios/users':
        raise ValueError('personal payload requires committed allocation')
    # Longer compatibility prefixes precede their ancestors.
    mappings = []
    for row in definitions:
        canonical = physical(row['id'])
        if canonical.startswith('/CiukiOS/') and '<' not in canonical:
            mappings.append((canonical,row['id']))
        if row['id'] in range(4, 33) or row['id'] in (3, 47, 84, 87, 88, 89):
            continue
        for alias in row['compatibility']:
            if '<' not in alias and alias != '/' and not physical(row['id']).startswith('P'):
                mappings.append((alias, row['id']))
    if _inside(path, '/Windows/Profiles') and not _inside(path, '/Windows/Profiles/Default') and not _inside(path, '/Windows/Profiles/All Users'):
        raise ValueError('personal payload requires committed allocation')
    if _inside(path, '/Windows/COMMAND'):
        ident = 46 if native_command else 84
        return ident, physical(ident)+path[len('/Windows/COMMAND'):]
    for alias, ident in sorted(mappings, key=lambda r: (-len(r[0]), r[0].casefold())):
        if _inside(path, alias):
            return ident, physical(ident)+path[len(alias):]
    for entry in bundled:
        _path(entry)
        if not _inside(entry, '/Programs') or entry.casefold() == '/programs':
            raise ValueError('bundled entry must name one Programs entry')
        if _inside(path, entry):
            return 47, physical(47)+path[len('/Programs'):]
    if _inside(path, '/Programs'):
        return 85, path
    # Root bootstrap and DOS-format protocol interfaces remain root entries.
    return (87 if path.casefold() in ('/boot.cfg', '/ciukildr') else 89), path


def manifest(sources, *, bundled=()):
    bundled=tuple(bundled)
    rows, targets = [], {}
    folded = set()
    for old, source in sorted(sources.items(), key=lambda pair: pair[0].casefold()):
        if old.casefold() in (STAGED.casefold(), BUNDLED.casefold()):
            continue
        if old.casefold() in folded:
            raise ValueError('duplicate folded payload path: '+old)
        folded.add(old.casefold())
        source = Path(source)
        with source.open('rb') as stream:
            native = stream.read(4) == b'\x7fELF'
        ident, target = destination(old, bundled=bundled, native_command=native)
        _path(target)
        if target.casefold() in targets:
            # NE/PE or shared/personal collisions require a reviewed plan.
            raise ValueError('native payload collision: '+old+' and '+targets[target.casefold()])
        targets[target.casefold()] = old
        with source.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        rows.append(dict(source=old, target=target, folder_id=ident,
                         bytes=source.stat().st_size, sha256=digest))
    data = (json.dumps(dict(schema='native-payload-map-1', active_layout=0, target_layout=1,
                            migration_enabled=False, files=rows), sort_keys=True,
                       separators=(',', ':'), ensure_ascii=True)+'\n').encode('ascii')
    read_manifest(data)
    return data


def read_manifest(data):
    def unique(pairs):
        result={}
        for key,value in pairs:
            if key in result:raise ValueError('duplicate payload map key')
            result[key]=value
        return result
    value=json.loads(data,object_pairs_hook=unique)
    if (not isinstance(value,dict) or set(value)!={'schema','active_layout','target_layout','migration_enabled','files'} or
            value['schema']!='native-payload-map-1' or type(value['active_layout']) is not int or value['active_layout']!=0 or
            type(value['target_layout']) is not int or value['target_layout']!=1 or value['migration_enabled'] is not False or
            not isinstance(value['files'],list)):
        raise ValueError('unsupported detached payload map')
    sources,targets=set(),set()
    for row in value['files']:
        if not isinstance(row,dict) or set(row)!={'source','target','folder_id','bytes','sha256'}:
            raise ValueError('malformed payload projection')
        source,target=_path(row['source']),_path(row['target'])
        if (source.casefold() in sources or target.casefold() in targets or type(row['folder_id']) is not int or
                type(row['bytes']) is not int or not 0<=row['bytes']<=0xffffffff or
                not isinstance(row['sha256'],str) or len(row['sha256'])!=64 or
                any(c not in '0123456789abcdef' for c in row['sha256'])):
            raise ValueError('duplicate/invalid payload projection')
        bundled=('/Programs/'+source.split('/')[2],) if row['folder_id']==47 and source.casefold().startswith('/programs/') else ()
        if destination(source,bundled=bundled,native_command=row['folder_id']==46)!=(row['folder_id'],target):
            raise ValueError('untyped payload destination')
        sources.add(source.casefold());targets.add(target.casefold())
    if [r['source'].casefold() for r in value['files']]!=sorted(sources):
        raise ValueError('unsorted payload map')
    canonical=(json.dumps(value,sort_keys=True,separators=(',',':'),ensure_ascii=True)+'\n').encode('ascii')
    if data!=canonical:raise ValueError('noncanonical payload map')
    return value


def stage(sources, folder, *, bundled=(), exclude=()):
    """Write only build scratch; callers install this as inert system data."""
    excluded={path.casefold() for path in exclude}
    data = manifest({path:source for path,source in sources.items() if path.casefold() not in excluded}, bundled=bundled)
    folder = Path(folder); folder.mkdir(parents=True, exist_ok=True)
    target = folder/'payload-map.json'; target.write_bytes(data)
    sources[STAGED] = target
    # fx-layout-exec: the kernel has no JSON reader; its planner takes the bundled entries from this list.
    entries = sorted({_path(entry) for entry in bundled}, key=str.casefold)
    if len(entries) > 96 or any(len(entry) >= 64 for entry in entries):
        raise ValueError('bundled program list exceeds the kernel planner bounds')
    listing = folder/'bundled.lst'; listing.write_bytes(''.join(entry+'\n' for entry in entries).encode('ascii'))
    sources[BUNDLED] = listing
    return dict(active_layout=0, migration_enabled=False, staged_path=STAGED,
                staged_sha256=hashlib.sha256(data).hexdigest(), staged_bytes=len(data))
