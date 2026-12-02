"""SiS 315/330 3D grammar evidence from SiS's own Windows OpenGL ICD (fx-sis315 round 3).

Runs sisgl.dll (A0400, 6.14.10.3652) from the owner's driver pack inside the CiukiOS capture harness
(tests/host/sis315_vendor/: CiukiOS-written i386 loader, Windows import stand-ins, a DirectDraw object
model and a stand-in for the display driver's private escape), regenerates the command-stream
captures into the ignored build/sis315-vendor/run, pins the facts that
docs/design/sis315-3d-commands.md cites for rounds 3 and 4, then runs the host test binary's diagnostic over
every capture: the CiukiOS verifier's coverage of the vendor streams and model renderings of the vendor
and CiukiOS streams for the same state (printed, not gates; the gates are tests/host/test_sis315.py).

The driver pack is owner-supplied (third_party/, ignored by git, never committed or redistributed);
the test skips when it is absent or when no i386 toolchain is installed. Legal basis: Directive
2009/24/EC art. 6, Italian L. 633/1941 art. 64-quater (docs/design/gpu-historical-ports.md, Round 18).
Bounded: one harness run at a time, 120 s each, the harness caps its log at 4 MiB, captures are
files (never accumulated in memory beyond one file), and the diagnostic prints at most 120 lines."""
from pathlib import Path
import hashlib
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / 'tests/host/sis315_vendor'
OUT = ROOT / 'build/sis315-vendor'
RUN = OUT / 'run'
PACK_NAME = 'Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)'
ICD = ('Driver/D/A0400/sisgl.dll', '2480ce94628389c6a484e81dd025b5f87326e5e07ef6eb7ac0a21be55b32fe15')
CHIPS = {'7': 0x400, '16': 0x800}       # SIS_CHIPVER -> ICD class (spec Section 2)
SCENES = ['tri', 'clip', 'cull', 'envc', 'filters', 'fog2', 'formats', 'mip', 'mtenv', 'multitex', 'mv',
          'narrow', 'texenv', 'wrap',
          # round 9: the lighting scenes shared with the Mesa test (tests/host/sis315_vendor/lit_scenes.inc)
          # and, vendor only, the largest packets (sisload_lit.inc)
          'zlit', 'zlit2', 'zlitv', 'zlitcm', 'zbig', 'zbig2',
          # round 10: the shared scenes of tests/host/sis315_vendor/lit_calls.inc and, vendor only,
          # zlitcap (sisload_lit.inc)
          'zlitva', 'zlitcm2', 'zlitcap',
          # round 11: the packet-boundary scenes of tests/host/sis315_vendor/pkt_calls.inc and, vendor
          # only, zpkb and zpkx (sisload_lit.inc)
          'zpkt', 'zpku', 'zpkc', 'zpka', 'zpkv', 'zpkb', 'zpkx',
          # round 12: the packet-capacity scene of tests/host/sis315_vendor/cap_calls.inc, the
          # GL_SGIS_multitexture scene of ext_calls.inc, the copy-texture/pixel/colour-matrix probes of
          # px_calls.inc and, vendor only, zext (the extension string, sisload_lit.inc)
          'zcap', 'zsgis', 'zpkm', 'zext',
          # round 13: the clear-block and unlit-slot scene of cap_calls.inc
          'zclb']
LIT_SCENES = ('zlit', 'zlit2', 'zlitv', 'zlitcm', 'zlitva', 'zlitcm2', 'zpkt', 'zpku', 'zpkc', 'zpka', 'zpkv', 'zcap',
              'zsgis', 'zpkm', 'zclb')
# Round 9, spec 5.1: the zlitcm probes after which sisgl.dll runs its lighting validation (it takes
# the new glColorMaterial mode); the others leave its words as they were.
LIT_TRIGGERS = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 18, 19, 21, 22, 23, 28, 30, 31, 34, 35}
# Round 10, spec 5.1: the zlitcm2 probes (lit_calls.inc cm2_probe) after which sisgl.dll validates.
# Capabilities 4-26 and 169-197 (stencil, dither, smoothing, stipples, clip planes, texture
# generation, evaluator maps, logic ops, colour sum, vertex programs); 27-30 the integer and model
# glLight* forms; 40, 164, 165 glHint of the perspective, mipmap and compression hints; 41, 45 the
# stipples; 55-60 glTexGen*; 67, 68 glRenderMode; 70, 71 glDrawBuffer, glReadBuffer; 74-77 glClear*
# and glStencilMask; 79 glIndexMask; 83-101 glPopAttrib and glPopClientAttrib; 106-108 glLogicOp and
# the stencil calls; 121 glBitmap; 157 glClipPlane; 167, 168 a list executing glShadeModel. Probe 9,
# glEnable/glDisable(GL_LINE_STIPPLE), only on class 0x400 [D:0x69103A57, 0x6910421B].
LIT_TRIGGERS2 = ({4, 5, 6, 7, 8, 10, 14, 15, 16, 17, 18, 19, 20, 23, 24, 25, 26, 27, 28, 29, 30, 40, 41, 45} |
                 set(range(55, 61)) | {67, 68, 70, 71, 74, 75, 76, 77, 79} | set(range(83, 102)) |
                 {106, 107, 108, 121, 157, 164, 165, 167, 168} | set(range(169, 191)) | {195})
LIT_TRIGGERS2_325 = LIT_TRIGGERS2 | {9}
# The same-value probes (cm2_same) that validate: all but glDisable of a disabled light (10, 46),
# clip plane (20) or line stipple (44), and an unchanged glViewport (16).
LIT_SAME2 = set(range(50)) - {10, 16, 20, 44, 46}
# Round 11, spec 4 "Packet boundaries": the marks of zpkt (l_) and zpku (u_) in which sisgl.dll sent more
# than one vertex packet, on class 0x400, per probe family of pkt_calls.inc: s pk_struct, c cm_probe,
# p cm2_probe, q cm2_same, r pk_same. The lit c1-c4, c32, c34 (and q8 unlit) restore other values or
# change the state, every other mark keeps the words in force: those are the calls that close the packet.
PK_CLOSE_400 = {'s': {1, 2, 10, 11, 19, 30}, 'c': {14, 15, 16, 17, 28, 29, 32},
                'p': {3, 11, 12, 13, 15, 25, 31, 32, 45, 66, 80, 81, 82, 86, 92, 94, 100, 118, 122, 124, 125, 126,
                      127, 128, 129, 131, 132, 133, 156, 158, 159},
                'q': {11, 26}, 'r': {2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 20, 23, 24, 25, 26, 27, 33, 35}}
PK_CLOSE_400_LIT = {'c': {1, 2, 3, 4, 34}}
PK_CLOSE_400_UNLIT = {'q': {8}}
# Class 0x800 closes it also at every lighting validation (LIT_TRIGGERS, LIT_TRIGGERS2, LIT_SAME2), at
# glEnable/glDisable(GL_LINE_STIPPLE) (p9), the point parameters (p153, p154, r28, r29), the point-smooth
# hint (p160, r30) and GL_VERTEX_PROGRAM_POINT_SIZE_ARB (p196, r31); r21 and r22 are validations.
PK_CLOSE_330 = {'p': {9, 153, 154, 160, 196}, 'r': {21, 22, 28, 29, 30, 31}}
# zpkc: 0x9A10 (the diffuse red of the colour-material words) of each packet of mark k: c0 the colour of the
# first glBegin, c1 the glColor after it; a packet split keeps c0, a batch end (glFlush, glFinish, the
# CPU pixel paths, glAccum, glMaterial, glPopAttrib with the lighting group, glEnable(GL_COLOR_MATERIAL))
# makes the next packet take c1 (k16: c2, the glColor after the batch end).
PK_C0, PK_C1, PK_C2 = 0x417F0000, 0x436F1000, 0x42FF0000
PK_COLOUR_400 = {0: [PK_C0], 1: [PK_C0], 2: [PK_C0], 3: [PK_C0], 4: [PK_C0, PK_C0], 5: [PK_C0, PK_C0],
                 6: [PK_C0, PK_C1], 7: [PK_C0, PK_C1], 8: [PK_C0], 9: [PK_C0, PK_C0], 10: [PK_C0, PK_C0],
                 11: [PK_C0], 12: [PK_C0], 13: [PK_C0], 14: [PK_C0, PK_C0], 15: [PK_C0, PK_C1], 16: [PK_C0, PK_C2],
                 17: [PK_C0], 18: [PK_C0, PK_C1], 19: [PK_C0, PK_C1], 20: [PK_C0, PK_C1], 21: [PK_C0], 22: [PK_C0],
                 23: [PK_C0, PK_C1], 24: [PK_C0, PK_C0], 25: [PK_C0, PK_C0], 26: [PK_C0], 27: [PK_C0, PK_C1],
                 28: [PK_C0, PK_C1], 29: [PK_C0, PK_C1], 30: [PK_C0, PK_C1], 31: [PK_C0], 32: [PK_C0],
                 33: [PK_C0, PK_C1], 34: [PK_C0, PK_C0], 35: [PK_C0, PK_C1], 36: [PK_C0, PK_C0], 37: [PK_C0, PK_C0],
                 38: [PK_C0]}
# Class 0x800 splits at the validations k8 (glShadeModel), k21, k22 (glLight), k31 (glBitmap), k38 (the
# glPopAttrib of the accumulation group restores glClearAccum), keeping c0.
PK_COLOUR_330 = {**PK_COLOUR_400, **{k: [PK_C0, PK_C0] for k in (8, 21, 22, 31, 38)}}
# Round 12: marks whose vendor words differ from run to run of the same capture (a fan or polygon drawn
# from vertex arrays in the four-word layout: sisgl.dll's extra triangles come from memory it did not
# write, item R12-3); recorded deviations whose digests are not compared.
LIT_UNSTABLE = {('zcap', 'c0_a6'), ('zcap', 'c0_a9')}
PF_SCENES = [('depthclr', '2'), ('depthclr', '6'), ('depthclr', '10'), ('stencil', '6'),
             ('zslayout', '6'), ('zslayout', '10'), ('zstrigger', '6'),
             # round 5: tests/host/sis315_vendor/zs_orders.inc
             ('zso_ds', '6'), ('zso_sd', '6'), ('zso_mask', '6'), ('zso_nodraw', '6'), ('zso_clr', '6'),
             ('zso_clr0', '6'), ('zso_clrmask', '6'), ('zso_trig', '6'), ('zsel', '6'), ('zstop', '6'),
             # round 6: zs_orders.inc (zpop, zpx*) and the vendor-only zgpa/zpxdepth (sisload_scene.inc)
             ('zpop', '6'), ('zpx', '6'), ('zpx_draw', '6'), ('zpx_copy', '6'), ('zpx_bitmap', '6'), ('zgpa', '6'),
             ('zpxdepth', '6'),
             # round 7: zs_orders.inc (the read, raster-position and control scenes), and the vendor-only
             # zbm (the hardware glBitmap) and zclip (the 3D clear's clip words)
             ('zpx_none', '6'), ('zpx_read', '6'), ('zpx_readz', '6'), ('zpx_readc', '6'), ('zpx_rpos', '6'),
             ('zpx_wpos', '6'), ('zpx_rpos_sel', '6'), ('zbm', '6'), ('zclip', '6'),
             # round 8: zs_orders.inc (the raster position in GL_FEEDBACK and its control) and the
             # vendor-only zvc (the vertex colour packer)
             ('zpx_rpos_fb', '6'), ('zpx_fb_none', '6'), ('zvc', '6')]
PITCH_ALIGN = ('4', '8')     # round 4: DirectDraw pitch alignments the harness hands the ICD
ZREAD = [('2', '16'), ('6', '32'), ('10', '32')]
TAG_MARK, TAG_CMDS = 0x4D41524B, 0x434D4453


def pack_dir():
    env = os.environ.get('SIS315_DRIVER_PACK')
    candidates = [Path(env)] if env else []
    candidates.append(ROOT / 'third_party' / PACK_NAME)
    try:
        common = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', '--git-common-dir'], text=True).strip()
        candidates.append((ROOT / common).resolve().parent / 'third_party' / PACK_NAME)
    except (OSError, subprocess.CalledProcessError):
        pass
    for c in candidates:
        if (c / ICD[0]).is_file():
            return c
    return None


def records(path):
    data = path.read_bytes()
    i = 0
    while i + 8 <= len(data):
        tag, n = struct.unpack_from('<II', data, i)
        i += 8
        yield tag, list(struct.unpack_from('<%dI' % n, data, i))
        i += 4 * n


def marks(path):
    """mark name -> list of (register, value) writes of its 3D register records (type 0 records)."""
    out, current = {}, None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = []
        elif tag == TAG_CMDS and current is not None:
            i = 0
            while i + 1 < len(words):
                h = words[i]
                if h == 0x168F0000:
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    out[current].append((h & 0xFFFF, words[i + 1]))
                    i += 2
                elif h >> 30 == 2:
                    out[current].append(('packet', words[i + 1] & 0xFFFFF))
                    i += 2 + (words[i + 1] & 0xFFFFF)
                else:
                    i += 1
    return out


def packets3d(path):
    """Round 11: mark -> the 0x9A10 word in force at each 3D vertex packet of the mark (registers carried
    across marks in capture order; 2D fills are not vertex packets)."""
    out, current, regs = {}, None, {}
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = []
        elif tag == TAG_CMDS and current is not None:
            i = 0
            while i + 1 < len(words):
                h = words[i]
                if (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    regs[h & 0xFFFF] = words[i + 1]
                    i += 2
                elif h >> 30 == 2 and h != 0x168F0000:
                    if (h & 0xFFFF0000) == 0xB68A0000:
                        out[current].append(regs.get(0x9A10))
                    i += 2 + (words[i + 1] & 0xFFFFF)
                else:
                    i += 1
    return out


def capacity_blocks(path):
    """Round 12: mark -> [(words before the packet in its submission, packet words)] for each
    submission that holds one 3D vertex packet (the long draws of zcap)."""
    out, current = {}, None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = []
        elif tag == TAG_CMDS and current is not None:
            i, found = 0, []
            while i + 1 < len(words):
                h = words[i]
                if h == 0x168F0000:
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    i += 2
                elif h >> 30 == 2:
                    n = words[i + 1] & 0xFFFFF
                    if (h & 0xFFFF0000) == 0xB68A0000:
                        found.append((i, n))
                    i += 2 + n
                else:
                    i += 1
            if len(found) == 1:
                out[current].append(found[0])
    return out


def submission_records(path):
    """Round 13: mark -> list of submissions, each a list of records: ('W', register, value), ('F',
    length) for a 2D fill, ('P', length) for a 3D vertex packet (NIL padding left out)."""
    out, current = {}, None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = []
        elif tag == TAG_CMDS and current is not None:
            recs, i = [], 0
            while i < len(words):
                h = words[i]
                if h == 0x168F0000 or i + 1 >= len(words):
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    recs.append(('W', h & 0xFFFF, words[i + 1]))
                    i += 2
                elif h >> 30 == 2:
                    n = words[i + 1] & 0xFFFFF
                    recs.append(('F' if (h & 0xFFFF0000) == 0x968A0000 else 'P', n))
                    i += 2 + n
                else:
                    i += 1
            out[current].append(recs)
    return out


def clb_slot_digests(path):
    """Round 13: mark -> (digest, registers, fill end) of tests/host/sis315_vendor/cap_calls.inc clb_slots: the
    FNV-1a (as lit_digest) of the light-slot writes (0x9B00-0x9FFC, register then value) of the mark's first
    block (the writes before its first fill or packet), their count, and the first 0x8B04 written after the
    first fill of the mark's first submission (0 without one)."""
    out = {}
    for mark, subs in submission_records(path).items():
        recs = subs[0] if subs else []
        h, n, end, k = 0x811C9DC5, 0, 0, 0
        while k < len(recs) and recs[k][0] == 'W':
            if 0x9B00 <= recs[k][1] < 0xA000:
                for w in recs[k][1:]:
                    for b in struct.pack('<I', w):
                        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
                n += 1
            k += 1
        f = next((i for i, r in enumerate(recs) if r[0] == 'F'), None)
        if f is not None:
            end = next((r[2] for r in recs[f + 1:] if r[0] == 'W' and r[1] == 0x8B04), 0)
        out[mark] = (h, n, end)
    return out


def zs_summary(path):
    """Round 5: mark -> (packets, state, clear, bit11), parsed exactly as sis315_mesa_test.c parses
    the CiukiOS streams (tests/host/sis315_vendor/zs_orders.inc): packets counts the 2D and 3D
    packets; state is the last 0x8B0C written before the mark's first 3D packet or 3D clear block
    (0x8B00 = 0x00500000), ZS_NONE without either; clear is the 0x8B0C the first 3D clear block
    writes itself, ZS_NONE when it writes none, ZS_NOCLEAR without a 3D clear; bit11 is 0x8B04 bit 11
    in that block."""
    out, current = {}, None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = {'packets': 0, 'state': 'ZS_NONE', 'clear': 'ZS_NOCLEAR', 'bit11': 0, 'last': None,
                            'inclear': False, 'stated': False}
        elif tag == TAG_CMDS and current is not None:
            m, i = out[current], 0
            while i < len(words):
                h = words[i]
                if h == 0x168F0000 or i + 1 >= len(words):
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    reg, val = h & 0xFFFF, words[i + 1]
                    if reg == 0x8B0C:
                        if m['inclear'] and m['clear'] == 'ZS_NONE':
                            m['clear'] = '0x%08xu' % val
                        elif not m['inclear']:
                            m['last'] = val
                    elif reg == 0x8B00 and val == 0x00500000 and m['clear'] == 'ZS_NOCLEAR':
                        if not m['stated'] and m['last'] is not None:
                            m['state'], m['stated'] = '0x%08xu' % m['last'], True
                        m['inclear'], m['clear'] = True, 'ZS_NONE'
                    elif reg == 0x8B04 and m['inclear']:
                        m['bit11'] = val >> 11 & 1
                    i += 2
                elif h >> 30 == 2:
                    m['packets'] += 1
                    if (h & 0xFFFF0000) == 0xB68A0000 and not m['stated'] and m['last'] is not None:
                        m['state'], m['stated'] = '0x%08xu' % m['last'], True
                    m['inclear'] = False
                    i += 2 + (words[i + 1] & 0xFFFFF)
                else:
                    i += 1
    return {k: (v['packets'], v['state'], v['clear'], v['bit11']) for k, v in out.items()}


def zs_table():
    """The expectation rows of tests/host/sis315_vendor/zs_orders.inc."""
    text = (HARNESS / 'zs_orders.inc').read_text()
    rows = re.findall(r'\{"(\w+)", "(\w+)", (\d+), (\w+), (\w+), (\d), (\w+)\}', text)
    return [(sc, mk, (int(p), st, cl, int(b)), fl) for sc, mk, p, st, cl, b, fl in rows]


def pix_table():
    """Round 6: the stored-value rows of tests/host/sis315_vendor/zs_orders.inc (zs_pix_expect)."""
    text = (HARNESS / 'zs_orders.inc').read_text()
    return [(sc, tag, int(i), int(v, 16)) for sc, tag, i, v in
            re.findall(r'\{"(\w+)", "(\w+)", (\d), 0x([0-9a-f]{8})u\}', text)]


def pix_log(path):
    """(scene, tag, i) -> value of the harness's ZSPIX lines."""
    out = {}
    for line in path.read_text(errors='replace').splitlines():
        if line.startswith('ZSPIX '):
            _, sc, tag, i, v = line.split()
            out[(sc, tag, int(i))] = int(v, 16)
    return out


def bitmap_draws(path):
    """Round 7: mark -> list of the bitmap quads in it (3D packets of six seven-word vertices on the
    quad primitive; bm_tri_batch's triangle after a bitmap is sent under the stale seven-word size and
    is not one). Each is a
    dict: 'regs', the 3D registers in force at the packet; 'block', the writes since the previous
    packet; 'verts', the vertices (seven words each); 'after', the writes after it up to the next
    packet or mark."""
    out, current, regs, since, pending = {}, None, {}, [], None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current], since, pending = [], [], None
        elif tag == TAG_CMDS and current is not None:
            i = 0
            while i < len(words):
                h = words[i]
                if h == 0x168F0000 or i + 1 >= len(words):
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    regs[h & 0xFFFF] = words[i + 1]
                    since.append((h & 0xFFFF, words[i + 1]))
                    if pending is not None:
                        pending['after'].append((h & 0xFFFF, words[i + 1]))
                    i += 2
                elif h >> 30 == 2:
                    n = words[i + 1] & 0xFFFFF
                    pending = None
                    if ((h & 0xFFFF0000) == 0xB68A0000 and regs.get(0x8AE0) == 0x00700000 and n % 42 == 0 and
                            regs.get(0x8AE8) in (0x300000A8, 0x30000428)):
                        data = words[i + 2:i + 2 + n]
                        pending = {'regs': dict(regs), 'block': since, 'after': [],
                                   'verts': [data[k:k + 7] for k in range(0, n, 7)]}
                        out[current].append(pending)
                    since = []
                    i += 2 + n
                else:
                    i += 1
    return out


def f32word(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def pow2(n):
    p = 1
    while p < n:
        p <<= 1
    return p


def last(writes, reg):
    values = [v for r, v in writes if r == reg]
    return values[-1] if values else None


def f32(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def vertex_channel(v, add):
    """Round 8, spec 7.4: one channel of sisgl.dll's vertex colour packer (0x6901B39C): v + add
    rounded to single precision, compared as an unsigned word."""
    t = v + struct.unpack('<f', struct.pack('<I', add))[0]
    u = 0x7FC00000 if t != t else struct.unpack('<I', struct.pack('<f', max(-3.4e38, min(3.4e38, t))))[0]
    if u >= 0x40000000:
        return 255
    if u <= 0x3F800000:
        return 0
    return (u >> 15) & 255


def vertex_colour(r, g, b, a):
    return (vertex_channel(a, 0x3F7FFFEF) << 24 | vertex_channel(r, 0x3F800000) << 16 |
            vertex_channel(g, 0x3F800000) << 8 | vertex_channel(b, 0x3F800000))


def single(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def vertex_colours(path):
    """mark -> the colour word of every vertex of its 3D packets (the component tagged 6 in the
    0x8AB0 layout, Section 6.3); a vertex without one is recorded as None."""
    out, current, size, layout = {}, None, 4, 0x6210
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = []
        elif tag == TAG_CMDS and current is not None:
            i = 0
            while i < len(words):
                h = words[i]
                if h == 0x168F0000 or i + 1 >= len(words):
                    i += 1
                elif h >> 30 == 0:
                    if (h & 0x1FF00000) == 0x16800000 and h & 0xFFFF == 0x8AE0:
                        size = words[i + 1] >> 20 & 0x3F
                    elif (h & 0x1FF00000) == 0x16800000 and h & 0xFFFF == 0x8AB0:
                        layout = words[i + 1]
                    i += 2
                elif h >> 30 == 1:
                    i += 2 + (words[i + 1] & 0xFFFFF)
                elif h >> 30 == 2:
                    n = words[i + 1] & 0xFFFFF
                    if (h & 0xFFFF0000) == 0xB68A0000:
                        tags = [layout >> 4 * k & 15 for k in range(size)]
                        at = tags.index(6) if 6 in tags else None
                        out[current] += [None if at is None else words[i + 2 + k + at] for k in range(0, n, size)]
                    i += 2 + n
                else:
                    i += 1
    return out


LIT_SET = ([0x8AAC, 0x8AB0, 0x8AB4, 0x8ADC, 0x8AE0, 0x8B00, 0x8B04, 0x9400] + list(range(0x9610, 0x9634, 4)) +
           [0x9A00, 0x9A04] + list(range(0x9A10, 0x9A54, 4)) + [0x9AA4, 0x9AA8, 0x9AAC])
LIT_MASK = {0x8B00: ~0x200 & 0xFFFFFFFF, 0x9A00: ~0x000E0000 & 0xFFFFFFFF}


def lit_digest(path, cls, detail=None):
    """Round 9, spec 5.1: mark -> the digest of tests/host/sis315_vendor/lit_scenes.inc (the comment
    above lit_expect), computed exactly as sis315_mesa_test.c computes it over CiukiOS's streams: per
    3D vertex packet of the mark, the lighting and layout registers in force, then the packet. With
    detail (a dict), detail[mark] receives the fed (register, value) pairs and packets, for a report."""
    out, current, regs = {}, None, {}

    def feed(h, words):
        for w in words:
            for b in struct.pack('<I', w & 0xFFFFFFFF):
                h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
        return h
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = 0x811C9DC5
            if detail is not None:
                detail[current] = []
        elif tag == TAG_CMDS and current is not None:
            i = 0
            while i < len(words):
                h = words[i]
                if h == 0x168F0000 or i + 1 >= len(words):
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    regs[h & 0xFFFF] = words[i + 1]
                    i += 2
                elif h >> 30 == 2:
                    n = words[i + 1] & 0xFFFFF
                    if (h & 0xFFFF0000) == 0xB68A0000:
                        sel = list(LIT_SET)
                        if regs.get(0x9400, 0) & 9 == 9:
                            sel += list(range(0x9A60, 0x9AA4, 4))
                        if regs.get(0x8ADC) == 1:
                            stride, count = (0x80, 32) if cls == 0x400 else (0x60, 24)
                            for slot in range(8):
                                if regs.get(0x9A00, 0) >> slot & 1:
                                    sel += [0x9B00 + stride * slot + 4 * k for k in range(count)]
                        fed = [(r, regs[r] & LIT_MASK.get(r, 0xFFFFFFFF)) for r in sorted(sel) if r in regs]
                        h2 = out[current]
                        for r, v in fed:
                            h2 = feed(h2, [r, v])
                        h2 = feed(h2, [n] + words[i + 2:i + 2 + n])
                        out[current] = h2
                        if detail is not None:
                            detail[current].append((fed, words[i + 2:i + 2 + n]))
                    i += 2 + n
                else:
                    i += 1
    return out


@unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 vendor harness: lead reruns outside sandbox")
class SiS315Vendor(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        pack = pack_dir()
        if pack is None:
            raise unittest.SkipTest('owner driver pack not present')
        if shutil.which('gcc') is None:
            raise unittest.SkipTest('no gcc for the i386 harness')
        icd = pack / ICD[0]
        if hashlib.sha256(icd.read_bytes()).hexdigest() != ICD[1]:
            raise AssertionError('sisgl.dll differs from the pinned A0400 build')
        OUT.mkdir(parents=True, exist_ok=True)
        if RUN.is_dir():
            shutil.rmtree(RUN)     # stale captures of an earlier harness never mix with these
        RUN.mkdir()
        shutil.copyfile(icd, OUT / 'sisgl.dll')
        build = subprocess.run(['nice', '-n', '19', 'gcc', '-m32', '-O1', '-g', '-mstackrealign', '-o', str(OUT / 'sisload'),
                                str(HARNESS / 'sisload.c'), str(HARNESS / 'sisload_asm.S'), '-lm'],
                               capture_output=True, text=True, timeout=600)
        if build.returncode:
            raise unittest.SkipTest('i386 harness does not build here: ' + build.stderr[-400:])
        cls.failures = []
        for chip in CHIPS:
            for scene in SCENES:
                cls.run_scene(scene, chip, scene + '.' + chip, {})
            for scene, pf in PF_SCENES:
                cls.run_scene(scene, chip, f'{scene}.{chip}.pf{pf}', {'SIS_PF': pf})
        for pf, zbpp in ZREAD:
            cls.run_scene('zread', '7', f'zread.7.pf{pf}', {'SIS_PF': pf, 'SIS_ZBPP': zbpp})
        for align in PITCH_ALIGN:
            cls.run_scene('narrow', '7', f'narrow.7.al{align}', {'SIS_PITCHALIGN': align})

    @classmethod
    def run_scene(cls, scene, chip, name, extra):
        env = dict(os.environ, SIS_CHIPVER=chip, SIS_LOG=str(RUN / ('log.' + name)), SIS_CAP=str(RUN / ('cap.' + name)),
                   **extra)
        if scene in ('formats', 'narrow'):
            (RUN / 'tex').mkdir(exist_ok=True)
            env['SIS_TEXDIR'] = str(RUN / 'tex')
        if scene == 'zcap':
            env['SIS_CAPMAX'] = '32'    # round 12: about 18 MiB of long primitives, bounded at 32 MiB
        if scene == 'zclb':
            env['SIS_CAPMAX'] = '8'     # round 13: about 3 MiB, bounded at 8 MiB
        if scene == 'zbm':
            # round 7: the bitmap cache's first 64 KiB after each mark, one directory per run
            (RUN / ('tex.' + name)).mkdir(exist_ok=True)
            env['SIS_TEXDIR'] = str(RUN / ('tex.' + name))
        with open(RUN / ('err.' + name), 'wb') as err:
            try:
                r = subprocess.run(['nice', '-n', '19', str(OUT / 'sisload'), str(OUT / 'sisgl.dll'), scene], cwd=RUN,
                                   env=env, stdout=err, stderr=subprocess.STDOUT, timeout=120)
                if r.returncode:
                    cls.failures.append((name, r.returncode))
            except subprocess.TimeoutExpired:
                cls.failures.append((name, 'timeout'))

    def capture(self, name):
        path = RUN / ('cap.' + name)
        self.assertTrue(path.is_file() and path.stat().st_size > 0, name)
        return marks(path)

    def test_harness_runs(self):
        self.assertEqual(self.failures, [])

    def test_formats(self):
        """Spec 6.4: the chip format the ICD chooses per GL internal format; the class's stage word."""
        expect = {'x_rgba4': 0x63, 'x_rgb5': 0x60, 'x_r3g3b2': 0x60, 'x_rgb_565': 0x60, 'x_rgb8': 0x74, 'x_l8': 0x74,
                  'x_3': 0x74, 'x_1': 0x74, 'x_l4': 0x74, 'x_rgba8': 0x73, 'x_rgb5a1': 0x73, 'x_a8': 0x73, 'x_i8': 0x73,
                  'x_l8a8': 0x73, 'x_bgra': 0x73, 'x_rgba_4444': 0x73, 'x_rgba_5551': 0x73, 'x_rgba2': 0x73}
        for chip, cls in CHIPS.items():
            m = self.capture('formats.' + chip)
            for name, fmt in expect.items():
                word = last(m[name], 0x8BA0)
                self.assertEqual((word >> 24, word & 0xFFFF), (fmt, 4 if cls == 0x400 else 1), (chip, name))
                self.assertEqual(last(m[name], 0x8BB4), 0xFFFFFFFF, (chip, name))   # first draw after upload

    def test_wrap_and_invalidate(self):
        """Spec 6.4: wrap fields; GL_CLAMP is sent as clamp to edge; 0x8BB4 only on the first draw."""
        codes = {'rep': (0x01, 0x02), 'clamp': (0x10, 0x20), 'edge': (0x10, 0x20), 'mirror': (0x04, 0x08),
                 'border': (0x44, 0x88)}
        for chip in CHIPS:
            m = self.capture('wrap.' + chip)
            for s, (cs, _) in codes.items():
                for t, (_, ct) in codes.items():
                    self.assertEqual(last(m[f'w_{s}_{t}'], 0x8BA0) >> 16 & 0xFF, cs | ct, (chip, s, t))
            e = self.capture('envc.' + chip)
            self.assertEqual(last(e['c_zero'], 0x8BB4), 0xFFFFFFFF)
            self.assertEqual(last(e['c_red'], 0x8BB4), 0)

    def test_fog(self):
        """Spec 6.6: 0x9A00 mode, linear end and 1/(end - start), -density (squared) * log2(e), 0x8B3C."""
        log2e = 1 / math.log(2)
        for chip in CHIPS:
            m = self.capture('fog2.' + chip)
            self.assertEqual(last(m['f_linear'], 0x9A00), 0x000E4000)
            self.assertEqual(last(m['f_linear'], 0x9A54), f32(6.0))
            self.assertEqual(last(m['f_linear'], 0x9A58), f32(0.25))
            self.assertEqual(last(m['f_exp'], 0x9A00), 0x00064000)
            self.assertEqual(last(m['f_exp'], 0x9A5C), f32(-0.25 * log2e))
            self.assertEqual(last(m['f_exp2'], 0x9A00), 0x000A4000)
            self.assertEqual(last(m['f_exp2'], 0x9A5C), f32(-0.0625 * log2e))
            self.assertEqual(last(m['f_linear'], 0x8B00) & 0x8, 0x8)
            self.assertEqual(last(m['f_linear'], 0x8B3C) >> 24, 0x04)

    def test_cull(self):
        """Spec 4 / 6.1: enable bit 11, 0x9404 bit 3 cleared, 0x8AE8 bit 31 selects the culled
        orientation; GL_FRONT_AND_BACK sends no vertex packet."""
        for chip in CHIPS:
            m = self.capture('cull.' + chip)
            for name, bit in (('c_back', 0), ('c_front', 1), ('c_cw_back', 1), ('c_cw_front', 0)):
                self.assertEqual(last(m[name], 0x8AE8) >> 31, bit, (chip, name))
                self.assertTrue(last(m[name], 0x8B00) & 0x800)
                self.assertEqual(last(m[name], 0x9404) & 0x8, 0)
            self.assertFalse(any(r == 'packet' for r, _ in m['c_both']))
            self.assertEqual(last(m['c_off'], 0x8B00) & 0x800, 0)

    def test_stencil_and_depth_layouts(self):
        """Spec 6.2 / 7.2: stencil words, the 3D clear, 32-bit depth modes, the Z32 read-back."""
        for chip, cls in CHIPS.items():
            m = self.capture(f'stencil.{chip}.pf6')
            self.assertEqual(last(m['s_refmask'], 0x8B50), 0x02005A3C)
            self.assertEqual(last(m['s_op_idi'], 0x8B54), 0xFF345000)
            self.assertEqual(last(m['s_op_wrap'], 0x8B54), 0xFF670000)
            self.assertEqual(last(m['s_wmask'], 0x8B54) >> 24, 0x0F)
            self.assertEqual(last(m['s_clear_zs'], 0x8B50), 0x0700A5FF)
            self.assertEqual(last(m['s_clear_zs'], 0x8B54), 0x00222000)
            self.assertIn((0x8ADC, 0x48), m['s_clear_zs'])
            self.assertEqual(last(m['s_clear_mask'], 0x8B0C), 0x0F000000)
            self.assertEqual(last(m['s_refmask'], 0x8B08) >> 20, 0xF0B if cls == 0x400 else 0xF1F)
            z = self.capture(f'depthclr.{chip}.pf10')
            self.assertEqual(last(z['d_clear1'], 0x8B08) >> 20, 0xF08 if cls == 0x400 else 0xF18)
        log = (RUN / 'log.zread.7.pf10').read_text(errors='replace')
        for word, value in ((0x02000000, 0x3F800000), (0x01F80000, 0x3F000000), (0x01F00000, 0x3E800000),
                            (0x01FC0000, 0x3F400000)):
            self.assertIn('ZREAD word=%08x depth=' % word, log)
            line = next(line for line in log.splitlines() if line.startswith('ZREAD word=%08x' % word))
            self.assertIn('(%08x)' % value, line)
            # The CiukiOS decode (sis315_depth32_decode): ((word & 0x03FFFFFF) + 0x01F80000) << 4.
            self.assertEqual(((word & 0x03FFFFFF) + 0x01F80000) << 4 & 0xFFFFFFFF, value)

    def test_depth_layout_switch(self):
        """Round 4, spec 6.2: the 24/8 surface stays in the 32-bit layout until the context's first
        stencil use (glEnable(GL_STENCIL_TEST) or glClearStencil(non-zero)); then the ICD shifts every
        depth word right by two (sisgl.dll 0x69077BB4) and keeps the stencil layout. A stencil clear to
        0 before the switch emits nothing; formats without stencil never switch."""
        for chip, cls in CHIPS.items():
            z32, zs = (0xF08, 0xF0B) if cls == 0x400 else (0xF18, 0xF1F)
            m = self.capture(f'zslayout.{chip}.pf6')
            for name in ('l_depth', 'l_zclear0'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, z32, (chip, name))
            self.assertNotIn((0x8B00, 0x00500000), m['l_zclear0'])     # the 2D fill, not the 3D clear
            for name in ('l_sten_on', 'l_sten_off', 'l_zclear1', 'l_after_z1', 'l_sclear', 'l_after_s',
                         'l_zclear2', 'l_after_z2', 'l_nodepth', 'l_sten_on2'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, zs, (chip, name))
            self.assertIn((0x8B00, 0x00500000), m['l_zclear1'])         # the 3D clear after the switch
            self.assertEqual(last(m['l_zclear1'], 0x8B0C), 0x00FFFFFF)
            words = {}
            for line in (RUN / f'log.zslayout.{chip}.pf6').read_text(errors='replace').splitlines():
                if line.startswith('ZSWORD '):
                    _, when, i, a, b = line.split()
                    words[(when, int(i))] = (int(a, 16), int(b, 16))
            for i in range(4):
                before, switched, again = words[('before', i)], words[('switched', i)], words[('again', i)]
                self.assertEqual(switched, (before[0] >> 2, before[1] >> 2), (chip, i))
                self.assertEqual(again, switched, (chip, i))                 # once only
            n = self.capture(f'zslayout.{chip}.pf10')
            self.assertTrue(all(last(w, 0x8B08) is None or last(w, 0x8B08) >> 20 == z32 for w in n.values()))
            t = self.capture(f'zstrigger.{chip}.pf6')
            self.assertFalse(any(r == 'packet' for r, _ in t['t_cs0']))
            self.assertEqual(last(t['t_tri0'], 0x8B08) >> 20, z32)
            self.assertEqual(last(t['t_cs5'], 0x8B08) >> 20, zs)

    def test_zs_call_orders(self):
        """Round 5, spec 6.2/7.2: the 0x8B0C word sisgl.dll sends depends on the GL call order (its
        per-context shadow, 0x69017DC3/0x690778D0/0x69070E74). Every row of zs_orders.inc's table,
        which sis315_mesa_test.c also checks against the CiukiOS renderer, against both classes."""
        rows = zs_table()
        self.assertEqual(len(rows), 116)   # round 7: + the read, raster-position and control scenes; round 8: + feedback
        for chip in CHIPS:
            for scene in sorted({r[0] for r in rows}):
                got = zs_summary(RUN / f'cap.{scene}.{chip}.pf6')
                for sc, mk, expect, _ in rows:
                    if sc == scene:
                        self.assertEqual(got[mk], expect, (chip, scene, mk))

    def test_stencil_clear_zero_and_select_mode(self):
        """Round 5, spec 6.2: a stencil clear before the switch emits nothing and leaves the words; the
        switch then shifts them right by two, so bits 26-31 (zero after any 32-bit depth write or fill)
        become the stencil, and planted non-zero top bits stay as stencil 0x3F (zstop). Calls made
        in GL_SELECT never switch: later stencil clears emit nothing and the stencil draw goes out in
        the 32-bit layout (zsel)."""
        for chip, cls in CHIPS.items():
            words = {}
            for line in (RUN / f'log.zstop.{chip}.pf6').read_text(errors='replace').splitlines():
                if line.startswith('ZSWORD '):
                    _, when, i, a, b = line.split()
                    words[(when, int(i))] = (int(a, 16), int(b, 16))
            for i in range(4):
                before = words[('before', i)]
                self.assertEqual(words[('cleared', i)], before, (chip, i))
                self.assertEqual(words[('switched', i)], (before[0] >> 2, before[1] >> 2), (chip, i))
                self.assertEqual(words[('switched', i)][0] >> 24, 0)
                self.assertEqual(words[('switched', i)][1] >> 24, 0x3F)
            z32 = 0xF08 if cls == 0x400 else 0xF18
            m = self.capture(f'zsel.{chip}.pf6')
            for name in ('q_depth', 'q_zsclear', 'q_sdraw'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, z32, (chip, name))
            self.assertTrue(last(m['q_sdraw'], 0x8B00) & 0x400000)
            for name in ('q_sclear', 'q_sclear2'):
                self.assertFalse(any(r == 'packet' for r, _ in m[name]), (chip, name))

    def test_select_mode_pop_attrib(self):
        """Round 6, spec 6.2: glPopAttrib restoring a stencil test first enabled in GL_SELECT does
        not switch the layout (pushed with GL_ENABLE_BIT or GL_STENCIL_BUFFER_BIT); the stencil draws
        go out in the 32-bit layout with the stencil-test bit, as zsel/q_sdraw; a non-zero
        glClearStencil in GL_RENDER then switches (zpop)."""
        for chip, cls in CHIPS.items():
            z32, zs = (0xF08, 0xF0B) if cls == 0x400 else (0xF18, 0xF1F)
            m = self.capture(f'zpop.{chip}.pf6')
            for name in ('r_sel', 'r_pop', 'r_pop2'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, z32, (chip, name))
                self.assertTrue(last(m[name], 0x8B00) & 0x400000, (chip, name))
            self.assertFalse(last(m['r_off'], 0x8B00) & 0x400000)
            for name in ('r_sclear', 'r_after'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, zs, (chip, name))

    def test_pixel_operations(self):
        """Round 6, spec 6.2: sisgl.dll's glDrawPixels/glCopyPixels run on the CPU (no command) and
        store stencil in bits 31:24 in both layouts, under the write mask and without the stencil
        test for GL_STENCIL_INDEX, with the stencil operation for colour; glReadPixels returns that
        byte (zpx, the zs_pix_expect rows the Mesa test also checks). They validate the 0x8B0C
        shadow, glBitmap draws with the 3D engine and leaves the derive pending (zpx_draw/copy/
        bitmap rows of test_zs_call_orders). The separate-stencil entry points are not exported
        (zgpa). zpxdepth pins the CPU path's depth writes (the report's decision item): the whole
        word written as a 32-bit unsigned depth (raster z 0 -> 0x80000000, 0.5 -> 0xC0000000) in
        both layouts, then the stencil operation on bits 31:24; nothing written in the 32-bit layout
        with the default unpack alignment of 4."""
        rows = pix_table()
        self.assertEqual(len(rows), 28)
        depth = {'rgba32a4': 0x5C123456, 'rgba32': 0x80000000, 'rgba': 0x80000000, 'rgba_z': 0xC0000000,
                 'rgba_s': 0x8A000000}
        for chip in CHIPS:
            got = pix_log(RUN / f'log.zpx.{chip}.pf6')
            for sc, tag, i, value in rows:
                self.assertEqual(got[(sc, tag, i)], value, (chip, sc, tag, i))
            self.assertFalse(any(r == 'packet' for name in ('v_draw32', 'v_copy32', 'v_rgba', 'v_draw', 'v_copy')
                                 for r, _ in self.capture(f'zpx.{chip}.pf6')[name]))
            got = pix_log(RUN / f'log.zpxdepth.{chip}.pf6')
            for tag, value in depth.items():
                for i in range(4):
                    self.assertEqual(got[('zpxdepth', tag, i)], value, (chip, tag, i))
            b = self.capture(f'zpx_bitmap.{chip}.pf6')['w_op']
            self.assertIn((0x8AE8, 0x300000A8 if CHIPS[chip] == 0x400 else 0x30000428), b)
            log = (RUN / f'log.zgpa.{chip}.pf6').read_text(errors='replace')
            for name in ('glStencilFuncSeparate', 'glStencilOpSeparate', 'glStencilMaskSeparate',
                         'glStencilFuncSeparateATI', 'glStencilOpSeparateATI', 'glActiveStencilFaceEXT'):
                self.assertIn(f'GPA {name} null', log)
            self.assertIn('GPA glBlendColorEXT found', log)

    def test_bitmap(self):
        """Round 7, spec 7.3: sisgl.dll draws glBitmap with the 3D engine (zbm, both classes): the
        bitmap block's words, the texture's size, pitch and placement, the quad's vertices, the raster
        colour's quantisation, the end and restore words, and the texels in its bitmap cache (the
        bits of each row's bytes, most significant first, 0xFFFF set, 0 clear; GL's unpack state is
        ignored). What CiukiOS copies and what it does not is in the specification."""
        sizes = {'bm_basic': (4, 2), 'bm_13x5': (13, 5), 'bm_1x1': (1, 1), 'bm_9x1': (9, 1), 'bm_33x17': (33, 17),
                 'bm_64x64': (64, 64), 'bm_300x3': (300, 3), 'bm_3x200': (3, 200), 'bm_1100x2': (1100, 2),
                 'bm_600x40': (600, 40)}
        # raster x, y minus the origin, window z, w (zbm in sisload_scene.inc), 256x256 window
        places = {'bm_basic': (8.25, 8.25, 0.5, 1), 'bm_orig': (38.75, 7.75, 0.5, 1), 'bm_int': (48, 8, 0.5, 1),
                  'bm_13x5': (60.25, 8.25, 0.5, 1), 'bm_z': (8.25, 100.25, 0.75, 1), 'bm_w': (8.25, 110.25, 0.5, 2),
                  'bm_1100x2': (0.25, 120.25, 0.5, 1), 'bm_600x40': (0.25, 130.25, 0.5, 1)}
        corner = [(0, 0), (0, 1), (1, 1), (0, 0), (1, 1), (1, 0)]
        for chip, cls in CHIPS.items():
            draws = bitmap_draws(RUN / f'cap.zbm.{chip}.pf6')
            c325 = cls == 0x400
            previous_end = None
            for name in [m for m in draws if m.startswith('bm_') and m != 'bm_qc']:
                for d in draws[name]:
                    r = d['regs']
                    restored = [v for reg, v in d['after'] if reg == 0x8B00][-1]
                    state = [v for reg, v in d['after'] if reg == 0x8B04][-1]
                    self.assertEqual(r[0x8B00], (restored | 0x1400) & ~0xA00, (chip, name))
                    self.assertEqual(r[0x8B04], state | 0x10000000, (chip, name))
                    self.assertEqual(r[0x8BA0], 0x62030004 if c325 else 0x62030001, (chip, name))
                    for reg, value in ((0x8BA4, 0), (0x8BB4, 0), (0x8BAC, 0x80808080), (0x8BB0, 0), (0x8AAC, 0x7F),
                                       (0x8AB0, 0x09863210), (0x8ADC, 0), (0x8AE0, 0x00700000),
                                       (0x8AE8, 0x300000A8 if c325 else 0x30000428)):
                        self.assertEqual(r[reg], value, (chip, name, hex(reg)))
                    tw, th = (r[0x8BA8] >> 12) & 0xFFF, r[0x8BA8] & 0xFFF
                    self.assertEqual(r[0x8BA8] >> 24, 0 if c325 else 1)
                    self.assertEqual(r[0x8BE8], ((2 * tw).bit_length() - 1 << 9 | 1) << 16, (chip, name))
                    if name in sizes:
                        w, h = sizes[name]
                        self.assertEqual((tw, th), (max(8, pow2(w)), pow2(h)), (chip, name))
                        self.assertEqual([v[5] for v in d['verts']][2], f32word(w / tw))
                        self.assertEqual([v[6] for v in d['verts']][2], f32word(h / th))
                    if previous_end is not None and name in sizes:
                        self.assertEqual(r[0x8BB8], previous_end, (chip, name))   # the cache fills in order
                    previous_end = r[0x8BB8] + ((2 * tw * th + 15) & ~15) if name in sizes else None
                    if name in places:
                        x, y, z, w = places[name]
                        w_, h_ = sizes.get(name, (4, 2))
                        px = [struct.unpack('<f', struct.pack('<f', x - 0.5))[0]]
                        px.append(struct.unpack('<f', struct.pack('<f', px[0] + w_))[0])
                        py = [struct.unpack('<f', struct.pack('<f', 256 - y - 0.5 - 1 / 2048))[0]]
                        py.append(struct.unpack('<f', struct.pack('<f', py[0] - h_))[0])
                        for k, (cx, cy) in enumerate(corner):
                            v = d['verts'][k]
                            self.assertEqual(v[:4], [f32word(px[cx]), f32word(py[cy]), f32word(z), f32word(1 / w)],
                                             (chip, name, k))
                            self.assertEqual(v[5:], [f32word(cx * w_ / tw), f32word(cy * h_ / th)], (chip, name, k))
                    if name in ('bm_basic', 'bm_cull', 'bm_fog', 'bm_blend'):
                        self.assertEqual([reg for reg, _ in d['after'][-4:]], [0x8BA0, 0x8BA4, 0x8BA8, 0x8BB4])
                        self.assertTrue(all(v == 0xFFFFFFFF for _, v in d['after'][-4:]))
            # the raster colour latched at glRasterPos, quantised as v * 255 rounded to single
            # precision, then to nearest with ties to even; v = 0.5 alone gives 0x7F
            self.assertEqual(draws['bm_colour'][0]['verts'][0][4], 0xBFFF7F40)
            qc = [d['verts'][0][4] for d in draws['bm_qc']]
            self.assertEqual(len(qc), 1021)
            for k, word in enumerate(qc):
                x = struct.unpack('<f', struct.pack('<f', struct.unpack('<f', struct.pack('<f', k / 1020))[0] * 255))[0]
                f = math.floor(x)
                q = 127 if x == 127.5 else f + (1 if x - f > 0.5 or (x - f == 0.5 and f % 2) else 0)
                self.assertEqual(word, q * 0x01010101, (chip, k))
            # the vertex colours (points, the same values) follow another rule: the packer of spec
            # 7.4 (round 8; round 7 read it as min(255, trunc(v * 256)) with alpha one lower at 0.25,
            # 0.5, 0.75, which these values cannot tell apart)
            vc, current = [], None
            for tag, words in records(RUN / f'cap.zbm.{chip}.pf6'):
                if tag == TAG_MARK:
                    current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
                elif tag == TAG_CMDS and current == 'vc_points':
                    i = 0
                    while i < len(words):
                        h = words[i]
                        if h == 0x168F0000 or i + 1 >= len(words):
                            i += 1
                        elif h >> 30 == 2:
                            n = words[i + 1] & 0xFFFFF
                            if (h & 0xFFFF0000) == 0xB68A0000:
                                vc += [words[i + 2 + k + 3] for k in range(0, n, 4)]
                            i += 2 + n
                        else:
                            i += 2
            self.assertEqual(len(vc), 1021)
            for k, word in enumerate(vc):
                v = single(k / 1020)
                self.assertEqual(word, vertex_colour(v, v, v, v), (chip, k))
            # culling off and unit 1 kept on the quad; unit 0 restored as the state programmed it
            self.assertFalse(draws['bm_cull'][0]['regs'][0x8B00] & 0x800)
            self.assertEqual(draws['bm_mt'][0]['regs'][0x8B00] & 0x3600, 0x3400)
            m = marks(RUN / f'cap.zbm.{chip}.pf6')
            before = last(m['bm_tex_before'], 0x8BB4)
            after = dict(draws['bm_tex'][0]['after'])
            self.assertEqual(after[0x8BB4], before)
            self.assertEqual(after[0x8BA0], last(m['bm_tex_before'], 0x8BA0))
            self.assertEqual(after[0x8BB8], last(m['bm_tex_before'], 0x8BB8))
            mip = [reg for reg, _ in draws['bm_mip'][0]['after']]
            self.assertEqual(mip[-6:], [0x8BA0, 0x8BA4, 0x8BA8, 0x8BB4, 0x8BB8, 0x8BE8])   # level 0 only
            # recorded, not copied: an invalid raster position draws at the last valid one; in class
            # 0x400 a triangle after a bitmap in the same batch goes out under the bitmap's seven-word
            # vertex size (class 0x800 sends its primitive words again)
            self.assertEqual(draws['bm_invalid'][0]['verts'][0][1], draws['bm_tri_batch'][0]['verts'][0][1])
            tri = m['bm_tri_batch']
            packets = [i for i, (reg, _) in enumerate(tri) if reg == 'packet']
            self.assertEqual(any(reg == 0x8AE0 for reg, _ in tri[packets[1]:packets[2]]), not c325, chip)
            # texels: the bits of each row's bytes, most significant first; unpack state ignored
            tex = RUN / f'tex.zbm.{chip}.pf6'
            bits = [(i * 37 + 11) & 255 for i in range(64)]
            bits[0], bits[1] = 0xA0, 0x50

            def texels(mark, w, h):
                d = draws[mark][0]['regs']
                off, tw_, th_ = d[0x8BB8] - 0x31080000, (d[0x8BA8] >> 12) & 0xFFF, d[0x8BA8] & 0xFFF
                data = (tex / f'bm_{mark}.bin').read_bytes()
                rows = []
                for row in range(th_):
                    words = struct.unpack_from('<%dH' % tw_, data, off + row * 2 * tw_)
                    rows.append(words)
                return rows

            def expect(w, h, tw_, th_):
                rb = (w + 7) // 8
                out = []
                for row in range(th_):
                    line = []
                    for x in range(tw_):
                        byte = x // 8
                        on = row < h and byte < rb and bits[row * rb + byte] & (0x80 >> (x & 7))
                        line.append(0xFFFF if on else 0)
                    out.append(tuple(line))
                return out
            for mark, (w, h) in (('bm_basic', (4, 2)), ('bm_13x5', (13, 5)), ('bm_1x1', (1, 1)), ('bm_9x1', (9, 1)),
                                 ('bm_lsb', (4, 2)), ('bm_skip', (5, 2)), ('bm_align4', (13, 3)), ('bm_lsb_tri', (4, 2)),
                                 ('bm_align4_tri', (13, 3))):
                rows = texels(mark, w, h)
                self.assertEqual(rows, expect(w, h, len(rows[0]), len(rows)), (chip, mark))

    def test_vertex_colours(self):
        """Round 8, spec 7.4: sisgl.dll packs every vertex colour with one routine (0x6901B39C):
        red, green and blue are bits 22..15 of v + 1.0f rounded to single precision, alpha the same
        with v + 0x3F7FFFEF; >= 2.0 (and negative sums) give 255, <= 1.0 gives 0. zvc in
        sisload_scene.inc: the exact steps n / 256, one ulp below and above, n / 255, bands of
        +-2^-j steps around 13 values, a distinct value per channel, out-of-range values, and the
        entry paths glColor4f/4d/4fv/3f/4ub/3ub, points, triangles (smooth and flat), lines and
        vertex arrays (float and ubyte). Lit vertices are not packed: the ICD lights on the chip
        (no colour component in their layout)."""
        def nextafter(x, up):
            if x == 0:
                return struct.unpack('<f', struct.pack('<I', 1))[0] if up else -struct.unpack('<f', struct.pack('<I', 1))[0]
            u = struct.unpack('<I', struct.pack('<f', x))[0]
            return struct.unpack('<f', struct.pack('<I', u + 1 if up == (x > 0) else u - 1))[0]
        vals = ([single(n / 256) for n in range(257)] + [nextafter(single(n / 256), False) for n in range(1, 257)] +
                [nextafter(single(n / 256), True) for n in range(256)] + [single(n / 255) for n in range(256)])
        band = [single((n + sgn * 2.0 ** -j) / 256) for n in (1, 2, 3, 5, 31, 64, 100, 127, 128, 129, 200, 254, 255)
                for j in range(1, 25) for sgn in (-1, 1)]
        rng = [single(x) for x in (-1.0, -0.5, -1e-30, -0.0, 1.0000001, 1.5, 2.0, 255.0, 1e30, -1.5, -3.0)]
        n = len(vals)
        for chip in CHIPS:
            c = vertex_colours(RUN / f'cap.zvc.{chip}.pf6')
            def check(mark, expect):
                self.assertEqual(len(c[mark]), len(expect), (chip, mark))
                for k, (word, e) in enumerate(zip(c[mark], expect)):
                    self.assertEqual(word, e, (chip, mark, k))
            same = [vertex_colour(v, v, v, v) for v in vals]
            for mark in ('v_points', 'v_4d', 'v_4fv', 'v_array'):
                check(mark, same)
            check('v_tri', same[:n - n % 3])
            check('v_lines', same[:n - n % 2])
            check('v_flat', same[:n - n % 3])     # each vertex keeps its own colour word under GL_FLAT
            check('v_band', [vertex_colour(v, v, v, v) for v in band])
            check('v_chan', [vertex_colour(vals[k], vals[(k + 300) % n], vals[(k + 600) % n], vals[(k + 900) % n])
                             for k in range(n)])
            check('v_range', [vertex_colour(v, v, v, v) for v in rng])
            check('v_3f', [vertex_colour(v, v, v, 1.0) for v in vals[:257]])
            for mark in ('v_4ub', 'v_array_ub'):
                check(mark, [k * 0x01010101 for k in range(256)])
            check('v_3ub', [0xFF000000 | k * 0x010101 for k in range(256)])
            # what distinguishes the packer: an exact step, and one ulp either side
            self.assertEqual(c['v_points'][64], 0x3F404040)                   # 0.25
            self.assertEqual(c['v_points'][257 + 63], 0x3F404040)             # one ulp below 0.25
            self.assertEqual(c['v_points'][513 + 64], 0x3F404040)             # one ulp above 0.25
            self.assertEqual(c['v_range'][0], 0xFF000000)                     # -1: alpha sum negative
            self.assertEqual(c['v_range'][9], 0xFFFFFFFF)                     # -1.5: every sum negative
            self.assertTrue(c['v_lit'] and all(word is None for word in c['v_lit']), chip)

    def lit_expect(self):
        text = (HARNESS / 'lit_scenes.inc').read_text()
        rows = re.findall(r'\{"(\w+)", "(\w+)", \{0x([0-9a-f]{8})u, 0x([0-9a-f]{8})u\}, (\w+)\}', text)
        self.assertGreater(len(rows), 200)
        return {(sc, mk): (int(a, 16), int(b, 16), flags) for sc, mk, a, b, flags in rows}

    def test_lighting(self):
        """Round 9, spec 5.1: the digest of every mark of the shared lighting scenes, computed from the
        fresh captures, equals the table lit_expect in lit_scenes.inc, which the Mesa test compares
        with CiukiOS's streams (tests/host/sis315_mesa_test.c check_lighting): sisgl.dll's lighting
        words and lit vertices are what the table says, both classes, every mark."""
        expect = self.lit_expect()
        seen = set()
        for chip, cls in CHIPS.items():
            for scene in LIT_SCENES:
                digests = lit_digest(RUN / f'cap.{scene}.{chip}', cls)
                for mark, digest in digests.items():
                    if mark in ('begin', 'clear'):
                        continue
                    row = expect.get((scene, mark))
                    self.assertIsNotNone(row, (scene, mark))
                    seen.add((scene, mark))
                    if (scene, mark) in LIT_UNSTABLE:
                        continue
                    self.assertEqual(digest, row[0 if cls == 0x400 else 1], (chip, scene, mark))
        self.assertEqual(seen, set(expect))
        deviations = {k for k, v in expect.items() if v[2] == 'LIT_DEVIATES'}
        self.assertEqual(deviations, {('zlit', 'l_flat'), ('zlitcm', 'cm_probe21')} |
                         {('zlit2', f'm_mv2_{i}') for i in range(5)} |
                         # round 10: packets merged across Mesa pipeline runs, the compile-and-execute
                         # list colour, a list's per-vertex materials (spec 5.1)
                         # round 11: the merged packets now match (pkt_calls.inc copies the boundaries)
                         {('zlitva', m) for m in ('l_compile_execute', 'l_materials', 'l_replay')} |
                         # round 12: fans and polygons from vertex arrays (item R12-3); round 13: the
                         # long draw after a glClear (c0_clr) matches (item R12-1)
                         {('zcap', m) for m in ('c0_a6', 'c0_a9', 'c8_a6', 'c8_a9')} |
                         # round 13: a draw after a glClear in the middle of a submission (item R13-1)
                         {('zclb', m) for m in ('b_mid', 'b_mid2', 'b_midst')} |
                         # round 12: a glBitmap at an invalid raster position (round 8), the colour
                         # matrix mode sisgl.dll lacks (item R12-7)
                         {('zpkm', m) for m in ('m_probe12', 'm_pk12', 'm_pk13', 'm_pk15', 'm_pk16')})

    def test_lighting_words(self):
        """Round 9, spec 5.1: the facts the specification cites from the lighting captures."""
        for chip, cls in CHIPS.items():
            c325 = cls == 0x400
            m = self.capture(f'zlit.{chip}')
            # one directional light (layout 0x00543210, six-word vertex, 0x8ADC = 1)
            self.assertEqual(last(m['l_dir0'], 0x9400), (0x20 if c325 else 0) | 0x86)
            self.assertEqual(last(m['l_dir0'], 0x9A00) & ~0xE0000, 0xAAA00401)
            self.assertEqual(last(m['l_dir0'], 0x9A04), 0x80000000 | (0 if c325 else 0x2AA))
            self.assertEqual([last(m['l_dir0'], r) for r in (0x8ADC, 0x8AE0, 0x8AB0)], [1, 0x00600000, 0x00543210])
            # eight lights: slot bits 7:0, types two bits per slot from bit 31 (odd lights positional);
            # light 0 is directional with l_spot's cutoff of 45 still set: its slot has no enable bit
            self.assertEqual(last(m['l_all8'], 0x9A00) & 0xFF, 0xFE)
            self.assertEqual(last(m['l_all8'], 0x9A04) & 0xFFFF0000, 0x88880000)
            # two-sided (0x09 | 0x10 with counter-clockwise front faces) and the second material block
            self.assertEqual(last(m['l_two'], 0x9400) & 0x1F, 0x1F)   # 0x04 of 0x84, 0x02, 0x09, 0x10
            self.assertIsNotNone(last(m['l_two'], 0x9A60))
            # the separate-specular bits stay on after GL_SINGLE_COLOR until an unlit validation
            self.assertTrue(last(m['l_sep'], 0x8B04) & 0x40000)
            self.assertTrue(last(m['l_cm_ad'], 0x8B04) & 0x40000)
            self.assertFalse(last(m['l_off'], 0x8B04) & 0x40000)
            if not c325:
                self.assertTrue(last(m['l_cm_ad'], 0x8B00) & 0x10)
            # glColorMaterial alone does not validate: the sources stay those of GL_AMBIENT_AND_DIFFUSE
            for mark in ('l_cm_d', 'l_cm_a', 'l_cm_s', 'l_cm_e'):
                self.assertEqual(last(m[mark], 0x9A00) >> 20, 0x288, (chip, mark))
            # the fog words and 0x9A00's fog bits stay after glDisable(GL_FOG) (item R9-4, not copied)
            self.assertEqual(last(m['l_tex'], 0x9A00) & 0xE0000, 0xE0000)
            # flat shading: each vertex keeps its own normal (item R9-2, not copied)
            m2 = self.capture(f'zlit2.{chip}')
            # GL_RESCALE_NORMAL with the identity model-view: the stale factor 0 [m_rescale_id]
            self.assertEqual({last(m2['m_rescale_id'], 0x9610 + 4 * i) for i in range(9)}, {0})
            self.assertEqual(last(m2['m_rescale_s2'], 0x9610), 0x3F800000)
            self.assertEqual(last(m2['m_norescale_s2'], 0x9610), 0x3F000000)
            # the lit layouts with textures and colour material (0x8AB4 holds the components after the eighth)
            for mark, words in (('m_cm_tex', (0x00900000, 0x1FF, 0x86543210, 0x9)),
                                ('m_tex2', (0x00A00000, 0x3FF, 0x98543210, 0xBA if c325 else 0xDC)),
                                ('m_cm_tex2', (0x00B00000, 0x7FF, 0x86543210, 0xBA9 if c325 else 0xDC9))):
                self.assertEqual(tuple(last(m2[mark], r) for r in (0x8AE0, 0x8AAC, 0x8AB0, 0x8AB4)), words, (chip, mark))
            # a directional light with a cutoff of 90 has no enable bit; glLightf(GL_SPOT_CUTOFF, 90.5)
            # leaves the cutoff at 90 (GL_INVALID_VALUE, as in GL): still none
            self.assertEqual(last(m2['m_dir_cut90'], 0x9A00) & 0xFF, 0)
            self.assertEqual(last(m2['m_dir_cut905'], 0x9A00) & 0xFF, 0)
            # the validation triggers [C:zlitcm]
            mc = self.capture(f'zlitcm.{chip}')
            took = {k for k in range(36) if last(mc[f'cm_probe{k}'], 0x9A00) & ~0xE0000 != last(mc[f'cm_base{k}'], 0x9A00) & ~0xE0000}
            self.assertEqual(took, LIT_TRIGGERS, chip)
            # per-point materials: each point its own draw
            mv = marks(RUN / f'cap.zlitv.{chip}')
            self.assertEqual(sum(1 for r, _ in mv['v_lit'] if r == 'packet'), 26)

    def test_validation_triggers(self):
        """Round 10, spec 5.1: the GL calls after which sisgl.dll validates its lighting words, for the
        calls zlitcm did not probe [C:zlitcm2, zlitcap]. Each probe changes a state and restores it with
        the same entry point before the draw, so only the validation (the colour-material sources of
        0x9A00 taking GL_DIFFUSE) differs from the base mark."""
        for chip, cls in CHIPS.items():
            m = self.capture(f'zlitcm2.{chip}')
            src = lambda mark: last(m[mark], 0x9A00) & ~0xE0000
            took = {k for k in range(198) if src(f'c2_probe{k}') != src(f'c2_base{k}')}
            self.assertEqual(took, LIT_TRIGGERS2_325 if cls == 0x400 else LIT_TRIGGERS2, chip)
            same = {j for j in range(50) if src(f'c2_same{j}') != src(f'c2_sbase{j}')}
            self.assertEqual(same, LIT_SAME2, chip)
            # only the ambient source bit (25) differs: GL_DIFFUSE instead of GL_AMBIENT_AND_DIFFUSE
            self.assertEqual({src(f'c2_probe{k}') ^ src(f'c2_base{k}') for k in took}, {1 << 25})
            # vendor only (CiukiOS draws some of these states on Mesa's path): glEnable of an enabled
            # light, texture generation, map, logic op, stencil test or GL_LIGHTING validates; of an
            # enabled GL_LINE_STIPPLE it does not; glDisable of a disabled light or clip plane does
            # not, of the other capabilities it does; 0x1B57 (no capability) does not
            c = marks(RUN / f'cap.zlitcap.{chip}')
            changed = lambda pre, i: last(c[f'{pre}_probe{i}'], 0x9A00) != last(c[f'{pre}_base{i}'], 0x9A00)
            drawn = lambda pre, i: last(c[f'{pre}_base{i}'], 0x9A00) is not None
            self.assertEqual({i for i in range(10) if drawn('on', i) and changed('on', i)}, {0, 3, 4, 5, 6, 7, 9})
            self.assertEqual({i for i in range(10) if not drawn('on', i)}, {1, 8})   # clip planes: no lit packet
            self.assertEqual({i for i in range(8) if changed('off', i)}, {1, 2, 3, 6, 7})

    def test_colour_material_colour(self):
        """Round 10, spec 5.1: the colour-material colour in sisgl.dll's material words (0x9A10, the
        diffuse red scaled by 255) [C:zlitva]. A validation takes the current colour, glColor outside
        glBegin/glEnd (immediate or replayed from a list) sets it, colours inside glBegin/glEnd and
        colour arrays do not, and a batch keeps the value of its first glBegin."""
        c0, c1, mid, last5, packed5 = 0x417F0000, 0x436F1000, 0x42FF0000, 0x42BF4000, 0x42C00001
        expect = {'a_nocolour': c0, 'a_colour': c0, 'a_after': c0, 'a_two': c0, 'a_elements': c0,
                  'a_multi': c0, 'a_strip': c0, 'a_locked': c0, 'a_element': c0, 'a_mixed': c0,
                  'l_outside': c1, 'l_inside': c0, 'l_after': c0, 'l_two': c0, 'l_between': c1,
                  'l_first_current': c0, 'l_array': c1, 'i_two': c0, 'i_two_in': c0, 'i_next': c0,
                  'i_flush': c0, 'i_nov': c1, 'a_then_i': c0, 'r_inside': c0, 'r_again': c0, 'r_c1': c1,
                  'r_plain': c1, 'ce_plain': c1, 'ce_after': c1, 'r_outside': c1, 'r_outside_after': c1,
                  'v_im': c0, 'v_im_after': mid, 'v_ar': c0, 'v_ar_after': c0, 'v_li': c0,
                  'v_li_after': last5, 'v_lo0': c0, 'v_lo': c1,
                  # not copied (recorded deviations): a compile-and-execute list's colour, packed to bytes
                  'l_compile_execute': packed5, 'l_replay': packed5}
        for chip in CHIPS:
            m = self.capture(f'zlitva.{chip}')
            self.assertEqual({k: last(m[k], 0x9A10) for k in expect}, expect, chip)
            packets = {k: sum(1 for r, _ in w if r == 'packet') for k, w in m.items()}
            # one packet: two draws merged (glMultiDrawArrays, arrays then immediate, two primitives
            # with a glColor between, a list split by glColor); glFlush ends a batch
            for k in ('a_multi', 'a_mixed', 'a_then_i', 'i_two', 'l_between'):
                self.assertEqual(packets[k], 1, (chip, k))
            self.assertEqual(packets['i_flush'], 2)
            # a list's per-vertex materials: one packet, the last material (not copied: CiukiOS draws
            # them as immediate mode does, eight per-point draws; Mesa 7.0's display-list binding)
            self.assertEqual((packets['l_materials'], packets['i_materials']), (1, 8))
            self.assertEqual(last(m['l_materials'], 0x9A40), 0x435F2001)

    def test_packet_boundaries(self):
        """Round 11, spec 4 "Packet boundaries": where sisgl.dll closes its vertex packet and ends its
        colour-material batch [C:zpkt, zpku, zpkc, zpka, zpkv, zpkx, zpkb]. The Mesa test compares
        CiukiOS's packets mark by mark through the digests of lit_expect (test_lighting covers the
        vendor side of those); this pins the facts the specification states."""
        for chip, cls in CHIPS.items():
            for scene, pre in (('zpkt', 'l'), ('zpku', 'u')):
                m = packets3d(RUN / f'cap.{scene}.{chip}')
                closed = {k: set() for k in 'scpqr'}
                for mark, packets in m.items():
                    if mark.startswith(pre + '_') and len(packets) >= 2:
                        closed[mark[len(pre) + 1]].add(int(mark[len(pre) + 2:]))
                expect = {k: set(v) for k, v in PK_CLOSE_400.items()}
                for k, v in (PK_CLOSE_400_LIT if pre == 'l' else PK_CLOSE_400_UNLIT).items():
                    expect[k] |= v
                if cls == 0x800:
                    ran = {int(x[len(pre) + 2:]) for x in m if x.startswith(pre + '_c')}
                    expect['c'] |= LIT_TRIGGERS & ran
                    expect['p'] |= LIT_TRIGGERS2 | PK_CLOSE_330['p']
                    expect['q'] |= LIT_SAME2
                    expect['r'] |= PK_CLOSE_330['r']
                self.assertEqual(closed, expect, (chip, scene))
                # separate Mesa draws merged: forty glBegin/glEnd pairs, glDrawArrays twice, glDrawElements
                # twice, glMultiDrawArrays, arrays then immediate and back, lists, a glColor between
                for k in (12, 13, 15, 16, 17, 18, 20, 21, 22, 23):
                    self.assertEqual(len(m[f'{pre}_s{k}']), 1, (chip, scene, k))
            m = packets3d(RUN / f'cap.zpkc.{chip}')
            got = {int(mark[1:]): packets for mark, packets in m.items() if mark[0] == 'k'}
            self.assertEqual(got, PK_COLOUR_400 if cls == 0x400 else PK_COLOUR_330, chip)
            # glAccum with an accumulation buffer (every ICD pixel format has one): no validation; each
            # operation closes the packet and ends the batch, an accumulation clear only splits it
            for scene, pre, n in (('zpka', 'a', 7), ('zpkv', 'v', 9), ('zpkx', 'x', 12)):
                m = self.capture(f'{scene}.{chip}')
                src = lambda mark: last(m[mark], 0x9A00) & ~0xE0000
                self.assertEqual([k for k in range(n) if src(f'{pre}_probe{k}') != src(f'{pre}_base{k}')], [], (chip, scene))
                pk = packets3d(RUN / f'cap.{scene}.{chip}')
                packets = [len(pk[f'{pre}_pk{k}']) for k in range(n)]
                self.assertEqual(packets, [2] * 7 if scene == 'zpka' else [1] * n, (chip, scene))
                if scene == 'zpka':
                    self.assertEqual([last(m[f'a_pk{k}'], 0x9A10) for k in range(n)], [PK_C1] * 5 + [PK_C0, PK_C1])
            # zpkb: a glBitmap inside an open packet. The ICD leaves that packet's length word 0 and its
            # 21 vertex words unframed (item R11-2: not copied; CiukiOS closes the packet with its length),
            # then the bitmap quad and a new packet that keeps c0.
            words = [w for tag, ws in records(RUN / f'cap.zpkb.{chip}') if tag == TAG_CMDS for w in ws]
            heads = [i for i, w in enumerate(words) if w == 0xB68A0000]
            self.assertEqual([words[i + 1] for i in heads], [0x62100000, 0x62100000 | 42, 0x62100000 | 21], chip)
            m = self.capture(f'zpkb.{chip}')
            self.assertEqual({v for r, v in m['b_bitmap'] if r == 0x9A10}, {PK_C0}, chip)

    def test_packet_capacity(self):
        """Round 12, spec 4 "Packet capacity": sisgl.dll closes a packet after the chunk that takes its
        command buffer past 32768 words [C:zcap]. Every packet followed by another of the same draw
        ends past the block, and one chunk earlier it was not (the chunk of the mark's path and
        primitive, in vertices of the mark's layout); the next packet starts a new submission."""
        words = {0: 4, 8: 11}
        # vertices per chunk: glBegin/glEnd 36 inputs (strips, fans, polygons 34 triangles, line
        # strips and loops 35 segments, quads 9, quad strips 17); arrays 144 (72 line-strip inputs,
        # 36 for triangle and quad strips)
        chunk = {'t': 36, 'm0': 36, 'm1': 36, 'm2': 70, 'm3': 70, 'm5': 102, 'm6': 102, 'm7': 54, 'm8': 102,
                 'm9': 102, 'a0': 144, 'a1': 144, 'a2': 142, 'a3': 142, 'a5': 102, 'a7': 216, 'a8': 102, 'at': 144,
                 'e': 144}
        for chip in CHIPS:
            checked = 0
            for tag_mark, blocks in capacity_blocks(RUN / f'cap.zcap.{chip}').items():
                lay, _, kind = tag_mark[1:].partition('_')
                if tag_mark[0] != 'c' or not lay.isdigit() or int(lay) not in words or kind not in chunk:
                    continue
                vw = words[int(lay)]
                for (head, n), _ in zip(blocks, blocks[1:]):   # every packet but the draw's last
                    self.assertGreater(head + 2 + n, 32768, (chip, tag_mark))
                    self.assertLessEqual(head + 2 + n - chunk[kind] * vw, 32768, (chip, tag_mark))
                    checked += 1
            self.assertEqual(checked, 70, chip)
        largest = max(n for chip in CHIPS for blocks in capacity_blocks(RUN / f'cap.zcap.{chip}').values()
                      for _, n in blocks)
        verify = (ROOT / 'src/kernel/drivers/video/sis/sis315_3d_verify.h').read_text()
        limit = int(re.search(r'#define SIS315_3D_MAX_PACKET (\d+)u', verify).group(1))
        self.assertEqual(largest, 33792)             # c8_apre: 48 array triangles, then the long draw
        self.assertEqual(limit, 32768 + 144 * 3 * 11)
        self.assertGreaterEqual(limit, largest)

    def test_extensions(self):
        """Round 12 (lead decision R11-1, spec 9.1): sisgl.dll's GL_EXTENSIONS is the list of
        ext_calls.inc (sgis_vendor_extensions), both classes; GL_VERSION 1.2.1 on class 0x400, 1.3.0 on
        class 0x800 [C:zext]; the Mesa test
        checks CiukiOS lists the same (all but GL_EXT_swap_control)."""
        listed = re.findall(r'"((?:GL|WGL)_\w+)",', (HARNESS / 'ext_calls.inc').read_text())
        for chip in CHIPS:
            log = (RUN / f'log.zext.{chip}').read_text(errors='replace')
            ext = re.search(r'^EXT (.*)$', log, re.M).group(1).split()
            self.assertEqual(sorted(ext), sorted(listed), chip)
            self.assertEqual(re.search(r'^VER (.*)$', log, re.M).group(1).strip(), {'7': '1.2.1', '16': '1.3.0'}[chip])
        for name in ('GL_KTX_buffer_region', 'GL_SGIS_multitexture', 'GL_WIN_swap_hint'):
            self.assertIn(name, listed)
        for absent in ('GL_ARB_imaging', 'GL_ATI_vertex_array_object', 'GL_NV_vertex_array_range'):
            self.assertNotIn(absent, listed)

    def test_copy_and_pixel_probes(self):
        """Round 12, spec 4 and 5.1: the copy-texture calls close the packet and end the colour-material
        batch at every call, failing ones included; the pixel calls in error cases and at an invalid
        raster position do neither; glMatrixMode(GL_COLOR) is GL_INVALID_ENUM (no GL_ARB_imaging); only
        glBitmap validates [C:zpkm]. The errors are the ones sisgl.dll reported (PXERR lines)."""
        for chip in CHIPS:
            m = self.capture(f'zpkm.{chip}')
            pk = packets3d(RUN / f'cap.zpkm.{chip}')
            src = lambda mark: last(m[mark], 0x9A00) & ~0xE0000
            self.assertEqual([k for k in range(17) if src(f'm_probe{k}') != src(f'm_base{k}')], [12], chip)
            self.assertEqual([len(pk[f'm_pk{k}']) for k in range(17)],
                             [2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 3, 2, 1, 2, 2], chip)
            self.assertEqual([k for k in range(17) if pk[f'm_pk{k}'][-1] == PK_C1], [0, 1, 2, 3, 4, 5], chip)
            errors = re.findall(r'^PXERR \d+ vendor (\w+) got (\w+)$', (RUN / f'log.zpkm.{chip}').read_text(errors='replace'), re.M)
            self.assertGreaterEqual(len(errors), 2 * 17)
            self.assertEqual([e for e in errors if e[0] != e[1]], [], chip)

    def test_clear_block_and_unlit_slots(self):
        """Round 13 (lead decisions R12-1, R12-2; spec 4 "Packet capacity", 5.1, 7) [C:zclb, zcap/c0_clr]:
        - a glClear sends sisgl.dll's state block before its first fill while no draw has sent its block
          in the submission: the block is the one the next draw sends again (the records before 0x8AE8,
          on class 0x800 without the 0x8A84 the draw adds), 87 registers in the plain state on class
          0x400 and 108 on 0x800, one block for colour and depth, a block at each of two clears;
        - after a draw in the same submission the clear sends none, a state change included (its
          registers follow the fill);
        - unlit blocks after a lit draw carry the slot words of that draw, unchanged by later glLight
          and glEnable calls.
        The Mesa test compares the packets of every mark (lit_scenes.inc digests)."""
        plain = {'7': 87, '16': 108}
        end_regs = {0x8D60, 0x8B04, 0x8B00}

        def segments(recs):
            """(kind, registers before it) per fill or packet; the end sequence after the previous
            fill or packet is left out."""
            out, run, after = [], [], False
            for r in recs:
                if r[0] == 'W':
                    if after and r[1] in end_regs:
                        continue
                    after = False
                    run.append(r[1:])
                else:
                    out.append((r[0], run))
                    run, after = [], True
            return out
        for chip in CHIPS:
            subs = submission_records(RUN / f'cap.zclb.{chip}')
            subs['c0_clr'] = submission_records(RUN / f'cap.zcap.{chip}')['c0_clr']
            for mark, clears in (('c0_clr', 1), ('b_l0', 1), ('b_l1', 1), ('b_l2', 1), ('b_blend', 1), ('b_alpha', 1),
                                 ('b_fog', 1), ('b_sc', 1), ('b_l3', 1), ('b_l6', 1), ('u_clr', 1), ('b_depth', 2),
                                 ('b_cc', 2)):
                seg = segments(subs[mark][0])
                self.assertEqual([k for k, _ in seg], ['F'] * clears + ['P'], (chip, mark))
                block = seg[0][1]
                draw = seg[clears][1]
                draw = draw[:next(i for i, r in enumerate(draw) if r[0] == 0x8AE8)]
                if chip == '16':
                    self.assertEqual(draw[-1][0], 0x8A84, (chip, mark))
                    draw = draw[:-1]
                self.assertEqual(block, draw, (chip, mark))
                # colour and depth in one glClear: one block; two glClear calls: a block at each
                self.assertEqual(seg[1][1] if clears == 2 else block, [] if mark == 'b_depth' else block, (chip, mark))
                if mark in ('c0_clr', 'b_l0', 'b_sc'):
                    self.assertEqual(len(block), plain[chip], (chip, mark))
            for mark in ('b_mid', 'b_mid2', 'b_midst'):
                seg = segments(subs[mark][0])
                self.assertEqual([k for k, _ in seg], ['P'] + ['F'] * (2 if mark == 'b_mid2' else 1) + ['P'], (chip, mark))
                self.assertTrue(all(not regs for k, regs in seg if k == 'F'), (chip, mark))
                self.assertEqual(any(r[0] == 0x8B5C for r in seg[-1][1]), mark == 'b_midst', (chip, mark))
                self.assertFalse(any(r[0] == 0x8B90 for r in seg[-1][1]), (chip, mark))

            def slots(mark, which=0):
                recs = [r for sub in subs[mark] for r in sub]
                blocks, cur = [], []
                for r in recs:
                    if r[0] == 'W' and 0x9B00 <= r[1] < 0xA000:
                        cur.append(r[1:])
                    elif r[0] in ('P', 'F') and cur:
                        blocks.append(cur)
                        cur = []
                return blocks[which]
            # the table the Mesa test compares CiukiOS's slot words and fill end words with
            table = {m: (int(a, 16), int(b, 16), int(na), int(nb), int(ea, 16), int(eb, 16)) for m, a, b, na, nb, ea, eb in
                     re.findall(r'\{"(\w+)", \{0x([0-9a-f]{8})u, 0x([0-9a-f]{8})u\}, \{(\d+), (\d+)\}, '
                                r'\{0x([0-9a-f]{8})u, 0x([0-9a-f]{8})u\}\}', (HARNESS / 'cap_calls.inc').read_text())}
            got = clb_slot_digests(RUN / f'cap.zclb.{chip}')
            col = 0 if chip == '7' else 1
            self.assertEqual(set(table), set(got) - {'begin', 'clear'}, chip)
            for m, row in table.items():
                self.assertEqual(got[m], (row[col], row[2 + col], row[4 + col]), (chip, m))
            lit3 = slots('b_l3')
            self.assertEqual(len(lit3), 15, chip)
            for mark in ('u_l0', 'u_l1', 'u_l2', 'u_clr'):
                self.assertEqual(slots(mark), lit3, (chip, mark))
            self.assertEqual(len(slots('u_2l')), {'7': 31, '16': 32}[chip], chip)   # a directional and a positional light
            for mark in ('u_chg', 'u_none'):
                self.assertEqual(slots(mark), slots('u_2l'), (chip, mark))

    def test_largest_packet(self):
        """Round 9, lead decision 3: the largest vertex packet sisgl.dll sends in zbig and zbig2 is
        32868 words (2988 eleven-word lit vertices, class 0x400 [C:zbig/b_lit_cm_tex2_11,
        zbig2/g_l8_p0]); round 12: the verifier's SIS315_3D_MAX_PACKET is the capacity rule's bound
        (test_packet_capacity) and one copied stream holds it."""
        verify = (ROOT / 'src/kernel/drivers/video/sis/sis315_3d_verify.h').read_text()
        limit = int(re.search(r'#define SIS315_3D_MAX_PACKET (\d+)u', verify).group(1))
        words = int(re.search(r'#define SIS315_3D_MAX_WORDS (\d+)u', verify).group(1))
        largest = {}
        for chip in CHIPS:
            for scene in ('zbig', 'zbig2'):
                for mark, writes in marks(RUN / f'cap.{scene}.{chip}').items():
                    for r, n in writes:
                        if r == 'packet':
                            largest[chip] = max(largest.get(chip, 0), n)
        self.assertEqual(largest['7'], 32868)
        self.assertLessEqual(largest['16'], 32868)
        self.assertGreaterEqual(limit, 32868)
        self.assertGreaterEqual(words, limit + 1024)

    def test_clear_clip(self):
        """Round 7, spec 7.2: the clip words of sisgl.dll's 3D clear name the cleared rectangle's end,
        one column and one row past its last pixel (0x8B64/0x8B68, and class 0x800's floats), for
        the whole window, scissored clears and scissor boxes crossing the window's edges (zclip; also
        every whole-window 3D clear of the stencil, zslayout and zso scenes). An empty scissor box
        sends a state block with an empty clip and no clear."""
        expect = {'x_full': (0, 256, 0, 256), 'x_sc': (196, 236, 10, 40), 'x_sc_s': (196, 236, 10, 40),
                  'x_sc_z': (196, 236, 10, 40), 'x_sc_edge': (0, 26, 200, 256), 'x_sc_neg': (233, 256, 0, 15),
                  'x_sc_1': (0, 1, 0, 256), 'x_vp': (0, 256, 0, 256), 'x_full2': (0, 256, 0, 256)}
        for chip, cls in CHIPS.items():
            m = self.capture(f'zclip.{chip}.pf6')
            for name, (y0, y1, x0, x1) in expect.items():
                self.assertEqual(last(m[name], 0x8B64), y0 << 13 | y1, (chip, name))
                self.assertEqual(last(m[name], 0x8B68), x0 << 13 | x1, (chip, name))
                if cls == 0x800:
                    self.assertEqual([last(m[name], r) for r in (0x8D68, 0x8D6C, 0x8D70, 0x8D74)],
                                     [f32word(v) for v in (y0, y1, x0, x1)], (chip, name))
                self.assertEqual(sum(1 for r, _ in m[name] if r == 'packet'), 1, (chip, name))
            self.assertFalse(any(r == 'packet' for r, _ in m['x_sc_empty']))

    def test_texture_pitch_from_directdraw(self):
        """Round 4, spec 6.4: sisgl.dll programs log2 of the pitch DirectDraw returns, with no minimum
        of its own (4-byte and 8-byte pitches accepted); the vendor's 16-byte minimum is the display
        driver's (sisgrv.dll DdCreateSurface, cited in the specification)."""
        expect = {'4': {'n_rgba_1x1': 2, 'n_rgba_2x2': 3, 'n_rgba_4x4': 4, 'n_565_8x8': 4, 'n_rgba_1x16': 2},
                  '8': {'n_rgba_1x1': 3, 'n_rgba_2x2': 3, 'n_rgba_4x4': 4, 'n_565_8x8': 4, 'n_rgba_1x16': 3}}
        for align, marks_ in expect.items():
            m = self.capture(f'narrow.7.al{align}')
            for name, log2 in marks_.items():
                self.assertEqual(last(m[name], 0x8BE8) >> 16, log2 << 9 | 1, (align, name))

    def test_clip_sent_unclipped(self):
        """Spec 5 / E11: the ICD sends primitives crossing the near plane as they are (one packet)."""
        for chip in CHIPS:
            m = self.capture('clip.' + chip)
            packets = [n for r, n in m['k_near'] if r == 'packet']
            self.assertEqual(packets, [12])

    def test_diagnostic(self):
        """The host binary's vendor diagnostic over every capture (printed, not a gate)."""
        out = OUT / 'diag'
        out.mkdir(exist_ok=True)
        sis = ROOT / 'src/kernel/drivers/video/sis'
        binary = out / 'sis315'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/mesa-historical'),
                        '-I', str(ROOT / 'tests/host'), str(ROOT / 'tests/host/sis315_test.c'),
                        str(ROOT / 'tests/host/sis315_model.c'), str(ROOT / 'sdk/mesa-historical/sis315_emit.c'),
                        str(sis / 'sis315_3d_verify.c'), str(sis / 'sis315_3d_exec.c'), str(sis / 'sis315_3d_owner.c'),
                        '-lm', '-o', str(binary)], check=True, timeout=600)
        log = out / 'diagnostic.txt'
        with open(log, 'wb') as f:
            subprocess.run(['nice', '-n', '19', str(binary)], check=True, timeout=900, stdout=f, stderr=subprocess.STDOUT,
                           env=dict(os.environ, SIS315_CAPTURE_DIR=str(RUN)))
        text = log.read_text()[-200000:]
        lines = [line for line in text.splitlines() if 'vendor' in line]
        print('\n'.join(lines[:120]), flush=True)
        self.assertIn('sis315: all host checks PASS', text)
        self.assertTrue(any('vendor coverage' in line for line in lines))
        self.assertTrue(any('vendor pixels' in line for line in lines))


if __name__ == '__main__':
    unittest.main()
