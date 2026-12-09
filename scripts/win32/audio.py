"""Build original DirectSound/WinMM facades and explicit W21 remainder."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
from pathlib import Path
import re
import subprocess
from scripts.win32 import stubs, stub_signatures, win98_exports
ROOT=Path(__file__).resolve().parents[2]
# Export inventory only, checked against the pinned dsound.spec. No Wine code.
DS_ORDINALS={'DirectSoundCreate':1,'DirectSoundEnumerateA':2,'DirectSoundEnumerateW':3,
             'DirectSoundCaptureCreate':6,'DirectSoundCaptureEnumerateA':7,
             'DirectSoundCaptureEnumerateW':8,'GetDeviceID':9,'DirectSoundFullDuplexCreate':10,'DirectSoundCreate8':11,
             'DirectSoundCaptureCreate8':12}

def build(out,base,flags):
    out=Path(out)
    src=ROOT/'sdk/win32/audio'
    imported=stubs.imports((ROOT/'docs/design/research/win32-layer-2026-10-14.md').read_text())
    for dll in ('winmm.dll','dsound.dll'):  # f5-15B
        imported.setdefault(dll,set()).update(stubs.acceptance_imports(dll))
        # fx-w32exports: Windows 98 WINMM export obligations.
        imported[dll].update(win98_exports.names(dll))
        imported[dll].update(f'#{n}' for n in win98_exports.unnamed(dll))  # ordinal-only slots
    # Actual i386 import decoration. These are original kernel32 endpoints.
    imports={'GetProcessHeap':0,'HeapAlloc':12,'HeapFree':12,'CreateThread':24,
             'CreateEventA':16,'ResetEvent':4,'WaitForSingleObject':8,
             'SetThreadPriority':8,'ResumeThread':4,'TerminateThread':8,'CloseHandle':4,
             'LoadLibraryA':4,'FreeLibrary':4,'GetTickCount':0,'Sleep':4,'GetModuleHandleA':4,'GetProcAddress':8,'SetEvent':4,'PulseEvent':4,
             'InitializeCriticalSection':4,'EnterCriticalSection':4,'LeaveCriticalSection':4,'GetCurrentThreadId':0,
             'CreateFileA':28,'GetFileSize':8,'ReadFile':20,'SetFilePointer':16,'WriteFile':20,
             'GlobalMemoryStatus':4,'CreateFileMappingA':24,'MapViewOfFile':20,
             'FindResourceA':12,'FindResourceW':12,'LoadResource':8,'LockResource':4,'SizeofResource':8,
             'GetPrivateProfileIntA':16,'GetFileInformationByHandle':8,'OutputDebugStringA':4,
             'MoveFileA':8}  # fx-gap61 w32r4: mmioRename through the DOS I/O procedure
    definition=out/'audio-kernel32.def'
    definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n'+''.join(f' {n}@{a}\n' for n,a in imports.items()))
    subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(out/'audio-kernel32.lib')],check=True)
    definition=out/'audio-winmm-imports.def'
    definition.write_text('LIBRARY winmm.dll\nEXPORTS\n CiukiAudioAcquire@8\n CiukiAudioLock@0\n CiukiAudioUnlock@0\n CiukiAudioUnlockQuiet@0\n CiukiAudioNotify@8\n CiukiCaptureObject@12\n CiukiCaptureCount@0\n CiukiCaptureCreate@16\n CiukiCaptureEnumerate@12\n wa_alloc\n wa_free\n wa_private_bytes\n')
    subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(out/'audio-winmm.lib')],check=True)
    result=[]
    # f5-12B: MCI core, string parser and the waveaudio/sequencer devices
    # live in winmm; avivideo is mciavi32.dll (build_mci_avi), loaded on use.
    for dll,units in [('winmm.dll',['drivers','files','mix','runtime','wave','dscapture','timers','misc','compat98','joystick','mmio','playsound','midi','synth','mediaidle','mci','mcistr','mcitime','mciwave','mciseq','mcicd','mcicmd','drvcall']),('dsound.dll',['dsound','mix'])]:
        objects=[];exports={};public=set()
        for unit in units:
            obj=out/f'audio-{unit}.obj'
            subprocess.run(['clang',*flags,'-Wno-missing-field-initializers','-c',str(src/(unit+'.c')),'-o',str(obj)],check=True)
            objects.append(str(obj))
            symbols=subprocess.run(['llvm-nm','--defined-only',str(obj)],check=True,capture_output=True,text=True).stdout
            for name,n in re.findall(r'\bT _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$',symbols,re.M):
                if name not in ('AudioDllMain',):exports[name]=f'_{name}@{n}';public.add(name)
            if dll=='winmm.dll':
                for name in ('wa_alloc','wa_free','wa_private_bytes'):
                    if re.search(r'\bT _'+name+r'\s*$',symbols,re.M):exports[name]=name
        if dll=='winmm.dll':
            helper=out/'audio-helpers.c';helper.write_text('int _fltused;\n')
            obj=out/'audio-helpers.obj';subprocess.run(['clang',*flags,'-c',str(helper),'-o',str(obj)],check=True);objects.append(str(obj))
            # MSVC i386 arithmetic helpers already supplied by kernel32's build.
            objects += [str(out/'kernel32-compiler.c.obj'),str(out/'kernel32-compiler.S.obj')]
        obj=out/(dll+'-bytes.obj')
        subprocess.run(['clang',*flags,'-c',str(ROOT/'sdk/win32/services/bytes.c'),'-o',str(obj)],check=True)
        objects.append(str(obj))
        if dll=='dsound.dll':objects.append(str(out/'audio-helpers.obj'))
        # fx-gap61 g61w32r3: Windows 98 exports that are another export under a second name.
        for alias,target in win98_exports.ALIASES.get(dll,{}).items():
            if target in exports and alias not in exports:exports[alias]=exports[target];public.add(alias)
        # Ordinal imports of a Windows 98 ordinal that has a named export resolve by the pinned ordinal.
        pinned=set(win98_exports.pins(dll).values())
        missing=sorted(n for n in imported.get(dll,set())-public if not (n.startswith('#') and int(n[1:]) in pinned))
        lacking=win98_exports.implemented(dll)-public
        if lacking:raise ValueError(dll+' lacks Windows 98 implementations: '+', '.join(sorted(lacking)))
        # f5-15B: winmm ordinal 2 is PlaySound (Wine 10.0 dlls/winmm/winmm.spec
        # line 2, "2 stdcall @(ptr long long) PlaySoundA"); the Diablo shareware
        # AUTORUN.EXE installer imports WINMM.dll!#2. Export the implemented
        # PlaySoundA under that ordinal and name instead of an opaque stub.
        aliases=''
        if dll=='winmm.dll' and '#2' in missing and 'PlaySoundA' in exports:
            missing.remove('#2');aliases=' PlaySound='+exports['PlaySoundA']+' @2\n'
        # fx-inst-dxredist: dsound.spec ordinal 9 is GetDeviceID (Wine 10.0
        # dlls/dsound/dsound.spec; DirectX 8+ XACT engines import DSOUND!#9):
        # an implemented export under its ordinal, never an opaque stub.
        aliased=set()
        if dll=='dsound.dll':
            for name,ordinal in DS_ORDINALS.items():
                if f'#{ordinal}' in missing and name in exports:missing.remove(f'#{ordinal}');aliased.add(f'#{ordinal}')
        remainder=out/(dll+'-remainder.c')
        # fx-w32exports: an obligation with a Windows 98 failure convention
        # is a typed W21 stub; every other remainder name stays nonreturning.
        typed={name:stub_signatures.body(dll,name,f'missing{i}',i) for i,name in enumerate(missing)
               if win98_exports.convention(dll,name) is not None}
        remainder.write_text(stub_signatures.DECLARATIONS+'\n'+''.join(
            typed[name][0]+'\n' if name in typed else
            f'static volatile unsigned hit{i}; void missing{i}(void){{w32_stub_hit(&hit{i},"{dll}","{name}");__builtin_trap();}}\n'
            for i,name in enumerate(missing)))
        target=lambda i,name:typed[name][1] if name in typed else f'missing{i}'
        obj=out/(dll+'-remainder.obj');subprocess.run(['clang',*flags,'-c',str(remainder),'-o',str(obj)],check=True);objects.append(str(obj))
        definition=out/(dll+'.def');definition.write_text('LIBRARY '+dll+'\nEXPORTS\n'+aliases+''.join(f' {name}={symbol}'+(f' @{DS_ORDINALS[name]}' if dll=='dsound.dll' and name in DS_ORDINALS else '')+win98_exports.pin_suffix(dll,name)+'\n' for name,symbol in sorted(exports.items()) if name!='_fltused')+''.join((f' ordinal_{name[1:]}=missing{i} @{name[1:]} NONAME' if name.startswith('#') else f' {name}={target(i,name)}'+win98_exports.pin_suffix(dll,name))+'\n' for i,name in enumerate(missing)))
        image=out/dll
        subprocess.run(['lld-link','/machine:x86','/dll','/entry:AudioDllMain@12' if dll=='winmm.dll' else '/noentry','/nodefaultlib','/safeseh:no','/timestamp:0','/incremental:no','/fixed','/base:'+hex(base),'/def:'+str(definition),'/out:'+str(image),*objects,str(out/'generated'/(dll[:-4]+'.res')),str(out/'ntdll.lib'),str(out/'audio-kernel32.lib'),*([str(out/'audio-winmm.lib')] if dll=='dsound.dll' else [])],check=True)
        raw=image.read_bytes()
        from scripts.win32.census import PE
        size=PE(raw).size
        result.append({'name':dll,'path':dll,'base':base,'size':size,'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)})
        (out/(dll+'-coverage.json')).write_text(json.dumps({n:'implemented' if n in public or n in aliased else 'W21 stub' for n in sorted(imported.get(dll,set())) if not (dll=='winmm.dll' and n in {f'#{o}' for o in win98_exports.unnamed(dll)})},indent=2)+'\n')
        base+=(size+65535)&~65535
    return result

# f5-12B: the "avivideo" MCI driver. Exact i386 decorations of the actual
# exports it imports (avifil32/msvfw32/msacm32 from scripts/win32/codecs.py,
# winmm above, user32/gdi32/kernel32 original facades).
MCIAVI_IMPORTS={
 'avifil32.dll':{'AVIFileInit':0,'AVIFileOpenA':16,'AVIFileRelease':4,'AVIFileGetStream':16,
     'AVIStreamRelease':4,'AVIStreamInfoA':12,'AVIStreamReadFormat':16,'AVIStreamRead':28,
     'AVIStreamStart':4,'AVIStreamLength':4,'AVIStreamGetFrameOpen':8,'AVIStreamGetFrame':8,
     'AVIStreamGetFrameClose':4},
 'msvfw32.dll':{'DrawDibOpen':0,'DrawDibClose':4,'DrawDibDraw':52},
 'msacm32.dll':{'acmStreamOpen':32,'acmStreamClose':8,'acmStreamPrepareHeader':12,
     'acmStreamUnprepareHeader':12,'acmStreamConvert':12},
 'winmm.dll':{'waveOutOpen':24,'waveOutClose':4,'waveOutPrepareHeader':12,'waveOutUnprepareHeader':12,
     'waveOutWrite':12,'waveOutReset':4,'CiukiWaveSetGain':12,'waveOutPause':4,'waveOutRestart':4,'waveOutGetPosition':12},
 'user32.dll':{'RegisterClassA':4,'CreateWindowExA':48,'DestroyWindow':4,'ShowWindow':8,'GetDC':4,
     'ReleaseDC':8,'BeginPaint':8,'EndPaint':8,'DefWindowProcA':16,'GetClientRect':8,'GetWindowRect':8,
     'SetWindowTextA':8,'SetWindowPos':28,'IsWindow':4,'IsWindowVisible':4,'GetSystemMetrics':4,
     'AdjustWindowRect':12,'InvalidateRect':12,'PostMessageA':16,'GetWindowThreadProcessId':8,
     'GetPropA':8},
 'gdi32.dll':{'GetStockObject':4},
 'kernel32.dll':{'GetModuleHandleA':4,'GetTickCount':0,'GetCurrentThreadId':0},
}

def build_mci_avi(out,base,flags):
    out=Path(out);src=ROOT/'sdk/win32/audio'
    libraries=[]
    for dll,entries in sorted(MCIAVI_IMPORTS.items()):
        definition=out/('mciavi32-'+dll[:-4]+'.def')
        definition.write_text('LIBRARY '+dll+'\nEXPORTS\n'+''.join(f' {n}@{a}\n' for n,a in sorted(entries.items())))
        library=out/('mciavi32-'+dll[:-4]+'.lib')
        subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(library)],check=True)
        libraries.append(str(library))
    objects=[]
    for unit,path in (('mciavi',src/'mciavi.c'),('bytes',ROOT/'sdk/win32/services/bytes.c')):
        obj=out/f'mciavi32-{unit}.obj'
        subprocess.run(['clang',*flags,'-Wno-missing-field-initializers','-c',str(path),'-o',str(obj)],check=True);objects.append(str(obj))
    # MSVC i386 64-bit arithmetic helpers, as winmm: from the kernel32 build.
    objects += [str(out/'kernel32-compiler.c.obj'),str(out/'kernel32-compiler.S.obj')]
    symbols=subprocess.run(['llvm-nm','--defined-only',objects[0]],check=True,capture_output=True,text=True).stdout
    exports={name:f'_{name}@{n}' for name,n in re.findall(r'\bT _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$',symbols,re.M)}
    if set(exports)!={'CiukiMciDriver'}:raise ValueError('mciavi32 exports: '+str(sorted(exports)))
    definition=out/'mciavi32.dll.def'
    definition.write_text('LIBRARY mciavi32.dll\nEXPORTS\n'+''.join(f' {n}={d}\n' for n,d in sorted(exports.items())))
    rc=out/'mciavi32-version.rc';rc.write_text('LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 1,0,0,0\nPRODUCTVERSION 1,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nEND\n')
    res=out/'mciavi32-version.res';subprocess.run(['llvm-rc','/fo',str(res),str(rc)],check=True)
    image=out/'mciavi32.dll'
    subprocess.run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no','/timestamp:0',
        '/incremental:no','/fixed','/base:'+hex(base),'/subsystem:windows,4.0','/osversion:4.0',
        '/def:'+str(definition),'/out:'+str(image),*objects,str(res),*libraries,str(out/'ntdll.lib')],check=True)
    raw=image.read_bytes()
    from scripts.win32.census import PE
    size=PE(raw).size
    (out/'mciavi32.dll-coverage.json').write_text(json.dumps({'CiukiMciDriver':'implemented'},indent=2)+'\n')
    return {'name':'mciavi32.dll','path':'mciavi32.dll','base':base,'size':size,
            'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)}
