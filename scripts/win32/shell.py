#!/usr/bin/env python3
"""Build platform-owned shell entry points beside the reused Wine shell32.

The loader's explicit forwarding set applies to both the census placeholder
and the qualified reused DLL. Other Wine exports and provenance stay intact.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
from pathlib import Path
import re
import subprocess
from scripts.win32 import census, codecs
ROOT = Path(__file__).resolve().parents[2]
KERNEL = dict(codecs.KERNEL, SetLastError=4, GetLastError=0,
    CreateDirectoryA=8, CreateDirectoryW=8, RemoveDirectoryA=4, MoveFileA=8, CopyFileA=12,  # CreateDirectoryW: fx-gaps-b My Documents target
    DeleteFileA=4, GetFileAttributesA=4, GetFullPathNameA=16,
    FindFirstFileA=8, FindNextFileA=8, FindClose=4, CreateProcessA=40,
    MultiByteToWideChar=24, WriteFile=20, FlushFileBuffers=4,
    LoadLibraryExA=12, FreeLibrary=4, FindResourceA=12,
    LoadResource=8, SizeofResource=8,
    GetUserDefaultUILanguage=0)  # fx-l10n: file-operation progress (w32/ui_language.h)
KERNEL.update(GlobalLock=4, GlobalUnlock=4, GlobalSize=4, GlobalFree=4,
    HeapReAlloc=16, HeapSize=12,
    GetDriveTypeA=4, GetDiskFreeSpaceExA=16, GetSystemTime=4, SystemTimeToFileTime=8, Sleep=4)   # G2: SHFileOperation's Recycle Bin
KERNEL.update(CreateFileW=28, GetFileAttributesW=4, GetFileInformationByHandle=8,
    FindFirstFileW=8, FindNextFileW=8, GetTickCount=0)
KERNEL.update(GetEnvironmentVariableA=12)   # sec-user-05: USERPROFILE-derived personal folders
KERNEL.update(GetEnvironmentStringsA=0, FreeEnvironmentStringsA=4)  # App Paths child PATH
KERNEL.update(SetFileAttributesA=8)  # fx-installers: SHFileOperation clears FILE_ATTRIBUTE_READONLY before delete/overwrite
KERNEL.update(GetBinaryTypeA=8, GetShortPathNameA=12, SearchPathA=24)  # fx-openwith round 2: ShellExecute's long/short name decision (KB Q142275)

def build(out, base, flags):
    out = Path(out)
    objdir = out/'shell-objects'
    objdir.mkdir(parents=True, exist_ok=True)
    libraries = [codecs.import_library(objdir, 'kernel32', KERNEL),
        codecs.import_library(objdir, 'user32', {'MessageBoxA': 16, 'CiukiShellNotify': 12,
            'PrivateExtractIconExA': 20, 'PrivateExtractIconsA': 32,
            'DestroyIcon': 4, 'GetWindowLongA': 8, 'SetWindowLongA': 12,
            'GetPropA':8,'SetPropA':12,'RemovePropA':8,'DefWindowProcA':16,
            'RegisterClassA':4,'CreateWindowExA':48,'ShowWindow':8,'UpdateWindow':4,
            'SetWindowTextA':8,'PeekMessageA':20,'PostQuitMessage':4,
            'TranslateMessage':4,'DispatchMessageA':4,'DestroyWindow':4,
            'IsWindow':4,'CiukiShellOpenFolder':8,   # fx-q3vise: ShellExecute(Ex) of a folder
            'CiukiShellIcon':4,
            'CiukiShellAboutA':16,'CiukiShellAboutW':16,   # fx-aboutui: ShellAboutA/W
            'DdeInitializeA':16,'DdeCreateStringHandleA':12,'DdeFreeStringHandle':8,
            'DdeConnect':16,'DdeClientTransaction':32,'DdeDisconnect':4,'DdeUninitialize':4}),                    # fx-exeicons: SHGetFileInfo's default icons
        codecs.import_library(objdir, 'advapi32', {'RegOpenKeyExA': 20,
            'RegQueryValueExA': 24, 'RegCloseKey': 4, 'RegEnumKeyExA': 32,
            'CheckTokenMembership': 12})]   # sec-user-05: IsUserAnAdmin
    # cdecl diagnostic functions are exported by ntdll with plain names.
    definition = objdir/'ntdll.def'
    definition.write_text('LIBRARY ntdll.dll\nEXPORTS\n w32_diag\n w32_report_refusal\n w32_server_exchange\n')
    lib = objdir/'ntdll.lib'
    codecs.run(['llvm-dlltool', '-m', 'i386', '-d', definition, '-l', lib])
    libraries.append(lib)
    objects, exports = [], {}
    for source in [*sorted((ROOT/'sdk/win32/shell').glob('*.c')), ROOT/'apps/libdeskui/iconx.c',
                   ROOT/'sdk/win32/services/bytes.c', ROOT/'sdk/win32/services/stack.S']:
        obj = objdir/(source.stem+'.obj')
        extra = ['-Wno-unused-command-line-argument'] if source.suffix == '.S' else []
        codecs.run(['clang', *flags, *extra, '-c', source, '-o', obj])
        objects.append(obj)
        nm = subprocess.run(['llvm-nm', '--defined-only', str(obj)],
            capture_output=True, text=True, check=True).stdout
        exports.update({name: f'_{name}@{arity}' for name,arity in
            re.findall(r'\bT _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$', nm, re.M)})
    definition = objdir/'ciukishell.def'
    definition.write_text('LIBRARY ciukishell.dll\nEXPORTS\n'+''.join(
        f' {n}={body}\n' for n,body in sorted(exports.items())))
    image = out/'ciukishell.dll'
    resource_source = objdir/'version.rc'
    resource_source.write_text('1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\n'
        'FILEOS 0x40004\nFILETYPE 2\nBEGIN\nBLOCK "StringFileInfo"\nBEGIN\n'
        'BLOCK "040904E4"\nBEGIN\nVALUE "ProductName", "CiukiOS\\0"\nEND\nEND\n'
        'BLOCK "VarFileInfo"\nBEGIN\nVALUE "Translation", 0x409, 1252\nEND\nEND\n')
    resource = objdir/'version.res'
    codecs.run(['llvm-rc','/fo',resource,resource_source])
    subprocess.run(list(map(str,['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib',
        '/safeseh:no', '/base:'+hex(base), '/timestamp:0', '/incremental:no',
        '/subsystem:windows,4.0', '/osversion:4.0', '/def:'+str(definition),
        '/out:'+str(image), *objects, resource, *libraries])),check=True)
    # Private PE bridge used by native Explorer for ddeexec associations.
    helper_obj=objdir/'assocopen.obj'
    codecs.run(['clang',*flags,'-c',ROOT/'sdk/win32/tools/assocopen.c','-o',helper_obj])
    helper_kernel=codecs.import_library(objdir,'kernel32',{'GetCommandLineA':0,'ExitProcess':4,'GetLastError':0})
    helper_shell=codecs.import_library(objdir,'ciukishell',{'ShellExecuteExA':4})
    helper_user=codecs.import_library(objdir,'user32',{'MessageBoxA':16})
    codecs.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no',
        '/base:0x00400000','/timestamp:0','/incremental:no','/subsystem:windows,4.0',
        '/osversion:4.0','/out:'+str(out/'assocopen.exe'),helper_obj,helper_kernel,helper_shell,helper_user])
    # Native Mail Recipient -> installed Windows Simple MAPI provider.
    mail_obj=objdir/'sendmail.obj'
    codecs.run(['clang',*flags,'-c',ROOT/'sdk/win32/tools/sendmail.c','-o',mail_obj])
    mail_kernel=codecs.import_library(objdir,'kernel32',{
        'GetCommandLineA':0,'ExitProcess':4,'GetLastError':0,
        'GetProcessHeap':0,'HeapAlloc':12,'HeapFree':12,
        'CreateFileA':28,'ReadFile':20,'GetFileSize':8,'CloseHandle':4,
        'DeleteFileA':4,'GetFileAttributesA':4,'LoadLibraryA':4,
        'GetProcAddress':8,'FreeLibrary':4,'ExpandEnvironmentStringsA':12,
        'WideCharToMultiByte':32})
    mail_registry=codecs.import_library(objdir,'advapi32',{
        'RegOpenKeyExA':20,'RegQueryValueExA':24,'RegCloseKey':4})
    codecs.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no',
        '/base:0x00400000','/timestamp:0','/incremental:no','/subsystem:windows,4.0',
        '/osversion:4.0','/out:'+str(out/'sendmail.exe'),mail_obj,mail_kernel,mail_registry,helper_user])
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base,
        'size': census.PE(raw).size, 'sha256': hashlib.sha256(raw).hexdigest(),
        'version': [0,0,0,0]}
