#!/usr/bin/env python3
"""Build the freestanding CiukiOS core, authored DLLs and census placeholders."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path: sys.path.insert(0,str(ROOT))
from scripts.win32 import stubs, kernel32, gdi32, user32, ddraw

def compile_flags():
    """The clang flags of every authored builtin (also used by host tests
    that build one builtin alone, e.g. tests/host/win32/test_wnaspi32.py)."""
    return ['--target=i686-pc-windows-msvc','-march=pentiumpro','-ffreestanding','-fno-builtin',
            '-fno-stack-protector','-fno-omit-frame-pointer','-mno-sse','-mno-sse2','-mno-mmx',
            '-O1','-Wall','-Wextra','-Werror','-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
            # fx-relaudit round 2: Wine's heap.c names its critical sections
            # with __FILE__; map the build host's repository path to `.`.
            f'-ffile-prefix-map={ROOT}=.']

def build_ntdll(out,map_file=None):
    """The first object defines the two fixed entry points of the XP shared page.
    map_file (fx-gtasysinfo tests): where lld-link's symbol map goes (default
    OUT/ntdll.map; fx-hlfps: its functions become the .csym table)."""
    out=Path(out)
    map_file=Path(map_file) if map_file else out/'ntdll.map'
    out.mkdir(parents=True,exist_ok=True)
    core=ROOT/'sdk/win32'
    flags=compile_flags()
    objects=[]
    sources=[core/'ntdll/xp_calls.S']+sorted((core/'ldr').glob('*.c'))+sorted((core/'ntdll').glob('*.c'))+[
        core/'ntdll/context.S',core/'ntdll/runtime.S',core/'services/ciuki.c',core/'services/start.c',
        # fx-inst-dxredist: LZX cabinet folders through the pinned libmspack decoder (memory-only system).
        core/'services/cab_lzx.c',core/'lz32/mspack/lzxd.c']
    for source in sources:
        obj=out/(source.parent.name+'-'+source.stem+'.obj')
        mspack=[]
        # fx-q3cpu: ntdll/heap.c builds Wine 10.0's heap.c unmodified; its
        # includes resolve to the glue (wine_heap/) and Wine's wine/list.h.
        if source.name=='heap.c' and source.parent.name=='ntdll':
            mspack=['-I'+str(core/'ntdll/wine_heap'),'-I'+str(core/'ntdll/wine_heap/pe'),
                    '-I'+str(ROOT/'third_party/wine/ntdll/include')]
        if source.name in ('cab_lzx.c','lzxd.c'):
            mspack=['-DMSPACK_NO_DEFAULT_SYSTEM','-DSIZEOF_OFF_T=8','-I'+str(core/'lz32/compat'),'-I'+str(core/'lz32/mspack')]
            if source.name=='lzxd.c':mspack+=['-Wno-unused-parameter','-Wno-sign-compare']
        subprocess.run(['clang',*flags,*mspack,'-c',str(source),'-o',str(obj)],check=True);objects.append(str(obj))
    from scripts.win32 import win98_versions  # fx-inst-sysfacts: Windows 98 SE file versions
    (out/'ntdll-version.rc').write_text(win98_versions.apply('ntdll.dll',(core/'ntdll/version.rc').read_text()))
    subprocess.run(['llvm-rc','/fo',str(out/'version.res'),str(out/'ntdll-version.rc')],check=True)
    subprocess.run(['lld-link','/machine:x86','/dll','/entry:CiukiDllMain@12','/nodefaultlib','/safeseh:no',
        '/base:0x70000000','/merge:.rdata=.text','/subsystem:windows,4.0','/osversion:4.0','/timestamp:0','/incremental:no',
        '/def:'+str(core/'ntdll/ntdll.def'),'/export:CiukiProcessStart=_CiukiProcessStart@4,@1318',
        '/out:'+str(out/'ntdll.dll'),*objects,str(out/'version.res'),'/map:'+str(map_file)],check=True)
    from scripts.win32 import symtab  # fx-hlfps: the profiler's function names
    symtab.embed(out/'ntdll.dll',map_file)
    raw=(out/'ntdll.dll').read_bytes()
    from scripts.win32.census import PE
    image=PE(raw)
    directory,size=image.dirs[0]
    base,count,named,table,pointers,ordinals=image.words(directory,10)[4:]
    if (base!=1 or directory%4096 or size>65536 or named>2048 or
        any(rva<directory+40 or rva+n>directory+size for rva,n in
            ((table,count*4),(pointers,named*4),(ordinals,named*2)))):
        raise ValueError('ntdll export tables outside the loader observation bounds')
    functions=image.words(table,count)
    if functions[0] or named!=sum(bool(rva) for rva in functions):
        raise ValueError('unexpected ntdll ordinal-only export')
    names={name:functions[e['ordinal']-base] for e in image.exports() for name in e['names']}
    if image.base!=0x70000000 or names.get('KiFastSystemCall')!=0x1000 or names.get('KiFastSystemCallRet')!=0x1010:
        raise ValueError('ntdll does not match the fixed KUSER system call targets')
    return {'name':'ntdll.dll','path':'ntdll.dll','base':0x70000000,
        'size':image.size,'sha256':hashlib.sha256(raw).hexdigest(),
        'version':stubs.image_version(raw)}

def build(out=None):
    out=Path(out or ROOT/'build/apps/win32')
    flags=compile_flags()
    record=build_ntdll(out)
    # Keep core implementations authoritative if the census later adds ntdll.
    generated=out/'generated'
    from scripts.win32 import upper_dlls
    research=ROOT/'docs/design/research/win32-layer-2026-10-14.md'
    extra={dll:set(names) for dll,names in upper_dlls.census_stub_amendments().items()}
    # f5-15B: the original acceptance installers' imports extend the W21 set
    # of the census DLLs only (never a title-private DLL).
    for dll,names in stubs.acceptance_extra(stubs.imports(research.read_text())).items():
        extra.setdefault(dll,set()).update(names)
    # G31: the original printer facade shares GDI's native spool producer.
    from scripts.win32.printing import FORWARDERS
    extra.setdefault('winspool.drv',set()).update(FORWARDERS)
    from scripts.win32 import imm32
    extra.setdefault('imm32.dll',set()).update(imm32.FORWARDERS)
    stubs.generate([research],generated,implemented={'winspool.drv': FORWARDERS,
        'imm32.dll': imm32.FORWARDERS},extra={dll:sorted(names) for dll,names in extra.items()})
    store=stubs.build(generated,out/'ntdll.lib')
    import shutil
    for dll in store['dlls']:shutil.copyfile(generated/dll['path'],out/dll['path'])
    kernel_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    for i,dll in enumerate(store['dlls']):
        if dll['name']=='kernel32.dll':store['dlls'][i]=kernel32.build(out,kernel_base,flags)
        if dll['name']=='wsock32.dll':store['dlls'][i]=kernel32.build_offline(out,dll['base'],flags)
    # fx-bc-net7 round 4: an authored image that outgrew its census slot (the
    # offline wsock32 reached 0x11000 bytes after the LMHOSTS/NetBIOS work,
    # past the 64 KiB slot before kernel32) is rebuilt after every other
    # builtin below; bases that fit stay where they were.
    outgrown=[d['name'] for d in store['dlls'] if d['name']=='wsock32.dll' and any(
        o is not d and o['base']<d['base']+d['size'] and d['base']<o['base']+o['size'] for o in store['dlls'])]
    winsock_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='ws2_32.dll']+[kernel32.build_winsock2(out,winsock_base,flags)]
    from scripts.win32 import audio
    audio_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    audio_dlls=audio.build(out,audio_base,flags)
    store['dlls']=[d for d in store['dlls'] if d['name'] not in ('dsound.dll','winmm.dll')]+audio_dlls
    gdi_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    for i,dll in enumerate(store['dlls']):
        if dll['name']=='gdi32.dll':store['dlls'][i]=gdi32.build(out,gdi_base)
    user_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    for i,dll in enumerate(store['dlls']):
        if dll['name']=='user32.dll':store['dlls'][i]=user32.build(out,user_base,flags)
    from scripts.win32 import help as htmlhelp
    help_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='hhctrl.ocx']+[htmlhelp.build(out,help_base)]
    ddraw_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    for i,dll in enumerate(store['dlls']):
        if dll['name']=='ddraw.dll':store['dlls'][i]=ddraw.build(out,ddraw_base)
    from scripts.win32 import input as directinput
    input_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    input_dlls=directinput.build(out,input_base,flags)
    store['dlls']=[d for d in store['dlls'] if d['name'] not in ('dinput.dll','dinput8.dll')]+input_dlls
    from scripts.win32 import codecs
    codec_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    codec_dlls=codecs.build(out,codec_base,flags)
    names={d['name'] for d in codec_dlls}
    store['dlls']=[d for d in store['dlls'] if d['name'] not in names]+codec_dlls
    upper_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']+=upper_dlls.build(out,upper_base,flags)
    # fx-bc-mm: standard in-process OLE media embedding and persistence.
    from scripts.win32 import mediaole
    media_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls'].append(mediaole.build(out,media_base,flags))
    # f5-20C: W21 stubs for the delay-loaded DLLs Windows 98 lacks (uxtheme, secur32, ...).
    stub_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']+=upper_dlls.build_absent_stubs(out,stub_base,flags)
    # f5-12B: the avivideo MCI driver, appended last so that no earlier
    # builtin base moves.
    mci_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls'].append(audio.build_mci_avi(out,mci_base,flags))
    from scripts.win32 import activemovie
    graph_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls'].append(activemovie.build(out,graph_base,flags))
    # f5-20A: the f5-07A ADVAPI32/VERSION/LZ32 facades replace their census
    # placeholders, at the facade bases (0x71000000 up, below the reused
    # Wine region), so the loader and the reused-DLL audit see one core.
    from scripts.win32 import facades
    facade_store=facades.build(out/'facades')
    for facade in facade_store['dlls']:
        shutil.copyfile(out/'facades'/facade['path'],out/facade['path'])
        replacement=dict(facade,version=stubs.image_version((out/facade['path']).read_bytes()))
        store['dlls']=[replacement if d['name']==facade['name'] else d for d in store['dlls']]
    shutil.copyfile(out/'facades'/'upper-coverage.json',out/'facades-upper-coverage.json')
    from scripts.win32 import shell
    shell_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls'].append(shell.build(out,shell_base,flags))
    from scripts.win32 import mpr
    mpr_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='mpr.dll']+[mpr.build(out,mpr_base,flags)]
    from scripts.win32 import opengl32
    gl_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='opengl32.dll']+[opengl32.build(out,gl_base,flags)]
    from scripts.win32 import glu32
    glu_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='glu32.dll']+[glu32.build(out,glu_base,flags)]
    # fx-tapi: TAPI 2.1 over the Unimodem modems; no census placeholder.
    # Appended last so that no earlier builtin base (and no hash pinned in
    # config/wine-upper.json or config/wine-d3d.json) moves.
    from scripts.win32 import tapi32 as telephony
    tapi_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='tapi32.dll']+[telephony.build(out,tapi_base,flags)]
    # fx-bc-nw3: netapi32 Netbios() over the kernel NetBIOS engine; appended
    # last so that no earlier builtin base moves.
    from scripts.win32 import netapi32
    netapi_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='netapi32.dll']+[netapi32.build(out,netapi_base,flags)]
    # fx-bc-net7 round 4: wab32.dll, the Windows Address Book COM API over
    # the user's Address Book; no census placeholder; appended last so that
    # no earlier builtin base moves.
    from scripts.win32 import wab32
    wab_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='wab32.dll']+[wab32.build(out,wab_base,flags)]
    # fx-inst-sysfacts: SHFOLDER.DLL (Windows 98 SE with IE 5), forwarders to
    # SHELL32; appended last so that no earlier builtin base moves.
    from scripts.win32 import shfolder
    shfolder_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='shfolder.dll']+[shfolder.build(out,shfolder_base,flags)]
    # fx-inst-engines: CRTDLL.DLL, forwarders to the reused MSVCRT and the
    # CRTDLL-only entries, replaces its census placeholder; appended last so
    # that no earlier builtin base moves.
    from scripts.win32 import crtdll
    crtdll_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='crtdll.dll']+[crtdll.build(out,crtdll_base,flags)]
    # fx-inst-engines: IMAGEHLP.DLL (no census placeholder); appended last.
    from scripts.win32 import imagehlp
    imagehlp_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='imagehlp.dll']+[imagehlp.build(out,imagehlp_base,flags)]
    # fx-inst-msi: MSIHND.DLL, the Windows Installer 2.0 UI-handler identity
    # (scripts/win32/msi.py); appended last so that no earlier builtin base moves.
    from scripts.win32 import msi
    msihnd_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='msihnd.dll']+[msi.build_identity(out,msihnd_base,flags)]
    # fx-safedisc: WNASPI32.DLL, ASPI for Win32 over the read-only CD
    # pass-through; no census placeholder; appended last so that no earlier
    # builtin base moves.
    from scripts.win32 import wnaspi32
    aspi_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    store['dlls']=[d for d in store['dlls'] if d['name']!='wnaspi32.dll']+[wnaspi32.build(out,aspi_base,flags)]
    if outgrown:
        offline_base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
        store['dlls']=[d for d in store['dlls'] if d['name']!='wsock32.dll']+[kernel32.build_offline(out,offline_base,flags)]
    store['dlls'].insert(0,record)
    store['msvcrt_policy']='msvcrt.dll: Wine 10.0 PE selected by measurement (config/wine-upper.json, f5-14B); not staged until qualified'
    manifest=out/'builtin-store.json';manifest.write_text(json.dumps(store,sort_keys=True,indent=2)+'\n')
    stubs.verify_store(manifest)
    from scripts.win32 import is5boot
    is5boot.build(out)
    # fx-dosfromwin: the DOS agent the kernel starts for MS-DOS programs.
    from scripts.win32 import dosagent
    dosagent.build(out)
    # fx-ndis round 13: the device co-installer helper Device Manager starts.
    from scripts.win32 import ndhelper
    ndhelper.build(out)
    binary=struct.pack('<II',1,len(store['dlls']))
    for dll in store['dlls']:
        binary+=struct.pack('<64s65s3xII4H',dll['name'].encode(),dll['sha256'].encode(),dll['base'],dll['size'],*dll['version'])
    (out/'BUILTIN.BIN').write_bytes(binary)
    from scripts.win32 import fixtures
    fixture_source=ROOT/'build/host/win32/image-fixtures'
    hashes=fixtures.build(fixture_source)
    shutil.copyfile(out/'assocopen.exe',fixture_source/'assocopen.exe')
    hashes['assocopen.exe']=hashlib.sha256((fixture_source/'assocopen.exe').read_bytes()).hexdigest()
    shutil.copyfile(out/'sendmail.exe',fixture_source/'sendmail.exe')
    hashes['sendmail.exe']=hashlib.sha256((fixture_source/'sendmail.exe').read_bytes()).hexdigest()
    # Runtime-selected desktop v3 probe peer; raw production ABI, no imports.
    peer=out/'desktop-v3-peer.obj'
    subprocess.run(['clang',*flags,'-c',str(ROOT/'src/probes/desktop_v3/peer.c'),'-o',str(peer)],check=True)
    peer_exe=fixture_source/'desktop-v3.exe'
    subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no',
        '/base:0x00400000','/subsystem:windows,4.0','/osversion:4.0','/timestamp:0',
        '/incremental:no','/out:'+str(peer_exe),str(peer)],check=True)
    hashes[peer_exe.name]=hashlib.sha256(peer_exe.read_bytes()).hexdigest()
    gl_exercise=opengl32.build_exercise(fixture_source,out)
    hashes[gl_exercise.name]=hashlib.sha256(gl_exercise.read_bytes()).hexdigest()
    from scripts.win32 import indexed_ddraw
    indexed=indexed_ddraw.build(fixture_source)
    hashes[indexed.name]=hashlib.sha256(indexed.read_bytes()).hexdigest()
    # fx-d3dsav: the authored Direct3D 7/8 acceptance program (acc-d3dsav).
    from scripts.win32 import d3dsav_fixture
    d3dsav=d3dsav_fixture.build(fixture_source)
    hashes[d3dsav.name]=hashlib.sha256(d3dsav.read_bytes()).hexdigest()
    # f5-10C2: the w32-dialogs guest fixture, its imports checked against the
    # builtins just built.
    from scripts.win32 import dialogs_fixture
    dialogs=dialogs_fixture.build(fixture_source,out)
    hashes[dialogs.name]=hashlib.sha256(dialogs.read_bytes()).hexdigest()
    # f5-20D: the w32-upper-dlls guest fixture; its table is the qualified
    # set of config/wine-upper.json, so it does not depend on the upper build.
    from scripts.win32 import upper_fixture
    upper=upper_fixture.build(fixture_source,out)
    hashes[upper.name]=hashlib.sha256(upper.read_bytes()).hexdigest()
    from scripts.win32 import lobby_fixture
    lobby=lobby_fixture.build(fixture_source,out)
    hashes[lobby.name]=hashlib.sha256(lobby.read_bytes()).hexdigest()
    from scripts.win32 import kernel32_fixture
    kernel32_exercise=kernel32_fixture.build(fixture_source,out)
    hashes[kernel32_exercise.name]=hashlib.sha256(kernel32_exercise.read_bytes()).hexdigest()
    from scripts.win32 import core_observer_fixtures
    for image in core_observer_fixtures.build(fixture_source,out):
        hashes[image.name]=hashlib.sha256(image.read_bytes()).hexdigest()
    from scripts.win32 import cd_media
    for image in cd_media.build(fixture_source,out):
        hashes[image.name]=hashlib.sha256(image.read_bytes()).hexdigest()
    from scripts.win32 import stockapps
    for image in stockapps.build(fixture_source,out):
        hashes[image.name]=hashlib.sha256(image.read_bytes()).hexdigest()
    # fx-tapi: Phone Dialer, the Telephony/Modems helper and the TAPI client.
    for image in telephony.build_programs(fixture_source,out):
        hashes[image.name]=hashlib.sha256(image.read_bytes()).hexdigest()
    # fx-bc-net7 round 4: the authored WAB client (WABCLIENT.EXE).
    for image in wab32.build_programs(fixture_source,out):
        hashes[image.name]=hashlib.sha256(image.read_bytes()).hexdigest()
    # f5-15A2: offline pinned NSIS and authored CAB/INF/self-extractor inputs.
    from scripts.win32 import installer_fixture
    installer=installer_fixture.build(fixture_source/'installers')
    for name, digest in installer['files'].items():
        shutil.copyfile(fixture_source/'installers'/name,fixture_source/name)
        hashes[name]=digest
    from scripts.win32 import restart_fixture
    restart=restart_fixture.build(fixture_source,out)
    hashes[restart.name]=hashlib.sha256(restart.read_bytes()).hexdigest()
    # fx-inst-acceptance: the authored shell/restart probe the QEMU cases
    # acc-installer-restart and acc-installer-progman start from /System/Win32/Fixtures.
    from scripts.win32 import shellaudit_fixture
    audit=shellaudit_fixture.build(fixture_source/'shellaudit')
    shutil.copyfile(audit,fixture_source/audit.name)
    hashes[audit.name]=hashlib.sha256((fixture_source/audit.name).read_bytes()).hexdigest()
    # fx-gap61 G1: the Win32-core runtime check of the area self-test (check w32.core).
    from scripts.win32 import w32core_fixture
    w32core=w32core_fixture.build(ROOT/'build/host/win32/w32core')[0]
    shutil.copyfile(w32core,fixture_source/w32core.name)
    hashes[w32core.name]=hashlib.sha256((fixture_source/w32core.name).read_bytes()).hexdigest()
    # fx-rtfm round 2: the file-interchange and common file dialog fixtures of the area self-test
    # (checks xf.bitmaps, xf.icons, xf.midi, xf.avi, cd.filedlg; scripts/win32/rtfm_fixture.py).
    from scripts.win32 import rtfm_fixture
    for image in rtfm_fixture.build(ROOT/'build/host/win32/rtfm'):
        shutil.copyfile(image,fixture_source/image.name)
        hashes[image.name]=hashlib.sha256((fixture_source/image.name).read_bytes()).hexdigest()
    # Same authored PE bytes under a separate, explicitly shimmed identity.
    shutil.copyfile(fixture_source/'console.exe',fixture_source/'shim-fixture.exe')
    hashes['shim-fixture.exe']=hashlib.sha256((fixture_source/'shim-fixture.exe').read_bytes()).hexdigest()
    (out/'fixtures').mkdir(exist_ok=True)
    for name in hashes:shutil.copyfile(fixture_source/name,out/'fixtures'/name)
    (out/'fixtures.json').write_text(json.dumps({'schema':1,'files':hashes},sort_keys=True,indent=2)+'\n')
    # The NE launch choke point opens this executable; it is a process,
    # outside the fixed-base builtin DLL store.
    from scripts.win16 import host as win16host
    win16host.build(out/'win16')
    return manifest

if __name__=='__main__': print(build())
