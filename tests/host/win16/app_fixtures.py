import os, json, struct, subprocess, hashlib, shutil
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/"build/host/win16/apps"
def env():
    OUT.mkdir(parents=True,exist_ok=True)
    return dict(os.environ,TMPDIR=str(OUT))
def watcom():
    """Open Watcom 1.9 Win16 compiler pieces, extracted once from the pinned
    installer (build/downloads/openwatcom, or the main checkout's) into
    build/tools/ow19-win16. Returns None when the installer is absent."""
    tools = ROOT / 'build/tools/ow19-win16'
    if (tools / 'binl/wcl').exists() and (tools / 'lib286/win/clibs.lib').exists():
        return tools
    for base in (ROOT, ROOT.parent / 'CiukiOS'):
        installer = base / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
        if installer.exists():
            break
    else:
        return None
    tools.mkdir(parents=True, exist_ok=True)
    subprocess.run(['nice', '-n', '19', 'unzip', '-q', '-o', str(installer), 'binl/wcc', 'binl/wcl', 'binl/wlink',
                    'binl/wrc', 'binl/*.lnk', 'h/*', 'lib286/*', '-x', 'h/os2/*', 'h/nt/*', 'h/os21x/*',
                    'lib286/os2/*'], cwd=tools, check=True, timeout=300)
    for tool in (tools / 'binl').iterdir():
        tool.chmod(0o755)
    return tools


APPS = ROOT / 'tests/host/win16/apps'


def build_app(tools, name, libs=(), rc=None):
    """Builds tests/host/win16/apps/<name>.c as a small-model Windows 3.x NE
    (exported procedures with Windows prologs, -zW) and binds its .rc."""
    out = OUT / 'apps'
    out.mkdir(parents=True, exist_ok=True)
    exe = out / f'{name}.exe'
    environment = dict(env(), WATCOM=str(tools), INCLUDE=f"{tools / 'h'}:{tools / 'h/win'}",
                       PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    subprocess.run(['nice', '-n', '19', str(tools / 'binl/wcl'), '-q', '-bt=windows', '-l=windows', '-ms', '-0', '-zW',
                    f'-i={APPS}', f'-fe={exe}', str(APPS / f'{name}.c'), *libs], cwd=out, env=environment,
                   check=True, timeout=120)
    if rc:
        subprocess.run(['nice', '-n', '19', str(tools / 'binl/wrc'), '-q', '-bt=windows', f'-i={APPS}',
                        f"-i={tools / 'h/win'}", str(APPS / rc), str(exe)], cwd=out, env=environment,
                       check=True, timeout=120)
    return exe


def import_names(tools):
    """(module, ordinal) <-> name from the IMPDEF records of Watcom's Win16
    import libraries: an independent source for the fixtures' API names."""
    by_ordinal, by_name = {}, {}
    for lib in sorted((tools / 'lib286/win').glob('*.lib')):
        data, at = lib.read_bytes(), 0
        while (at := data.find(b'\xa0\x01', at)) >= 0:
            if at >= 4 and data[at-4] == 0x88 and data[at+2]:
                j = at + 3
                name = data[j+1:j+1+data[j]].decode('latin-1'); j += 1 + data[j]
                module = data[j+1:j+1+data[j]].decode('latin-1').upper(); j += 1 + data[j]
                ordinal = struct.unpack_from('<H', data, j)[0]
                by_ordinal[(module, ordinal)] = name.upper()
                by_name[f'{module}.{name.upper()}'] = f'{module}.{ordinal}'
            at += 2
    return by_ordinal, by_name


def manifest():
    return json.loads((APPS / 'fixtures.json').read_text())


def build_all(tools):
    spec = manifest()['fixtures']
    prebuilt=os.environ.get('CIUKI_APP16_PREBUILT')
    if prebuilt:
        out=OUT/'apps';out.mkdir(parents=True,exist_ok=True);images={}
        for name,f in spec.items():
            for source,digest in f['source_sha256'].items():
                assert hashlib.sha256((APPS/source).read_bytes()).hexdigest()==digest, source
            source=Path(prebuilt)/(name+'.exe')
            assert hashlib.sha256(source.read_bytes()).hexdigest()==f['ne_sha256'], name
            images[name]=out/(name+'.exe');shutil.copyfile(source,images[name])
        return images
    return {name: build_app(tools, name, f.get('libs', ()), f.get('rc')) for name, f in spec.items()}




def watcom386():
    """Open Watcom 1.9 Win386 pieces (wcc386, wlink, wbind, wrc, the 32-bit
    Windows libraries, the win386.ext supervisor and the Generic sample),
    extracted once from the pinned installer into build/tools/ow19-win386.
    Returns None when the installer is absent."""
    tools = ROOT / 'build/tools/ow19-win386'
    if (tools / 'binl/wbind').exists() and (tools / 'binw/win386.ext').exists() and \
       (tools / 'binw/w386dll.ext').exists() and (tools / 'samples/dll/dll32.c').exists() and \
       (tools / 'samples/win/generic/generic.c').exists():
        return tools
    for base in (ROOT, ROOT.parent / 'CiukiOS'):
        installer = base / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
        if installer.exists():
            break
    else:
        return None
    tools.mkdir(parents=True, exist_ok=True)
    subprocess.run(['nice', '-n', '19', 'unzip', '-q', '-o', str(installer), 'binl/wcc386', 'binl/wlink', 'binl/wbind',
                    'binl/wrc', 'binl/*.lnk', 'h/*', 'lib386/win/*', 'binw/win386.ext', 'binw/w386dll.ext',
                    'samples/win/generic/*', 'samples/dll/*',
                    '-x', 'h/os2/*', 'h/nt/*', 'h/os21x/*'], cwd=tools, check=True, timeout=300)
    for tool in (tools / 'binl').iterdir():
        tool.chmod(0o755)
    return tools


def build_win386(tools):
    """Builds the Win386 fixtures as Windows 98 runs them: a 32-bit REX image
    bound by wbind to the win386.ext supervisor (an NE program). `w386demo`
    is authored here; `generic` is Open Watcom's own Win386 sample
    (samples/win/generic, built with its makefile's options)."""
    out = OUT / 'win386'
    out.mkdir(parents=True, exist_ok=True)
    environment = dict(env(), WATCOM=str(tools), INCLUDE=f"{tools / 'h'}:{tools / 'h/win'}",
                       PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    generic = tools / 'samples/win/generic'
    def run(*command):
        subprocess.run(['nice', '-n', '19', *map(str, command)], cwd=out, env=environment, check=True, timeout=120)
    run(tools / 'binl/wcc386', '-q', '-zW', '-bt=windows', f'-i={APPS}', APPS / 'w386demo.c', '-fo=w386demo.obj')
    run(tools / 'binl/wlink', 'op', 'q', 'system', 'win386', 'file', 'w386demo.obj', 'name', 'w386demo.rex')
    run(tools / 'binl/wbind', 'w386demo', '-q', '-n', '-s', tools / 'binw/win386.ext')
    run(tools / 'binl/wcc386', '-q', '-zW', '-bt=windows', f'-i={generic}', generic / 'generic.c', '-fo=generic.obj')
    run(tools / 'binl/wlink', 'op', 'q', 'system', 'win386', 'option', 'mindata=100K', 'option', 'maxdata=100K',
        'option', 'stack=8k', 'file', 'generic.obj', 'name', 'generic.rex')
    for name in ('generic.rc', 'generic.ico', 'generic.h'):
        shutil.copyfile(generic / name, out / name)
    run(tools / 'binl/wbind', 'generic', '-q', '-s', tools / 'binw/win386.ext', '-R', '-q', '-bt=windows', '-30',
        f"-i={tools / 'h/win'}", 'generic.rc')
    return {'w386demo': out / 'w386demo.exe', 'generic': out / 'generic.exe'}


def build_thunk_dll(tools):
    """fx-bc-w16c round 2: assembles apps/thkdll16.asm with the pinned wasm
    and links it as a Windows 3.x NE DLL without a C runtime; the expected
    Windows version (NE offset 3Eh) is 4.0, so KERNEL calls DllEntryPoint."""
    wasm = tools / 'binl/wasm'
    if not wasm.exists():
        for base in (ROOT, ROOT.parent / 'CiukiOS'):
            installer = base / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
            if installer.exists():
                subprocess.run(['nice', '-n', '19', 'unzip', '-q', '-o', str(installer), 'binl/wasm'], cwd=tools,
                               check=True, timeout=300)
                break
        wasm.chmod(0o755)
    out = OUT / 'apps'
    out.mkdir(parents=True, exist_ok=True)
    environment = dict(env(), WATCOM=str(tools), PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    obj, dll = out / 'thkdll16.obj', out / 'THKDLL16.DLL'
    subprocess.run(['nice', '-n', '19', str(wasm), '-q', f'-fo={obj}', str(APPS / 'thkdll16.asm')], cwd=out,
                   env=environment, check=True, timeout=120)
    directives = out / 'thkdll16.lnk'
    directives.write_text('format windows dll\nname ' + str(dll) + '\nfile ' + str(obj) + '\n'
                          'option quiet\noption caseexact\n'
                          'export DllEntryPoint, ThkAdd, ThkNeg, ThkConnected, ThkLs, THK_THUNKDATA16, THK_THUNKDATA16LS\n'
                          'import ThunkConnect16 KERNEL.651\nimport C16ThkSL01 KERNEL.631\n')
    subprocess.run(['nice', '-n', '19', str(tools / 'binl/wlink'), f'@{directives}'], cwd=out, env=environment,
                   check=True, timeout=120)
    image = bytearray(dll.read_bytes())
    ne = struct.unpack_from('<I', image, 0x3c)[0]
    struct.pack_into('<H', image, ne + 0x3e, 0x0400)
    dll.write_bytes(bytes(image))
    return dll


def build_win386_dll(tools16, tools386):
    """fx-bc-w16c round 3: Open Watcom 1.9's own DLL sample (samples/dll),
    built with its makefile options: DLL32.DLL is a 32-bit Win386 DLL (wlink
    system win386, wbind -d with the w386dll.ext supervisor) whose WinMain
    registers Lib1..Lib3 and WEP with DefineDLLEntry; GEN16.EXE is the
    16-bit caller (Win386LibEntry with the entry index as last argument,
    and the supervisor's WEP); DLL16.DLL is its plain 16-bit DLL test. The
    files are named as GEN16 loads them, in one library directory."""
    sample = tools386 / 'samples/dll'
    out = OUT / 'apps/w386dll'
    out.mkdir(parents=True, exist_ok=True)
    def run(tools, *command):
        environment = dict(env(), WATCOM=str(tools), INCLUDE=f"{tools / 'h'}:{tools / 'h/win'}",
                           PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
        subprocess.run(['nice', '-n', '19', *map(str, command)], cwd=out, env=environment, check=True, timeout=120)
    run(tools16, tools16 / 'binl/wcc', '-q', '-mc', '-zu', '-bd', '-zc', '-bt=windows', sample / 'dll16.c', '-fo=dll16.obj')
    run(tools16, tools16 / 'binl/wlink', 'op', 'q', 'system', 'windows', 'dll', 'initinstance', 'memory', 'file', 'dll16.obj',
        'option', 'oneautodata', 'option', 'heapsize=32K', 'libfile', tools16 / 'lib286/win/libentry.obj',
        'export', 'WEP', 'RESIDENT', 'name', 'DLL16.DLL')
    run(tools16, tools16 / 'binl/wcc', '-q', '-bt=windows', sample / 'gen16.c', '-fo=gen16.obj')
    run(tools16, tools16 / 'binl/wlink', 'op', 'q', 'system', 'windows', 'memory', 'font', 'file', 'gen16.obj',
        'option', 'stack=8K', 'option', 'heapsize=32K', 'name', 'GEN16.EXE')
    # OW 1.9's _win386.h prototypes WEP as `int CALLBACK WEP(int)` while its
    # `#define int short` and `#define __far` (empty) are active, i.e. a near
    # short function, so the sample's `int FAR PASCAL WEP( int )` no longer
    # compiles (E1057/E1062). The runtime's __WEP (clib cstrtw32.asm) calls
    # WEP with `push eax; push cs; call WEP`, a simulated far call, so the
    # function must stay far pascal: the header's prototype is renamed away
    # and WEP is defined as the sample means it, with 16-bit WORD width.
    source = (sample / 'dll32.c').read_text(encoding='latin-1')
    assert 'int FAR PASCAL WEP( int nParameter )' in source and '#include <windows.h>' in source
    source = source.replace('#include <windows.h>', '#define WEP WEP_header_prototype\n#include <windows.h>\n#undef WEP', 1)
    (out / 'dll32.c').write_text(source.replace('int FAR PASCAL WEP( int nParameter )',
                                                'short FAR PASCAL WEP( short nParameter )'), encoding='latin-1')
    run(tools386, tools386 / 'binl/wcc386', '-q', '-bd', '-zc', '-bt=windows', out / 'dll32.c', '-fo=dll32.obj')
    run(tools386, tools386 / 'binl/wlink', 'op', 'q', 'system', 'win386', 'file', 'dll32.obj', 'option', 'stack=12K',
        'option', 'maxdata=8K', 'option', 'mindata=4K', 'name', 'dll32.rex')
    run(tools386, tools386 / 'binl/wbind', 'dll32', '-q', '-d', '-n', '-s', tools386 / 'binw/w386dll.ext')
    (out / 'dll32.dll').replace(out / 'DLL32.DLL')
    return {'gen16': out / 'GEN16.EXE', 'dll16': out / 'DLL16.DLL', 'dll32': out / 'DLL32.DLL'}
