"""IMAGEHLP.DLL, the Windows 98 PE image helpers (fx-inst-engines).

Windows 98 ships IMAGEHLP.DLL in SYSTEM; installers and their tools import it
statically (census 2026-11-19: the Ghost Installer 3.7 tools FileMan,
DepRslvr, WizLib and VBIniDep, `[win32] load IMAGEHLP.DLL missing-dll`, then
the installation rolled back). As in Wine 10.0 dlls/imagehlp/imagehlp.spec,
ImageNtHeader, ImageRvaToVa and ImageDirectoryEntryToData are NTDLL's Rtl
functions; the rest is sdk/win32/imagehlp/imagehlp.c. Other IMAGEHLP exports
(symbol and debug-information APIs; BindImage is a typed failure for the reused MSI) stay absent until a program
needs them.

w32crash: the path and loader helpers of Wine 10.0 (dlls/dbghelp/path.c,
dbghelp.c, dlls/imagehlp/access.c, imagehlp_main.c) are
sdk/win32/imagehlp/path.c: SearchTreeForFile (the Worms Armageddon CD
autorun declares it), MakeSureDirectoryPathExists, FindExecutableImage(Ex),
FindDebugInfoFile(Ex), SymMatchFileName, ImagehlpApiVersion(Ex),
TouchFileTimes, ImageLoad and ImageUnload. FindFileInPath and
FindFileInSearchPath are "@ stub" upstream and stay absent.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import hashlib
import subprocess
from scripts.win32 import census, codecs, stubs, win98_versions

ROOT = Path(__file__).resolve().parents[2]
FORWARDS = {'ImageNtHeader': 'ntdll.RtlImageNtHeader', 'ImageRvaToVa': 'ntdll.RtlImageRvaToVa',
            'ImageDirectoryEntryToData': 'ntdll.RtlImageDirectoryEntryToData'}
OWN = {'ImageRvaToSection': 12, 'MapAndLoad': 20, 'UnMapAndLoad': 4, 'CheckSumMappedFile': 16,
       'MapFileAndCheckSumA': 12, 'MapFileAndCheckSumW': 12, 'BindImage': 12,
       # w32crash: sdk/win32/imagehlp/path.c (Wine 10.0 dbghelp/imagehlp).
       'SearchTreeForFile': 12, 'MakeSureDirectoryPathExists': 4, 'FindExecutableImage': 12,
       'FindExecutableImageEx': 20, 'FindDebugInfoFile': 12, 'FindDebugInfoFileEx': 20,
       'SymMatchFileName': 16, 'ImagehlpApiVersion': 0, 'ImagehlpApiVersionEx': 4,
       'TouchFileTimes': 8, 'ImageLoad': 8, 'ImageUnload': 4}
SOURCES = ('imagehlp.c', 'path.c')


def build(out, base, flags):
    out = Path(out)
    objects = out / 'imagehlp-objects'
    objects.mkdir(parents=True, exist_ok=True)
    libraries = [codecs.import_library(objects, 'kernel32', {
        'SearchPathA': 24, 'CreateFileA': 28, 'CreateFileW': 28, 'CreateFileMappingA': 24, 'MapViewOfFile': 20,
        'UnmapViewOfFile': 4, 'CloseHandle': 4, 'GetFileSize': 8, 'GetProcessHeap': 0, 'HeapAlloc': 12,
        'HeapFree': 12, 'SetLastError': 4, 'SearchPathW': 24, 'CreateDirectoryA': 8, 'GetLastError': 0,
        'FindFirstFileW': 8, 'FindNextFileW': 8, 'FindClose': 4, 'MultiByteToWideChar': 24,
        'WideCharToMultiByte': 32, 'GetSystemTime': 4, 'SystemTimeToFileTime': 8, 'SetFileTime': 16}),
        codecs.import_library(objects, 'ntdll', {'RtlImageNtHeader': 4})]
    objs = []
    for source in SOURCES:
        obj = objects / (Path(source).stem + '.obj')
        subprocess.run(['clang', *flags, '-c', str(ROOT / 'sdk/win32/imagehlp' / source), '-o', str(obj)], check=True)
        objs.append(obj)
    definition = objects / 'imagehlp.def'
    definition.write_text('LIBRARY imagehlp.dll\nEXPORTS\n' + ''.join(
        ' %s=%s\n' % (name, target) for name, target in sorted(FORWARDS.items())) + ''.join(
        ' %s=_%s@%d\n' % (name, name, size) for name, size in sorted(OWN.items())))
    rc = objects / 'imagehlp-version.rc'
    rc.write_text(win98_versions.apply('imagehlp.dll',
        'LANGUAGE 9,1\n1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\n'
        'FILEOS 0x40004\nFILETYPE 2\nBEGIN\n BLOCK "StringFileInfo"\n BEGIN\n  BLOCK "040904E4"\n  BEGIN\n'
        '   VALUE "FileDescription", "CiukiOS image helper\\0"\n   VALUE "FileVersion", "0.0.0.0\\0"\n'
        '   VALUE "ProductName", "CiukiOS\\0"\n   VALUE "ProductVersion", "0.0.0.0\\0"\n  END\n END\n'
        ' BLOCK "VarFileInfo"\n BEGIN\n  VALUE "Translation", 0x409, 1252\n END\nEND\n'))
    resource = rc.with_suffix('.res')
    subprocess.run(['llvm-rc', '/fo', str(resource), str(rc)], check=True)
    image = out / 'imagehlp.dll'
    subprocess.run(list(map(str, ['lld-link', '/machine:x86', '/dll', '/noentry', '/nodefaultlib', '/safeseh:no',
        '/base:' + hex(base), '/timestamp:0', '/incremental:no', '/subsystem:windows,4.0', '/osversion:4.0',
        '/def:' + str(definition), '/out:' + str(image), *objs, *libraries, resource])), check=True)
    raw = image.read_bytes()
    return {'name': image.name, 'path': image.name, 'base': base, 'size': census.PE(raw).size,
            'sha256': hashlib.sha256(raw).hexdigest(), 'version': stubs.image_version(raw)}
