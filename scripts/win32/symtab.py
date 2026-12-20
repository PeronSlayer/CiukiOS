#!/usr/bin/env python3
"""fx-hlfps: the ".csym" function table of CiukiOS's own Win32 modules.

The kernel's lease profiler names the hottest code of a game's busiest thread
every 10 s (src/kernel/core/lease_perf.inc, "[prof-hot]" records). For a
module CiukiOS builds itself (ntdll, kernel32, gdi32, user32, opengl32) it
reads the function at an address from this section of the module's own image,
in the process's context (src/kernel/proc/win32/diagnostics.c
w32_profile_symbol, src/kernel/proc/win32/csym.h); any other module (the
program's, a reused Wine DLL) is named by module and RVA only.

The table comes from lld-link's /map after the link: the "Publics by Value"
and "Static symbols" rows (MSVC map format, which lld-link writes) whose
address lies in an executable section. The section is appended after the last
one, so no code, data, export or relocation of the image moves; it is read-
only initialized data the loader maps like any other.

Layout (little endian, csym.h):
    header   magic "CSYM", version 1, count, names offset (from the section)
    entries  count x {rva, name offset (from the names)}, rva ascending
    names    NUL-terminated ASCII, [A-Za-z0-9_$@?.] only, at most 47 bytes

Windows has the same split: a module's exports name its public entry points
only, and its internal functions are named from separate symbol data (the
PDB, or the .dbg files of Windows 9x debugging tools), never by the loader.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import re
import struct

MAGIC = b'CSYM'
VERSION = 1
NAME_MAX = 47
COUNT_MAX = 32768
SECTION = b'.csym\0\0\0'
ALLOWED = re.compile(r'[^A-Za-z0-9_$@?.]')
ROW = re.compile(r'^\s*([0-9a-fA-F]{4}):([0-9a-fA-F]{8})\s+(\S+)\s+([0-9a-fA-F]{8,16})\s')


def plain(name):
    """The C name of a decorated i386 symbol: cdecl _f, stdcall _f@8,
    fastcall @f@8; C++ (?...) names stay decorated. Every name, C++ ones
    included (opengl32 links Mesa's GLSL compiler), is filtered and cut to
    the table's bound of NAME_MAX bytes (fx-hlfps review r1 finding 2)."""
    if name.startswith('?'):
        return ALLOWED.sub('_', name)[:NAME_MAX]
    if name.startswith('@'):
        name = name[1:]
    elif name.startswith('_'):
        name = name[1:]
    stdcall = re.match(r'^(.+)@\d+$', name)
    if stdcall:
        name = stdcall.group(1)
    return ALLOWED.sub('_', name)[:NAME_MAX]


def map_functions(text, base, executable):
    """(rva, name) of every map symbol whose RVA lies in an executable
    section (EXECUTABLE: (rva, size) pairs), lowest name first for an RVA
    shared by aliases (NtClose and ZwClose)."""
    rows = {}
    for line in text.splitlines():
        m = ROW.match(line)
        if not m or m.group(1) == '0000':
            continue
        name = m.group(3)
        if name.startswith(('$', '.', '__imp_', '___safe_se_handler')) or name.startswith('??_C@'):
            continue
        rva = int(m.group(4), 16) - base
        if not any(start <= rva < start + size for start, size in executable):
            continue
        name = plain(name)
        if name and (rva not in rows or name < rows[rva]):
            rows[rva] = name
    return sorted(rows.items())


def encode(functions):
    """The section's bytes."""
    if len(functions) > COUNT_MAX:
        raise ValueError('too many functions for the .csym table: %d' % len(functions))
    names = bytearray()
    entries = bytearray()
    offsets = {}
    for rva, name in functions:
        data = name.encode('ascii')
        if name not in offsets:
            offsets[name] = len(names)
            names += data + b'\0'
        entries += struct.pack('<II', rva, offsets[name])
    header = MAGIC + struct.pack('<III', VERSION, len(functions), 16 + len(entries))
    return bytes(header + entries + names)


def align(value, unit):
    return (value + unit - 1) & ~(unit - 1)


def sections(raw):
    pe = struct.unpack_from('<I', raw, 60)[0]
    count, olen = struct.unpack_from('<H', raw, pe + 6)[0], struct.unpack_from('<H', raw, pe + 20)[0]
    table = pe + 24 + olen
    rows = []
    for i in range(count):
        name, vsize, va, rawsize, rawptr = struct.unpack_from('<8sIIII', raw, table + 40 * i)
        flags = struct.unpack_from('<I', raw, table + 40 * i + 36)[0]
        rows.append({'name': name, 'vsize': vsize, 'va': va, 'rawsize': rawsize, 'rawptr': rawptr, 'flags': flags})
    return pe, table, rows


def checksum(raw, at):
    """The PE checksum (imagehlp CheckSumMappedFile), field at AT zeroed."""
    data = bytearray(raw)
    data[at:at + 4] = b'\0\0\0\0'
    if len(data) % 2:
        data += b'\0'
    total = 0
    for (word,) in struct.iter_unpack('<H', bytes(data)):
        total += word
        total = (total & 0xffff) + (total >> 16)
    total = (total & 0xffff) + (total >> 16)
    return (total + len(raw)) & 0xffffffff


def append(raw, blob):
    """RAW with BLOB as a new last read-only section named .csym."""
    raw = bytearray(raw)
    pe, table, rows = sections(raw)
    opt = pe + 24
    if struct.unpack_from('<H', raw, opt)[0] != 0x10b:
        raise ValueError('not a PE32 image')
    if any(r['name'] == SECTION for r in rows):
        raise ValueError('image already has a .csym section')
    sa, fa = struct.unpack_from('<II', raw, opt + 32)
    size_of_image, size_of_headers = struct.unpack_from('<II', raw, opt + 56)
    header = table + 40 * len(rows)
    first = min((r['rawptr'] for r in rows if r['rawsize']), default=size_of_headers)
    if header + 40 > min(size_of_headers, first):
        raise ValueError('no room for another section header')
    end = max(r['rawptr'] + r['rawsize'] for r in rows)
    if len(raw) != align(end, fa) and len(raw) != end:
        raise ValueError('image has data after its last section')
    va = align(max(r['va'] + max(r['vsize'], r['rawsize']) for r in rows), sa)
    if va != size_of_image:
        raise ValueError('SizeOfImage does not end at the last section')
    rawptr = align(len(raw), fa)
    rawsize = align(len(blob), fa)
    raw += b'\0' * (rawptr - len(raw))
    raw += blob + b'\0' * (rawsize - len(blob))
    struct.pack_into('<8sIIIIIIHHI', raw, header, SECTION, len(blob), va, rawsize, rawptr, 0, 0, 0, 0,
                     0x40000040)  # IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ
    struct.pack_into('<H', raw, pe + 6, len(rows) + 1)
    struct.pack_into('<I', raw, opt + 56, align(va + len(blob), sa))
    initialized = struct.unpack_from('<I', raw, opt + 8)[0]
    struct.pack_into('<I', raw, opt + 8, initialized + rawsize)
    if struct.unpack_from('<I', raw, opt + 64)[0]:
        struct.pack_into('<I', raw, opt + 64, checksum(raw, opt + 64))
    return bytes(raw)


def embed(image, link_map):
    """Append the .csym table of IMAGE from its lld-link map; returns the
    number of functions named."""
    image = Path(image)
    raw = image.read_bytes()
    pe, table, rows = sections(raw)
    base = struct.unpack_from('<I', raw, pe + 24 + 28)[0]
    executable = [(r['va'], max(r['vsize'], r['rawsize'])) for r in rows if r['flags'] & 0x20000000]
    functions = map_functions(Path(link_map).read_text(errors='replace'), base, executable)
    if not functions:
        raise ValueError('%s: no function in the link map' % image.name)
    image.write_bytes(append(raw, encode(functions)))
    return len(functions)


def lookup(raw, rva):
    """The (name, offset) of RVA from IMAGE bytes, as the kernel finds it
    (host tests)."""
    pe, table, rows = sections(raw)
    row = next(r for r in rows if r['name'] == SECTION)
    blob = raw[row['rawptr']:row['rawptr'] + row['vsize']]
    magic, version, count, names = struct.unpack_from('<4sIII', blob, 0)
    low, high, found = 0, count, None
    while low < high:
        mid = (low + high) // 2
        at, _ = struct.unpack_from('<II', blob, 16 + 8 * mid)
        if at <= rva:
            found, low = mid, mid + 1
        else:
            high = mid
    if found is None:
        return None
    at, offset = struct.unpack_from('<II', blob, 16 + 8 * found)
    name = blob[names + offset:names + offset + NAME_MAX + 1].split(b'\0')[0].decode('ascii')
    return name, rva - at
