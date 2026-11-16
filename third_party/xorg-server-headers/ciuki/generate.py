#!/usr/bin/env python3
"""Shared, deterministic server vocabulary and standard VGA mode view."""
from pathlib import Path
import hashlib,re,sys
ROOT=Path(__file__).resolve().parent.parent
SRC=ROOT/'upstream/hw/xfree86/vgahw/vgaHW.c'
source=SRC.read_text()
def function(name):
    match=re.search(r'(?m)^(Bool|CARD32)\n'+name+r'\([^;{]*\)\s*\{',source)
    if not match:raise ValueError(name)
    end=source.index('\n}',match.end())+2
    return 'static '+source[match.start():end]+'\n'
mode='/* Generated from pinned X server. See ../PATCHES.md. */\n'
mode+='static CARD32 vgaHWHBlankKGA(DisplayModePtr,vgaRegPtr,int,unsigned);\nstatic CARD32 vgaHWVBlankKGA(DisplayModePtr,vgaRegPtr,int,unsigned);\n'
for name in ('vgaHWInit','vgaHWHBlankKGA','vgaHWVBlankKGA'):
    mode+=function(name)
header=(ROOT/'upstream/hw/xfree86/vgahw/vgaHW.h').read_text()
const='/* Generated upstream VGA service flags and register counts. */\n'
for line in header.splitlines():
    if re.match(r'#define VGA_(?:SR_|NUM_)',line):const+=line+'\n'
outputs={'vga_mode.inc':mode,'vga_constants.h':const}
for name,value in outputs.items():
    p=ROOT/'ciuki'/name
    if '--check' in sys.argv:
        if p.read_text()!=value:raise ValueError('stale '+name)
    else:p.write_text(value)
if '--check' in sys.argv:
    for line in (ROOT/'SHA256SUMS').read_text().splitlines():
        digest,path=line.split('  ',1)
        if hashlib.sha256((ROOT/path).read_bytes()).hexdigest()!=digest:raise ValueError(path)
print('Shared X server headers/VGA compilation view PASS')
