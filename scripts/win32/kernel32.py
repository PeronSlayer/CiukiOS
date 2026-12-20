"""Build the original kernel32 facade and census-sized W21 remainder."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
from scripts.win32 import stubs,stub_signatures,win98_exports
ROOT=Path(__file__).resolve().parents[2]
FORWARDS={name:'ntdll.'+target for name,target in {
    'InitializeCriticalSection':'RtlInitializeCriticalSection',
    'EnterCriticalSection':'RtlEnterCriticalSection',
    'LeaveCriticalSection':'RtlLeaveCriticalSection',
    'DeleteCriticalSection':'RtlDeleteCriticalSection',
    'RaiseException':'RaiseException', 'RtlUnwind':'RtlUnwind',
    'SetUnhandledExceptionFilter':'SetUnhandledExceptionFilter',
    'UnhandledExceptionFilter':'UnhandledExceptionFilter',
    # f5-15B: Windows 95/98 KERNEL32 forwards these to NTDLL; DirectX 3
    # DXSETUP.EXE (Diablo shareware CD) imports KERNEL32!RtlZeroMemory.
    'RtlFillMemory':'RtlFillMemory','RtlMoveMemory':'RtlMoveMemory','RtlZeroMemory':'RtlZeroMemory',
}.items()}
# f5-20A: the LZ expansion API is implemented once, by the CiukiOS LZ32
# facade; KERNEL32 forwards the names the reused Wine DLLs bind there.
FORWARDS.update({name:'lz32.'+name for name in ('LZClose','LZCopy','LZOpenFileW','LZRead','LZSeek')})
UPPER=ROOT/'config/wine-upper.json'
def upper_decisions(dll):
    """core-implement/core-w21-stub decisions of the reused Wine DLLs owned by `dll`."""
    rows={}
    for e in json.loads(UPPER.read_text())['decisions']:
        # The f5-14B decision table (f5-20C added audit 'f5-20b'/'f5-20c' rows).
        if e.get('audit','f5-14b')!='f5-14b':continue
        if e['owner']==dll and e['action'] in ('core-implement','core-w21-stub'):
            row=rows.setdefault(e['name'],{'name':e['name'],'action':e['action'],'rule':e['rule'],
                                           'importers':set(),'symbols':set()})
            row['importers'].add(e['importer']);row['symbols'].add(e['symbol'])
    return [dict(r,importers=sorted(r['importers']),symbols=sorted(r['symbols'])) for _,r in sorted(rows.items())]
# Required lock entry points are implemented on F1-84, including names outside the census.
REQUIRED_VFS={'LockFile','LockFileEx','UnlockFile','UnlockFileEx'}
# f5-20B (directive f5-20 amendment 1): the former Windows 9x Unicode
# refusals are functional over the ANSI core; none is a returning stub.
UNICODE_STUBS=set()
# fx-gap61 w32r4: WINAPIV (cdecl) exports of the Windows 9x KERNEL32 internals
# (sdk/win32/kernel32/w9xint.c); the caller removes their arguments.
CDECL_EXPORTS=('k32wsprintfA','SSCall','_DebugOut','_DebugPrintf','dprintf')
# BOOL-returning critical-section APIs are wrappers, including the BOOLEAN
# to BOOL widening; VOID APIs can forward to the ntdll operations.
def link_order(objects):
    """A stable topological order: each object follows the objects that define the symbols it declares weak, so a
    definition always precedes the MinGW weak externals (with their per-object default aliases) that name it.
    A cycle falls back to the original order for the objects involved."""
    weak={}; definer={}
    for obj in objects:
        nm=subprocess.run(['llvm-nm',obj],capture_output=True,text=True,check=True).stdout
        for kind,name in re.findall(r'^[0-9a-fA-F ]{8,} ([WT]) (\S+)$',nm,re.M):
            if kind=='W':weak.setdefault(obj,set()).add(name)
            else:definer.setdefault(name,obj)
    needs={o:{definer[n] for n in weak.get(o,()) if n in definer and definer[n]!=o} for o in objects}
    done=[]; placed=set(); left=list(objects)
    while left:
        ready=next((o for o in left if needs[o]<=placed),left[0])
        done.append(ready); placed.add(ready); left.remove(ready)
    return done


def build(out,base,flags):
    out=Path(out);core=ROOT/'sdk/win32';objects=[];exports={};wide=[]
    for source in sorted((core/'kernel32').glob('*.c'))+sorted((core/'kernel32').glob('*.S')):
        obj=out/('kernel32-'+source.stem+source.suffix+'.obj')
        subprocess.run(['clang',*flags,'-c',str(source),'-o',str(obj)],check=True)
        objects.append(str(obj))
        nm=subprocess.run(['llvm-nm','--defined-only',str(obj)],capture_output=True,text=True,check=True).stdout
        # fx-gap61 w32r4: the WINAPIV exports of the Windows 9x KERNEL32 (w9xint.c).
        for name in CDECL_EXPORTS:
            if re.search(r'\bT _'+re.escape(name)+r'\s*$',nm,re.M):exports[name]=name
        for name,bytes_ in re.findall(r'\bT _([A-Za-z_][A-Za-z0-9_]*)@(\d+)\s*$',nm,re.M):
            if name.startswith('k32_'):continue
            exports[name]=f'_{name}@{bytes_}'
            if name.endswith('W'):
                subprocess.run(['llvm-objcopy','--redefine-sym',f'_{name}@{bytes_}=_w32_real_{name}@{bytes_}',str(obj)],check=True)
                wide.append((name,int(bytes_)))
    wrappers=[stub_signatures.DECLARATIONS,
        '__declspec(dllimport) int w32_shim_w_stub(const char *);']
    for i,(name,bytes_) in enumerate(wide):
        wrappers.append(stub_signatures.wide_gate('kernel32.dll',name,bytes_,i))
    source=out/'kernel32-wide.c';source.write_text('\n'.join(wrappers)+'\n')
    obj=out/'kernel32-wide.obj'
    subprocess.run(['clang',*flags,'-c',str(source),'-o',str(obj)],check=True);objects.append(str(obj))
    imported=stubs.imports((ROOT/'docs/design/research/win32-layer-2026-10-14.md').read_text())['kernel32.dll']
    imported|=stubs.imports((ROOT/'docs/design/win32-census/fixtures.txt').read_text()).get('kernel32.dll',set())
    imported|=stubs.acceptance_imports('kernel32.dll')  # f5-15B
    # fx-w32exports: every Windows 98 SE KERNEL32 export (win98_exports).
    imported|=win98_exports.names('kernel32.dll')
    lacking=win98_exports.implemented('kernel32.dll')-exports.keys()
    if lacking:raise ValueError('kernel32 lacks Windows 98 implementations: '+', '.join(sorted(lacking)))
    aliases={}
    for name,target in win98_exports.KERNEL32_ALIASES.items():
        if target not in exports:raise ValueError('kernel32 alias target missing: '+target)
        aliases[name]=exports[target]
    imported|=aliases.keys()
    missing=sorted((imported|REQUIRED_VFS)-exports.keys()-FORWARDS.keys()-aliases.keys())
    pins=win98_exports.KERNEL32_ORDINALS
    pin=lambda name:f' @{pins[name]} NONAME' if name in pins else ''
    stub=['/* SPDX-License-Identifier: LGPL-2.1-or-later */',stub_signatures.DECLARATIONS]
    definitions=['; SPDX-License-Identifier: LGPL-2.1-or-later','LIBRARY kernel32.dll','EXPORTS']
    definitions += ['    '+name+'='+value+pin(name) for name,value in sorted(exports.items())]
    definitions += ['    '+name+'='+value for name,value in sorted(FORWARDS.items()) if name not in exports]
    definitions += ['    '+name+'='+value for name,value in sorted(aliases.items())]
    for i,name in enumerate(missing):
        body,target,audit=stub_signatures.body('kernel32.dll',name,f'missing_{i}',i)
        stub.append(body)
        definitions.append(f'    {name}={target}'+pin(name))
    (out/'kernel32-remainder.c').write_text('\n'.join(stub)+'\n')
    obj=out/'kernel32-remainder.obj'
    subprocess.run(['clang',*flags,'-c',str(out/'kernel32-remainder.c'),'-o',str(obj)],check=True);objects.append(str(obj))
    definition=out/'kernel32.def';definition.write_text('\n'.join(definitions)+'\n')
    resource_source=out/'kernel32-version.rc'
    resource_source.write_text((out/'generated/kernel32.rc').read_text().replace('CiukiOS placeholder kernel32.dll','CiukiOS kernel32'))
    resource=out/'kernel32-version.res'
    subprocess.run(['llvm-rc','/fo',str(resource),str(resource_source)],check=True)
    image=out/'kernel32.dll'
    # 2026-12-20 (lead): a unit that defines a symbol other units only declare weak (MinGW weak externals with a
    # per-object default alias, e.g. ndisdev.c's k32_ndisdev_handle declared weak in core.c and files.c) is linked
    # before them; lld-link otherwise reports a duplicate symbol when two different weak defaults come first.
    objects=link_order(objects)
    subprocess.run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no','/timestamp:0',
        '/incremental:no','/fixed','/base:'+hex(base),'/def:'+str(definition),'/out:'+str(image),
        '/map:'+str(out/'kernel32.map'),*objects,str(resource),str(out/'ntdll.lib')],check=True)
    from scripts.win32 import symtab  # fx-hlfps: the profiler's function names
    symtab.embed(image,out/'kernel32.map')
    raw=image.read_bytes();pe=struct.unpack_from('<I',raw,60)[0];size=struct.unpack_from('<I',raw,pe+80)[0]
    coverage=[]
    for name in sorted(imported):
        row={'name':name,'status':'W21 returning Unicode stub (120)' if name in UNICODE_STUBS else 'implemented' if name in exports else 'forwarder '+FORWARDS[name] if name in FORWARDS else 'alias '+aliases[name] if name in aliases else 'W21 typed failure'}
        if name in pins:row['ordinal']=pins[name]
        if name in missing:
            _,_,audit=stub_signatures.body('kernel32.dll',name,'audit',0)
            row['failure']=audit['failure'];row['abi']=audit
            if audit['failure'].startswith('nonreturning'):row['status']='W21 nonreturning stub'
        coverage.append(row)
    upper=[]
    for row in upper_decisions('kernel32.dll'):
        name=row['name']
        if name not in exports and name not in FORWARDS:
            raise ValueError('kernel32 lacks the decided reused-DLL export '+name)
        status='W21 typed failure' if row['action']=='core-w21-stub' else 'forwarder '+FORWARDS[name] if name in FORWARDS else 'implemented'
        upper.append(dict(row,status=status))
    (out/'kernel32-coverage.json').write_text(json.dumps({'schema':1,'scope':'provisional research union plus authored fixtures; original acceptance media absent','exports':coverage,'deferred_vfs':[], 'required_vfs':sorted(REQUIRED_VFS),
        'upper_scope':'f5-20A: core-implement and core-w21-stub decisions of config/wine-upper.json owned by kernel32.dll','upper':upper},indent=2)+'\n')
    return {'name':'kernel32.dll','path':'kernel32.dll','base':base,'size':size,
        'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)}

def build_offline(out,base,flags):
    out=Path(out);obj=out/'offline-wsock.obj'
    subprocess.run(['clang',*flags,'-c',str(ROOT/'sdk/win32/offline/wsock.c'),'-o',str(obj)],check=True)
    nm=subprocess.run(['llvm-nm','--defined-only',str(obj)],capture_output=True,text=True,check=True).stdout
    exports=dict(re.findall(r'\bT _([A-Za-z_][A-Za-z0-9_]*)@(\d+)\s*$',nm,re.M))
    lines=['LIBRARY wsock32.dll','EXPORTS']
    for name,bytes_ in sorted(exports.items()):
        ordinal=stubs.ORDINALS['wsock32.dll'].get(name)
        lines.append(f'    {name}=_{name}@{bytes_}'+(f' @{ordinal}' if ordinal else ''))
    definition=out/'offline-wsock.def';definition.write_text('\n'.join(lines)+'\n')
    resource=out/'winsock.rc'
    resource.write_text((out/'generated/wsock32.rc').read_text().replace('CiukiOS placeholder wsock32.dll','CiukiOS native Winsock'))
    subprocess.run(['llvm-rc','/fo',str(out/'winsock.res'),str(resource)],check=True)
    imports=out/'winsock-ntdll.def'
    imports.write_text('LIBRARY ntdll.dll\nEXPORTS\n LdrGetDllHandle@16\n LdrGetProcedureAddress@16\n')
    subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(imports),'-l',str(out/'winsock-ntdll.lib')],check=True)
    image=out/'wsock32.dll'
    subprocess.run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no','/timestamp:0',
        '/incremental:no','/fixed','/base:'+hex(base),'/def:'+str(definition),'/out:'+str(image),
        str(obj),str(out/'winsock.res'),str(out/'ntdll.lib'),str(out/'winsock-ntdll.lib')],check=True)
    raw=image.read_bytes();pe=struct.unpack_from('<I',raw,60)[0]
    return {'name':'wsock32.dll','path':'wsock32.dll','base':base,'size':struct.unpack_from('<I',raw,pe+80)[0],
        'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)}


def build_winsock2(out,base,flags):
    """Winsock 2 names share the wsock32 implementation and its process state."""
    out=Path(out)
    nm=subprocess.check_output(['llvm-nm','--defined-only',str(out/'offline-wsock.obj')],text=True)
    names=sorted(dict(re.findall(r'\bT _([A-Za-z_][A-Za-z0-9_]*)@(\d+)\s*$',nm,re.M)))
    # Wine's pinned ws2_32.spec: ordinals 10-12 differ from wsock32.
    ordinals=dict(stubs.ORDINALS['wsock32.dll'])
    ordinals.update(ioctlsocket=10,inet_addr=11,inet_ntoa=12)
    lines=['LIBRARY ws2_32.dll','EXPORTS']
    lines += [f'    {n}=wsock32.{n}'+(f' @{ordinals[n]}' if n in ordinals else '') for n in names]
    definition=out/'winsock2.def';definition.write_text('\n'.join(lines)+'\n')
    resource=out/'winsock2.rc'
    resource.write_text((out/'generated/wsock32.rc').read_text().replace('CiukiOS placeholder wsock32.dll','CiukiOS Winsock 2 forwarders').replace('wsock32','ws2_32'))
    subprocess.run(['llvm-rc','/fo',str(out/'winsock2.res'),str(resource)],check=True)
    image=out/'ws2_32.dll'
    subprocess.run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no',
        '/timestamp:0','/incremental:no','/fixed','/base:'+hex(base),'/def:'+str(definition),
        '/out:'+str(image),str(out/'winsock2.res')],check=True)
    raw=image.read_bytes();pe=struct.unpack_from('<I',raw,60)[0]
    return {'name':'ws2_32.dll','path':'ws2_32.dll','base':base,'size':struct.unpack_from('<I',raw,pe+80)[0],
        'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)}
