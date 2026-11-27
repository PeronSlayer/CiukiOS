"""Build and inspect the Win16 PE32 host without building an OS image."""
# SPDX-License-Identifier: MIT
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[2]
if __package__ in (None,''):sys.path.insert(0,str(ROOT))
FLAGS=['--target=i686-pc-windows-msvc','-march=pentiumpro','-std=c17','-O2',
       '-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-sse','-mno-sse2','-mno-mmx',
       '-mno-80387','-Wall','-Wextra','-Werror',
       '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),'-I'+str(ROOT/'sdk/win16/rt')]
USER={'GetClassInfoA','GetWindowLongA','SendMessageA','PostMessageA','CallWindowProcA',
      'DispatchMessageA','PeekMessageA','GetMessageA','PostThreadMessageA'}
NTDLL={'w32_ciuki_call','w32_diag','memcpy','memmove','memset','memcmp','SetUnhandledExceptionFilter'}

def build(out=None):
    out=Path(out or ROOT/'build/apps/win16');out.mkdir(parents=True,exist_ok=True)
    sources=[*sorted((ROOT/'sdk/win16/rt').glob('*.c')),*sorted((ROOT/'sdk/win16/ui').glob('*.c')),
             *sorted((ROOT/'sdk/win16/host').glob('*.c')),ROOT/'sdk/win16/ne/ne.c']
    objects=[];defined=set();undefined=set()
    for source in sources:
        obj=out/(source.parent.name+'-'+source.stem+'.obj')
        subprocess.run(['nice','-n','19','clang',*FLAGS,'-c',str(source),'-o',str(obj)],check=True)
        symbols=subprocess.run(['llvm-nm',str(obj)],check=True,capture_output=True,text=True).stdout
        for kind,name in re.findall(r'\b([TDBRUC]) (\S+)',symbols):
            if name.startswith('??_C@'):continue  # COFF string-literal COMDAT
            if kind=='U':undefined.add(name)
            elif name in defined:raise ValueError('duplicate external symbol: '+name)
            else:defined.add(name)
        objects.append(obj)
    imports={}
    for symbol in sorted(undefined-defined):
        match=re.fullmatch(r'_([A-Za-z]\w*)(@\d+)?',symbol)
        if not match:raise ValueError('unclassified PE host import: '+symbol)
        name,decoration=match.groups()
        dll='ntdll' if name in NTDLL else 'user32' if name in USER else 'kernel32'
        imports.setdefault(dll,[]).append(name+(decoration or ''))
    libraries=[]
    for dll,names in imports.items():
        definition=out/(dll+'.def');definition.write_text('LIBRARY '+dll+'.dll\nEXPORTS\n'+''.join(' '+n+'\n' for n in names))
        library=out/(dll+'.lib')
        subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(library)],check=True)
        libraries.append(library)
    image=out/'win16host.exe'
    subprocess.run(['nice','-n','19','lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no',
        '/timestamp:0','/incremental:no','/base:0x00400000','/subsystem:windows,4.0','/osversion:4.0',
        '/out:'+str(image),*map(str,objects),*map(str,libraries)],check=True)
    record={'schema':1,'path':'/System/Win16/win16host.exe','sha256':hashlib.sha256(image.read_bytes()).hexdigest(),
            'sources':{str(s.relative_to(ROOT)):hashlib.sha256(s.read_bytes()).hexdigest() for s in sources},
            'imports':imports,'execution':'host fixture only; lead canonical-image execution required'}
    (out/'win16host.json').write_text(json.dumps(record,sort_keys=True,indent=2)+'\n')
    return record

def verify_imports(image,directory):
    from scripts.win32 import census
    image=Path(image);directory=Path(directory);checked=0
    for row in census.inspect(image.read_bytes())['imports']:
        provider=directory/row['dll'].lower()
        exported=census.inspect(provider.read_bytes())['exports']
        names={n for e in exported for n in e['names']}
        ordinals={'#'+str(e['ordinal']) for e in exported}
        for symbol in row['symbols']:
            if symbol not in names and symbol not in ordinals:
                raise ValueError('missing host import: '+row['dll']+'!'+symbol)
            checked+=1
    return checked

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--output',type=Path)
    parser.add_argument('--verify-imports',type=Path,help='directory containing the actual core PE DLLs')
    args=parser.parse_args();record=build(args.output)
    if args.verify_imports:
        record['imports_checked']=verify_imports((args.output or ROOT/'build/apps/win16')/'win16host.exe',args.verify_imports)
    print(json.dumps(record,sort_keys=True,indent=2))
