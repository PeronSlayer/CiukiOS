import os, json, struct, subprocess, hashlib, shutil
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/"build/host/win16/apps"
def owned_run(*args, **kwargs):
    """Use runner ownership when imported for an in-process fixture build."""
    import sys
    lifetime = sys.modules.get('runner_lifetime') or sys.modules.get('scripts.test.runner_lifetime')
    return (lifetime.run if lifetime is not None else subprocess.run)(*args, **kwargs)


def env():
    OUT.mkdir(parents=True,exist_ok=True)
    return dict(os.environ,TMPDIR=str(OUT))
def main_tree(root=None):
    """The main working tree of a git worktree (its .git file names
    <main>/.git/worktrees/<name>): worktrees share its build/downloads."""
    root = ROOT if root is None else Path(root)
    common = root / '.git'
    if common.is_file():
        return Path(common.read_text().split(':', 1)[1].strip()).parents[2]
    return root
def installer(root=None):
    """The pinned Open Watcom 1.9 installer (config/openwatcom.json): this
    tree's build/downloads, then the main tree's (a worktree anywhere, e.g.
    ~/Desktop/CiukiDEV/<name>, finds it through its .git file), then the
    historical sibling checkout. None when absent.

    fx-betacases round 2: the sibling `ROOT.parent / 'CiukiOS'` alone missed
    the main tree of a worktree outside its parent folder, and the installer
    CD (scripts/win32/compat_fixture.py) then left out WIN16/WINEXEC.EXE."""
    root = ROOT if root is None else Path(root)
    for base in (root, main_tree(root), root.parent / 'CiukiOS'):
        candidate = base / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
        if candidate.exists():
            return candidate
    return None
def watcom():
    """Open Watcom 1.9 Win16 compiler pieces, extracted once from the pinned
    installer (build/downloads/openwatcom, or the main checkout's) into
    build/tools/ow19-win16. Returns None when the installer is absent."""
    tools = ROOT / 'build/tools/ow19-win16'
    if (tools / 'binl/wcl').exists() and (tools / 'lib286/win/clibs.lib').exists():
        return tools
    archive = installer()
    if archive is None:
        return None
    tools.mkdir(parents=True, exist_ok=True)
    owned_run(['nice', '-n', '19', 'unzip', '-q', '-o', str(archive), 'binl/wcc', 'binl/wcl', 'binl/wlink',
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
    # wlink writes the output name it is given into the NE's non-resident name table (the module
    # description): a relative name (wcl runs in OUT) keeps the image, and ne_sha256, the same in every
    # worktree; an absolute path made the digest depend on where the tree lives (fx-integfix11).
    owned_run(['nice', '-n', '19', str(tools / 'binl/wcl'), '-q', '-bt=windows', '-l=windows', '-ms', '-0', '-zW',
                    f'-i={APPS}', f'-fe={exe.name}', str(APPS / f'{name}.c'), *libs], cwd=out, env=environment,
                   check=True, timeout=120)
    if rc:
        owned_run(['nice', '-n', '19', str(tools / 'binl/wrc'), '-q', '-bt=windows', f'-i={APPS}',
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
    archive = installer()
    if archive is None:
        return None
    tools.mkdir(parents=True, exist_ok=True)
    owned_run(['nice', '-n', '19', 'unzip', '-q', '-o', str(archive), 'binl/wcc386', 'binl/wlink', 'binl/wbind',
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
        owned_run(['nice', '-n', '19', *map(str, command)], cwd=out, env=environment, check=True, timeout=120)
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
        archive = installer()
        if archive is not None:
            owned_run(['nice', '-n', '19', 'unzip', '-q', '-o', str(archive), 'binl/wasm'], cwd=tools,
                           check=True, timeout=300)
        wasm.chmod(0o755)
    out = OUT / 'apps'
    out.mkdir(parents=True, exist_ok=True)
    environment = dict(env(), WATCOM=str(tools), PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    obj, dll = out / 'thkdll16.obj', out / 'THKDLL16.DLL'
    owned_run(['nice', '-n', '19', str(wasm), '-q', f'-fo={obj}', str(APPS / 'thkdll16.asm')], cwd=out,
                   env=environment, check=True, timeout=120)
    directives = out / 'thkdll16.lnk'
    directives.write_text('format windows dll\nname ' + str(dll) + '\nfile ' + str(obj) + '\n'
                          'option quiet\noption caseexact\n'
                          'export DllEntryPoint, ThkAdd, ThkNeg, ThkConnected, ThkLs, THK_THUNKDATA16, THK_THUNKDATA16LS\n'
                          'import ThunkConnect16 KERNEL.651\nimport C16ThkSL01 KERNEL.631\n')
    owned_run(['nice', '-n', '19', str(tools / 'binl/wlink'), f'@{directives}'], cwd=out, env=environment,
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
        owned_run(['nice', '-n', '19', *map(str, command)], cwd=out, env=environment, check=True, timeout=120)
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


def szdd(data, name):
    """Microsoft SZDD (COMPRESS.EXE -r) compression of data: LZSS with a
    4096-byte ring initialised with spaces, writing from 4096-16, flag bytes
    LSB first (1 = literal), matches of 3..18 bytes coded as offset low byte
    then (offset high nibble << 4 | length - 3); header 'SZDD' 88 F0 27 33,
    'A', the last character of the file name, the expanded length (Wine 10.0
    dlls/kernel32/lzexpand.c reads this format)."""
    out = bytearray(b'SZDD\x88\xf0\x27\x33A' + name[-1:].upper().encode() + struct.pack('<I', len(data)))
    chains, i = {}, 0
    while i < len(data):
        flags, chunk, start = 0, bytearray(), len(out)
        for bit in range(8):
            if i >= len(data):
                break
            best, where = 0, 0
            for j in reversed(chains.get(bytes(data[i:i+3]), [])[-64:]):
                if j < i - 4000:
                    break
                n = 0
                while n < 18 and i + n < len(data) and j + n < i and data[j+n] == data[i+n]:
                    n += 1
                if n > best:
                    best, where = n, j
            if best >= 3:
                offset = (4096 - 16 + where) & 4095
                chunk += bytes([offset & 255, ((offset >> 4) & 0xf0) | (best - 3)])
                step = best
            else:
                flags |= 1 << bit
                chunk.append(data[i])
                step = 1
            for k in range(i, i + step):
                chains.setdefault(bytes(data[k:k+3]), []).append(k)
            i += step
        out.append(flags)
        out += chunk
    assert unszdd(bytes(out)) == bytes(data)
    return bytes(out)


def unszdd(data):
    """Independent SZDD expansion (the format above), for the self-check."""
    assert data[:8] == b'SZDD\x88\xf0\x27\x33' and data[8:9] == b'A'
    size = struct.unpack_from('<I', data, 10)[0]
    ring, pos, out, at = bytearray(b' ' * 4096), 4096 - 16, bytearray(), 14
    while len(out) < size and at < len(data):
        flags = data[at]; at += 1
        for bit in range(8):
            if len(out) >= size or at >= len(data):
                break
            if flags & (1 << bit):
                byte = [data[at]]; at += 1
            else:
                offset = data[at] | ((data[at+1] & 0xf0) << 4); length = (data[at+1] & 15) + 3; at += 2
                byte = []
                for k in range(length):
                    c = ring[(offset + k) & 4095]; byte.append(c); ring[pos] = c; pos = (pos + 1) & 4095; out.append(c)
                continue
            ring[pos] = byte[0]; pos = (pos + 1) & 4095; out.append(byte[0])
    return bytes(out[:size])


def versioned_ne(module, ms, ls, file_type=2):
    """A resource-only NE library with a 16-bit VS_VERSION_INFO (FILEVERSION
    ms.ls), as fixtures.synthetic builds CIUKIDLL.DLL."""
    from scripts.win16 import fixtures
    fixed = struct.pack('<13I', 0xfeef04bd, 0x10000, ms, ls, ms, ls, 0x3f, 0, 0x10001, file_type, 0, 0, 0)
    version = bytearray(struct.pack('<HH', 0, 52) + b'VS_VERSION_INFO\0')
    version += b'\0' * (-len(version) % 4); version += fixed; struct.pack_into('<H', version, 0, len(version))
    return fixtures.synthetic({'model': {'header': {'flags': 0x8000, 'heap': 0, 'stack': 0}, 'segments': [],
        'resident': [[module, 0]], 'resources': [{'type': 16, 'name': 1, 'hex': version.hex()}]}})


def setup_media(tools, directory):
    """The fx-bc-w16c round 4 installer media: SETUP.EXE (setup16, the
    bootstrapper), SETUP.LST, the compressed engine _MSSETUP.EX_
    (setupeng), VER.DL_, APP.EX_ (hello16) and COMMDLG.DL_, a Windows 3.1
    style COMMDLG.DLL carrying FILEVERSION 3.10.0.103. Returns the paths of
    the bootstrapper and the uncompressed APP.EXE."""
    directory.mkdir(parents=True, exist_ok=True)
    for old in directory.iterdir():
        old.unlink()
    bootstrap = build_app(tools, 'setup16', ('lzexpand.lib',))
    engine = build_app(tools, 'setupeng', ('ver.lib',))
    app = build_app(tools, 'hello16')
    (directory / 'SETUP.LST').write_bytes(b'[Params]\r\n    WndTitle = CiukiOS Fixture Setup\r\n'
        b'    TmpDirName = ~MSSTFQF.T\r\n    CmdLine = _MSSETUP.EXE\r\n[Files]\r\n'
        b'    _MSSETUP.EX_ = _MSSETUP.EXE\r\n    VER.DL_ = VER.DLL\r\n')
    (directory / '_MSSETUP.EX_').write_bytes(szdd(engine.read_bytes(), '_MSSETUP.EXE'))
    (directory / 'VER.DL_').write_bytes(szdd(versioned_ne('VER', 0x3000a, 0x67), 'VER.DLL'))
    (directory / 'COMMDLG.DL_').write_bytes(szdd(versioned_ne('COMMDLG', 0x3000a, 0x67), 'COMMDLG.DLL'))
    (directory / 'APP.EX_').write_bytes(szdd(app.read_bytes(), 'APP.EXE'))
    return bootstrap, app
