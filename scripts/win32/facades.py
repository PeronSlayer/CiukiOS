#!/usr/bin/env python3
"""Build f5-07A PE facades and account for every named census import."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, stubs, stub_signatures, win98_exports

CORE = ROOT / 'sdk/win32'
CENSUS = ROOT / 'docs/design/research/win32-layer-2026-10-14.md'
DLLS = ('advapi32.dll', 'version.dll', 'lz32.dll')
# ADVAPI32 4.80 CryptoAPI exports (Chappell "ADVAPI32 Functions": "4.0 from Windows NT 4.0, and higher" and
# "4.80 and higher"; CryptGetLocalKeyLimits is 4.90 only), forwarded to ADVCRYPT.
CRYPT_FORWARDS = tuple('''CryptAcquireContextA CryptAcquireContextW CryptContextAddRef CryptCreateHash CryptDecrypt
    CryptDeriveKey CryptDestroyHash CryptDestroyKey CryptDuplicateHash CryptDuplicateKey CryptEncrypt
    CryptEnumProviderTypesA CryptEnumProviderTypesW CryptEnumProvidersA CryptEnumProvidersW CryptExportKey
    CryptGenKey CryptGenRandom CryptGetDefaultProviderA CryptGetDefaultProviderW CryptGetHashParam
    CryptGetKeyParam CryptGetProvParam CryptGetUserKey CryptHashData CryptHashSessionKey CryptImportKey
    CryptReleaseContext CryptSetHashParam CryptSetKeyParam CryptSetProvParam CryptSetProviderA
    CryptSetProviderExA CryptSetProviderExW CryptSetProviderW CryptSignHashA CryptSignHashW
    CryptVerifySignatureA CryptVerifySignatureW'''.split())

def run(command):
    subprocess.run(list(map(str, command)), check=True)

def build(out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    names = stubs.imports(CENSUS.read_text())
    # fx-w32exports: every Windows 98 SE export of these DLLs (win98_exports).
    for dll in DLLS:
        names.setdefault(dll, set()).update(win98_exports.names(dll))
    required = out / 'required.txt'
    required.write_text('\n'.join(dll + '!' + name for dll in DLLS for name in sorted(names.get(dll, ()))) + '\n')
    stubs.generate([required], out)
    # Only imports used by these facades, with actual i386 stdcall arities.
    imports = {'CreateFileA': 28, 'CreateFileW': 28, 'GetFileSize': 8,
               'SetFilePointer': 16, 'ReadFile': 20, 'CloseHandle': 4,
               'GetProcessHeap': 0, 'HeapAlloc': 12, 'HeapFree': 12,
               'SetLastError': 4, 'OpenFile': 12, '_lread': 12, '_lwrite': 12,
               '_llseek': 12, '_lclose': 4, 'WideCharToMultiByte': 32,
               'MultiByteToWideChar': 24,
               # f5-20A: RegGetValue/RegLoadMUIString environment expansion and
               # string-table lookup.
               'ExpandEnvironmentStringsA': 12, 'ExpandEnvironmentStringsW': 12,
               'LoadLibraryExA': 12, 'FreeLibrary': 4, 'FindResourceA': 12,
               'LoadResource': 8, 'SizeofResource': 8}
    imports.update(_lopen=8,_lcreat=8,LZCopy=8,DeleteFileA=4,CopyFileA=12,GetModuleFileNameA=12,GetLastError=0,GetFileAttributesA=4)
    imports.update(GetComputerNameA=8)  # RegConnectRegistry local-name check
    # fx-bc-acc1: VerInstallFile keeps a forced-over newer file in the Version Conflict Manager folder.
    imports.update(GetWindowsDirectoryA=8,CreateDirectoryA=8,GetSystemTimeAsFileTime=4,WriteFile=20)
    # fx-installers: VerInstallFile's temporary file in the destination directory (VERxxxx.TMP, renamed into place).
    imports.update(MoveFileA=8,SetFileAttributesA=8,GetTickCount=0)
    # fx-inst-msi: ConvertSidToStringSid returns a LocalAlloc block (LocalFree releases it).
    imports.update(LocalAlloc=8)
    # fx-xf5: RegLoadKey/RegSaveKey/RegUnLoadKey/RegReplaceKey read and write the hive files in the caller.
    imports.update(FlushFileBuffers=4,MoveFileW=8,DeleteFileW=4,GetFullPathNameW=16,GetFileAttributesW=4,SetFileAttributesW=8)
    definition = out / 'kernel32-imports.def'
    definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n' + ''.join(f' {n}@{a}\n' for n, a in imports.items()))
    run(['llvm-dlltool', '-m', 'i386', '-k', '-d', definition, '-l', out/'kernel32.lib'])
    definition = out/'ntdll-imports.def'
    definition.write_text('LIBRARY ntdll.dll\nEXPORTS\n w32_stub_hit\n w32_shim_stub\n w32_report_refusal\n w32_shim_w_stub\n w32_server_exchange\n w32_server_exchange_modal\n'
                          ' w32_registry_forget\n w32_builtin_version\n w32_diag\n w32_stricmp\n w32_copy_string\n RtlAllocateHeap@12\n RtlFreeHeap@12\n'
                          # fx-exitproc: the exit-thread lock takeover (registry.c).
                          ' w32_get_services\n'
                          # sec-user-05: the machine SID over ntdll's REGISTRY link (identity.c).
                          ' w32_registry_machine\n RtlIsTextUnicode@12\n'
                          # fx-xf5 round 3: RegLoadKey/RegUnLoadKey hand the hive's open files (registry_hive.c).
                          ' w32_registry_hive_exchange\n'
                          # fx-safedisc round 4: the SCM's Secdrv answers in a secdrv@1 process (security.c).
                          ' w32_shim_current\n')
    run(['llvm-dlltool', '-m', 'i386', '-k', '-d', definition, '-l', out/'ntdll.lib'])
    store = {'schema': 1, 'dlls': []}
    coverage = {}
    implemented_by = {}
    base = 0x71000000
    for dll in DLLS:
        stem = dll[:-4]
        sources = [CORE/'services/bytes.c', CORE/'services/stack.S']
        if stem == 'advapi32':
            sources += [CORE/'advapi32'/n for n in ('registry.c','registry_ex.c','security.c','text.c','rpc.c','gate.S',
                                                    'identity.c','unicode.c','trustee.c',
                                                    # fx-inst-msi: MD5 (RFC 1321) and SID strings for Wine MSI
                                                    'md5.c','sidstring.c',
                                                    # fx-xf5: Windows 9x hive files (RegLoadKey family)
                                                    'registry_hive.c')]  # sec-user-05 token/SID/name facade; fx-w32exports trustees
        elif stem == 'version':
            sources += [CORE/'version/version.c', CORE/'version/install.c', CORE/'services/files.c', CORE/'advapi32/text.c']
        else:
            sources += [CORE/'lz32/lz32.c', CORE/'lz32/decode.c', CORE/'services/files.c']
            sources += [CORE/'lz32/mspack'/n for n in ('kwajd.c','szddd.c','lzssd.c','mszipd.c')]
        objects = []
        implemented = set()
        # Names defined outside security.c, whose bodies include the typed
        # W21 failures of the decided NT-only entry points.
        implemented_by[dll] = set()
        wide = []
        for i, source in enumerate(sources):
            obj = out/f'{stem}-{i}.obj'
            flags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-mno-sse', '-mno-sse2',
                     '-mno-mmx','-ffreestanding','-fno-builtin','-fno-stack-protector','-O1',
                     '-Wall','-Wextra','-Werror','-I'+str(CORE/'include'), '-I'+str(ROOT/'src/kernel/include')]
            if source.suffix == '.S':
                flags += ['-Wno-unused-command-line-argument']
            if stem == 'lz32':
                flags += ['-DMSPACK_NO_DEFAULT_SYSTEM', '-DSIZEOF_OFF_T=8',
                          '-I'+str(CORE/'lz32/compat'), '-I'+str(CORE/'lz32/mspack')]
                if source.parent.name == 'mspack':
                    flags += ['-Wno-unused-parameter','-Wno-sign-compare']
            run(['clang', *flags, '-c', source, '-o', obj])
            objects.append(obj)
            nm = subprocess.run(['llvm-nm','--defined-only',str(obj)],check=True,capture_output=True,text=True).stdout
            # Public facade implementations have stdcall decoration; helper
            # functions and the cdecl libmspack API never become PE exports.
            if source.name in ('registry.c','registry_ex.c','security.c','identity.c','unicode.c','trustee.c','version.c','install.c','lz32.c',
                               'md5.c','sidstring.c','registry_hive.c'):
                implemented.update(re.findall(r'\b_([A-Za-z][A-Za-z0-9_]*)@\d+\b', nm))
                if source.name != 'security.c':
                    implemented_by[dll].update(re.findall(r'\bT _([A-Za-z][A-Za-z0-9_]*)@\d+\b', nm))
                for name,bytes_ in re.findall(r'\bT _([A-Za-z][A-Za-z0-9_]*W)@(\d+)\b',nm):
                    run(['llvm-objcopy','--redefine-sym',f'_{name}@{bytes_}=_w32_real_{name}@{bytes_}',obj])
                    wide.append((name,int(bytes_)))
        gates=out/(stem+'-wide.c')
        gates.write_text(stub_signatures.DECLARATIONS+'\n__declspec(dllimport) int w32_shim_w_stub(const char *);\n'+
            '\n'.join(stub_signatures.wide_gate(dll,n,b,i) for i,(n,b) in enumerate(wide))+'\n')
        obj=out/(stem+'-wide.obj')
        run(['clang',*flags,'-c',gates,'-o',obj]);objects.append(obj)
        # Windows version API language names share KERNEL32's NLS data.
        forwards = {n: 'kernel32.'+n for n in ('VerLanguageNameA','VerLanguageNameW')} if stem == 'version' else {}
        # fx-gap61 (W32-2): the CryptoAPI 1.0 client of the Windows 98 ADVAPI32 is the upstream Wine advapi32
        # crypt.c, built as the upper module ADVCRYPT (scripts/win32/wine_upper.py, patch 0043); the Crypt*
        # exports forward to it, as the Windows 98 ADVAPI32 exports them.
        if stem == 'advapi32':
            forwards.update({n: 'advcrypt.'+n for n in CRYPT_FORWARDS})
        lacking = win98_exports.implemented(dll) - implemented - forwards.keys()
        if lacking:
            raise ValueError(dll + ' lacks Windows 98 implementations: ' + ', '.join(sorted(lacking)))
        unresolved = names.get(dll,set()) - implemented - forwards.keys()
        source = out/(stem+'-stubs.c')
        bodies=[stub_signatures.body(dll,n,f'stub{i}',i) for i,n in enumerate(sorted(unresolved))]
        source.write_text(stub_signatures.DECLARATIONS+'\n'+'\n'.join(b[0] for b in bodies))
        obj = out/(stem+'-stubs.obj')
        run(['clang','--target=i686-pc-windows-msvc','-march=pentiumpro','-ffreestanding','-fno-stack-protector','-O1','-c',source,'-o',obj])
        objects.append(obj)
        definition = out/(stem+'.def')
        definition.write_text('LIBRARY '+dll+'\nEXPORTS\n'+''.join(' '+n+'\n' for n in sorted(implemented))+
                              ''.join(f' {n}={target}\n' for n,target in sorted(forwards.items()))+
                              ''.join(f' {n}={bodies[i][1]}\n' for i,n in enumerate(sorted(unresolved))))
        resource = out/(stem+'.res')
        rc = out/(stem+'.rc')
        rc.write_text(rc.read_text().replace('placeholder', 'system facade'))
        run(['llvm-rc','/fo',resource,rc])
        image = out/dll
        run(['lld-link','/machine:x86','/dll','/noentry','/nodefaultlib','/safeseh:no',
             '/base:'+hex(base),'/timestamp:0','/incremental:no','/subsystem:windows,4.0',
             '/osversion:4.0','/def:'+str(definition),'/out:'+str(image),*objects,resource,
             out/'ntdll.lib',out/'kernel32.lib'])
        raw = image.read_bytes()
        pe = census.PE(raw)
        coverage[dll] = {n: 'implemented' if n in implemented else 'forwarder '+forwards[n] if n in forwards else 'W21 stub'
                         for n in sorted(names.get(dll,set()) | forwards.keys())}
        actual = {n for e in census.inspect(raw)['exports'] for n in e['names']}
        if not set(coverage[dll]) <= actual:
            raise ValueError('missing census exports')
        store['dlls'].append({'name':dll,'path':dll,'base':base,'size':pe.size,
                              'sha256':hashlib.sha256(raw).hexdigest(),'version':stubs.image_version(raw)})
        base += (pe.size+65535)&~65535
    (out/'builtin-store.json').write_text(json.dumps(store,indent=2,sort_keys=True)+'\n')
    # f5-20A: every decision of config/wine-upper.json owned by these DLLs.
    from scripts.win32 import kernel32
    upper = {}
    for dll in ('advapi32.dll', 'version.dll'):
        actual = {n for e in census.inspect((out/dll).read_bytes())['exports'] for n in e['names']}
        upper[dll] = []
        for row in kernel32.upper_decisions(dll):
            if row['name'] not in actual:
                raise ValueError(dll + ' lacks the decided reused-DLL export ' + row['name'])
            # fx-inst-msi: a decided W21 export the facade now implements
            # (ConvertSidToStringSidW) is bound to the implementation.
            w21 = row['action'] == 'core-w21-stub' and row['name'] not in implemented_by[dll]
            upper[dll].append(dict(row, status='W21 typed failure' if w21 else 'implemented'))
    (out/'upper-coverage.json').write_text(json.dumps(upper, indent=2, sort_keys=True)+'\n')
    (out/'coverage.json').write_text(json.dumps(coverage,indent=2,sort_keys=True)+'\n')
    stubs.verify_store(out/'builtin-store.json')
    return store

if __name__ == '__main__':
    build(Path(sys.argv[1]) if len(sys.argv)>1 else ROOT/'build/apps/w32srv/builtin')
