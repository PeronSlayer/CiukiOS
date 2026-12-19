"""Build the original ActiveMovie COM graph; real decoders live in avifil32."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import json
import subprocess
from scripts.win32 import census,stubs
ROOT=Path(__file__).resolve().parents[2]
IMPORTS={
 'kernel32.dll':{'GetProcessHeap':0,'HeapAlloc':12,'HeapFree':12,'CreateEventA':16,'SetEvent':4,
   'ResetEvent':4,'WaitForSingleObject':8,'WaitForMultipleObjects':16,'GetCurrentThreadId':0,'CloseHandle':4,'CreateThread':24,
   'InitializeCriticalSection':4,'EnterCriticalSection':4,'LeaveCriticalSection':4,
   'DeleteCriticalSection':4,'GetTickCount':0},
 'user32.dll':{'PostMessageA':16,'GetParent':4,'GetWindowLongA':8,'SetWindowLongA':12,'IsWindowVisible':4,'SetParent':8,'ShowWindow':8,'SetWindowPos':28,
   'SetPropA':12,'GetPropA':8,'RemovePropA':8,'PeekMessageA':20,'TranslateMessage':4,'DispatchMessageA':4,
   'MsgWaitForMultipleObjects':20,'CreateWindowExA':48,'DestroyWindow':4},
 'winmm.dll':{'mciSendCommandW':16}}
def build(out,base,flags):
    out=Path(out);out.mkdir(parents=True,exist_ok=True);libraries=[]
    for dll,entries in IMPORTS.items():
        definition=out/('quartz-'+dll+'.def')
        definition.write_text('LIBRARY '+dll+'\nEXPORTS\n'+''.join(f' {n}@{a}\n' for n,a in entries.items()))
        library=out/('quartz-'+dll+'.lib')
        subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(library)],check=True);libraries.append(library)
    obj=out/'quartz-active_graph.obj'
    subprocess.run(['clang',*flags,'-c',str(ROOT/'sdk/win32/audio/active_graph.c'),'-o',str(obj)],check=True)
    definition=out/'quartz.dll.def'
    definition.write_text('LIBRARY quartz.dll\nEXPORTS\n DllGetClassObject=_DllGetClassObject@12\n DllCanUnloadNow=_DllCanUnloadNow@0\n')
    rc=out/'quartz-version.rc';rc.write_text('LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 1,0,0,0\nPRODUCTVERSION 1,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n')
    resource=out/'quartz-version.res';subprocess.run(['llvm-rc','/fo',str(resource),str(rc)],check=True)
    image=out/'quartz.dll'
    subprocess.run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no','/timestamp:0',
      '/incremental:no','/fixed','/base:'+hex(base),'/subsystem:windows,4.0','/osversion:4.0',
      '/def:'+str(definition),'/out:'+str(image),str(obj),str(resource),*map(str,libraries)],check=True)
    raw=image.read_bytes();pe=census.PE(raw)
    record={'name':'quartz.dll','path':'quartz.dll','base':base,'size':pe.size,
      'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw),
      'license':'LGPL-2.1-or-later','origin':'CiukiOS original ActiveMovie graph'}
    (out/'quartz-coverage.json').write_text(json.dumps({'DllGetClassObject':'implemented','DllCanUnloadNow':'implemented'},indent=2)+'\n')
    return record
