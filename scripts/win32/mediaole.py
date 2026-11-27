"""Build the project-owned OLE media server; standard Wine COM activation."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
from pathlib import Path
import subprocess
from scripts.win32 import census, stubs
ROOT=Path(__file__).resolve().parents[2]

def build(out,base,flags):
    out=Path(out)
    out.mkdir(parents=True,exist_ok=True)
    flags=[*flags,'-I'+str(ROOT/'src/kernel/include')]
    imports={'GetProcessHeap':0,'HeapAlloc':12,'HeapFree':12,'GetModuleHandleA':4,
             'LoadLibraryA':4,'GetProcAddress':8,'GetTempPathA':8,'GetTempFileNameA':16,
             'CreateFileA':28,'WriteFile':20,'FlushFileBuffers':4,'CloseHandle':4,'DeleteFileA':4}
    definition=out/'mediaobj-kernel32.def'
    definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n'+''.join(f' {n}@{argc}\n' for n,argc in imports.items()))
    lib=out/'mediaobj-kernel32.lib'
    subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(lib)],check=True)
    objects=[]
    for tag,path in [('server',ROOT/'sdk/win32/audio/mediaole.c'),('bytes',ROOT/'sdk/win32/services/bytes.c')]:
        obj=out/f'mediaobj-{tag}.obj'
        subprocess.run(['clang',*flags,'-c',str(path),'-o',str(obj)],check=True)
        objects.append(str(obj))
    definition=out/'mediaobj.def'
    definition.write_text('LIBRARY mediaobj.dll\nEXPORTS\n DllGetClassObject=_DllGetClassObject@12\n DllCanUnloadNow=_DllCanUnloadNow@0\n')
    rc=out/'mediaobj.rc';rc.write_text('LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 1,0,0,0\nPRODUCTVERSION 1,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n')
    res=out/'mediaobj.res';subprocess.run(['llvm-rc','/fo',str(res),str(rc)],check=True)
    image=out/'mediaobj.dll'
    subprocess.run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no','/timestamp:0',
                    '/incremental:no','/fixed','/base:'+hex(base),'/subsystem:windows,4.0','/osversion:4.0',
                    '/def:'+str(definition),'/out:'+str(image),*objects,str(res),str(lib)],check=True)
    raw=image.read_bytes()
    return {'name':'mediaobj.dll','path':'mediaobj.dll','base':base,'size':census.PE(raw).size,
            'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)}
