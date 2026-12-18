#!/usr/bin/env python3
"""Translate the pinned DLLs' embedded ATL registration into broker defaults.

The supported subset is deliberately closed: a changed Wine registration
grammar fails regeneration. No downloaded registry file is executed.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import re
import struct
from scripts.win32 import census
from scripts.win32 import registry_names

DLLS = ('jscript.dll', 'vbscript.dll', 'scrrun.dll', 'wshom.ocx')


def resources(pe):
    base, size = pe.dirs[2]
    def read(offset, count):
        if not 0 <= offset <= size - count:
            raise ValueError('registration resource outside directory')
        return pe.read(base + offset, count)
    def walk(offset, path):
        if len(path) >= 3:
            raise ValueError('registration resource depth')
        head = read(offset, 16)
        names, ids = struct.unpack_from('<HH', head, 12)
        for i in range(names + ids):
            name, ptr = struct.unpack('<II', read(offset + 16 + 8*i, 8))
            if name & 0x80000000:
                at = name & 0x7fffffff
                length, = struct.unpack('<H', read(at, 2))
                name = read(at + 2, length*2).decode('utf-16le')
            if ptr & 0x80000000:
                yield from walk(ptr & 0x7fffffff, (*path, name))
            elif len(path) == 2 and str(path[0]).upper() == 'WINE_REGISTRY':
                rva, count, _, _ = struct.unpack('<4I', read(ptr, 16))
                if count > 128*1024:
                    raise ValueError('registration size')
                yield pe.read(rva, count).rstrip(b'\0').decode('utf-8')
    yield from walk(0, ())


def parse(text, module, roots=('HKCR',)):
    """Rows (key, value name, value) of the HKCR blocks; with more ROOTS,
    rows (root, key, value name, value) of each allowed root block."""
    tokens = re.findall(r"'(?:[^']|'')*'|[{}=]|[^\s{}=]+", text)
    at, rows = 0, []
    def take():
        nonlocal at
        if at >= len(tokens):
            raise ValueError('truncated registration')
        v = tokens[at]; at += 1
        if v.startswith("'"):
            if len(v)<2 or not v.endswith("'"):
                raise ValueError('unterminated registration string')
            v = v[1:-1].replace("''", "'")
        elif "'" in v:
            raise ValueError('invalid registration token')
        return v.replace('%MODULE%', 'C:\\WINDOWS\\SYSTEM\\' + module).replace('%%', '%')
    def block(parent):
        nonlocal at
        while at < len(tokens) and tokens[at] != '}':
            name = take()
            if name in ('NoRemove', 'ForceRemove'): name = take()
            value_name = None
            if name == 'val': value_name, name = take(), ''
            key = parent + ('\\' if parent and name else '') + name
            value = None
            if at < len(tokens) and tokens[at] == '=':
                take()
                if take() != 's': raise ValueError('non-string registration value')
                value = take()
            if not key or len(key) > 480 or '%' in key or (value is not None and '%' in value and '%1' not in value and '%*' not in value):
                # SystemRoot is deliberately resolved to the Windows 98 directory.
                if value is None or '%SystemRoot%' not in value: raise ValueError('unresolved registration substitution')
                value = value.replace('%SystemRoot%', 'C:\\WINDOWS')
            rows.append((root, key, value_name or '', value))
            if at < len(tokens) and tokens[at] == '{':
                take(); block(key)
                if take() != '}': raise ValueError('registration braces')
    while at < len(tokens):
        root = take()
        if root not in roots or take() != '{': raise ValueError('unexpected registry root')
        block('')
        if take() != '}': raise ValueError('registration braces')
    return [r[1:] for r in rows] if roots == ('HKCR',) else rows


def merged(folder, dlls):
    merged = {}
    for dll in dlls:
        scripts = list(resources(census.PE((Path(folder)/dll).read_bytes())))
        if not scripts: raise ValueError('missing registration: ' + dll)
        for script in scripts:
            for key, name, value in parse(script, dll):
                identity = (registry_names.name_key(key), registry_names.name_key(name))   # fx-regcase: the registry's rule
                if value is not None or identity not in merged:
                    merged[identity] = (key, name, value)
    return merged


def rows(folder):
    merged_rows = merged(folder, DLLS)
    # Both shell and command line hosts use the same engine registration.
    for ext, cls, engine in (('.js', 'JSFile', 'JScript'), ('.vbs', 'VBSFile', 'VBScript')):
        for key, value in ((ext, cls), (cls+'\\ScriptEngine', engine),
            (cls+'\\shell', 'Open'),
            (cls+'\\shell\\Open\\command', '"C:\\WINDOWS\\WSCRIPT.EXE" "%1" %*'),
            (cls+'\\shell\\Open2\\command', '"C:\\WINDOWS\\COMMAND\\CSCRIPT.EXE" "%1" %*'),
            (cls+'\\shell\\Edit\\command', '"/Programs/ciuknote" "%1"')):
            merged_rows[(registry_names.name_key(key), '')] = (key, '', value)
    for key, value in WSH_FILE_ROWS:
        merged_rows[(registry_names.name_key(key), '')] = (key, '', value)
    return sorted(merged_rows.values(), key=lambda v: (v[0].casefold(), v[1].casefold()))


# fx-bc-net7: .wsh script settings files run the script they name with their
# options; both hosts open them (Microsoft, "Setting and Customizing Script
# Properties (.wsh)"). //H:host rewrites the Open verbs of VBSFile, JSFile and
# WSHFile (sdk/win32/wsh_settings.inc).
WSH_FILE_ROWS = (('.wsh', 'WSHFile'), ('WSHFile', 'Windows Script Host Settings File'),
                 ('WSHFile\\shell', 'Open'),
                 ('WSHFile\\shell\\Open\\command', '"C:\\WINDOWS\\WSCRIPT.EXE" "%1" %*'),
                 ('WSHFile\\shell\\Open2\\command', '"C:\\WINDOWS\\COMMAND\\CSCRIPT.EXE" "%1" %*'),
                 ('WSHFile\\shell\\Edit\\command', '"/Programs/ciuknote" "%1"'),
                 # round 4: Windows Script Files (.wsf, XML jobs; sdk/win32/wsh_wsf.inc)
                 ('.wsf', 'WSFFile'), ('WSFFile', 'Windows Script File'), ('WSFFile\\shell', 'Open'),
                 ('WSFFile\\shell\\Open\\command', '"C:\\WINDOWS\\WSCRIPT.EXE" "%1" %*'),
                 ('WSFFile\\shell\\Open2\\command', '"C:\\WINDOWS\\COMMAND\\CSCRIPT.EXE" "%1" %*'),
                 ('WSFFile\\shell\\Edit\\command', '"/Programs/ciuknote" "%1"'))


def render(folder):
    table = rows(folder)
    lines = ['/* Generated from Wine 10.0 embedded WINE_REGISTRY resources.',
             ' * LGPL-2.1-or-later; notices in third_party/wine. Do not edit.',
             ' * scripts.win32.wsh_registration.render reproduces this table. */',
             'static const struct { const char *key, *name, *value; } wsh_defaults[] = {']
    for key, name, value in table:
        fields = ', '.join('NULL' if v is None else json.dumps(v) for v in (key, name, value))
        lines.append('    {' + fields + '},')
    lines.append('};')
    return '\n'.join(lines) + '\n'


# fx-bc-w32q round 3: the OLE system DLLs' own registration (what Windows
# Setup writes for OLE32, OLEAUT32 and RICHED20 and what their
# DllRegisterServer writes on Wine): the standard-marshalling proxy/stub
# classes (PSFactoryBuffer, PSOAInterface), every Interface\{IID} with its
# ProxyStubClsid32, the OLE automation and Text Object Model type
# libraries. Without them CoMarshalInterface cannot marshal IDataObject, so
# OleSetClipboard failed and rich edit Copy returned E_NOINTERFACE.
OLE_DLLS = (# fx-inst-ikernel: the OLE Automation type libraries 1.0 and 2.0
            # (HKCR\TypeLib\{00020430-...}) in C:\WINDOWS\SYSTEM, which every
            # typelib-marshalled IDispatch interface imports. First, so that
            # OLEAUT32's own rows for the stdole2 interfaces (names, proxies) win.
            'stdole2.tlb', 'stdole32.tlb',
            'ole32.dll', 'oleaut32.dll', 'riched20.dll',
            # fx-bc-oleoop: proxy/stub registrations (IServiceProvider for local servers)
            'actxprxy.dll')


def ole_rows(folder):
    return sorted(merged(folder, OLE_DLLS).values(), key=lambda v: (v[0].casefold(), v[1].casefold()))


def render_ole(folder):
    lines = ['/* Generated from Wine 10.0 embedded WINE_REGISTRY resources of ' + ', '.join(OLE_DLLS) + '.',
             ' * LGPL-2.1-or-later; notices in third_party/wine. Do not edit.',
             ' * scripts.win32.wsh_registration.render_ole reproduces this table. */',
             'static const struct { const char *key, *name, *value; } ole_defaults[] = {']
    for key, name, value in ole_rows(folder):
        fields = ', '.join('NULL' if v is None else json.dumps(v) for v in (key, name, value))
        lines.append('    {' + fields + '},')
    lines.append('};')
    return '\n'.join(lines) + '\n'


# fx-bc-w32q round 4: shell32's own registration (what Windows 98 Setup
# writes for SHELL32 and what Wine's DllRegisterServer writes): the Shell
# type library and automation interfaces, the shell's classes (Shortcut,
# Shell.Application, My Computer, the Recycle Bin, ...) with their
# InprocServer32, and the HKLM Explorer namespace. Rows are HKLM-relative
# paths (HKCR is HKLM\Software\Classes). Wine's Unix file system root
# ({9D20AAE8-...}, shfldr_unixfs.c) is a Wine-only desktop item that
# Windows 98 does not have; its namespace row is left out.
SHELL_DLLS = ('shell32.dll',)
SHELL_EXCLUDED = ('software\\microsoft\\windows\\currentversion\\explorer\\desktop\\namespace\\{9d20aae8-0625-44b0-9ca7-71889c2254d9}',)


def shell_rows(folder):
    merged_rows = {}
    for dll in SHELL_DLLS:
        scripts = list(resources(census.PE((Path(folder)/dll).read_bytes())))
        if not scripts: raise ValueError('missing registration: ' + dll)
        for script in scripts:
            for root, key, name, value in parse(script, dll, ('HKCR', 'HKLM')):
                path = ('Software\\Classes\\' + key) if root == 'HKCR' else key
                if registry_names.name_key(path) in {registry_names.name_key(x) for x in SHELL_EXCLUDED}: continue
                identity = (registry_names.name_key(path), registry_names.name_key(name))
                if value is not None or identity not in merged_rows:
                    merged_rows[identity] = (path, name, value)
    return sorted(merged_rows.values(), key=lambda v: (v[0].casefold(), v[1].casefold()))


def render_shell(folder):
    lines = ['/* Generated from Wine 10.0 embedded WINE_REGISTRY resources of ' + ', '.join(SHELL_DLLS) + '.',
             ' * LGPL-2.1-or-later; notices in third_party/wine. Do not edit. Keys are HKLM paths.',
             ' * scripts.win32.wsh_registration.render_shell reproduces this table. */',
             'static const struct { const char *key, *name, *value; } shell_defaults[] = {']
    for key, name, value in shell_rows(folder):
        fields = ', '.join('NULL' if v is None else json.dumps(v) for v in (key, name, value))
        lines.append('    {' + fields + '},')
    lines.append('};')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    import sys
    table = sys.argv[2] if len(sys.argv) > 2 else 'ole'
    sys.stdout.write((render_shell if table == 'shell' else render_ole)(sys.argv[1] if len(sys.argv) > 1 else 'build/win32/upper/pe'))
