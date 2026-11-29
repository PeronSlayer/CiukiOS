#!/usr/bin/env python3
"""Whole Utah-GLX NV03 driver (Debian cvs-20010702 snapshot) for the host.

The unmodified archive is extracted into a build directory and a checked,
counted set of patches is applied to the COPY (third_party stays byte
identical). The module is the nv units, the Mesa 3.2 core, the server GLX
layer the driver needs (glxmesa/xsmesa/glxvisual/glximage and its callers),
and sdk/utah-historical/riva_glue.c, which replaces the dlsym-built glxsym
hardware table. Every patch is listed in third_party/utah-glx-historical/
PATCHES.md.
"""
from pathlib import Path
import hashlib
import json
import re
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
UTAH = ROOT / 'third_party/utah-glx-historical'
XHEADERS = ROOT / 'third_party/xorg-client-headers/upstream'
ROOT_DIR = 'utah-glx-0.0-cvs-20010702'

SERVERGLX = ('glxdecode glxcmds glxmesa glxvisual glximage xsmesa1 xsmesa2 glx_varray glx_clients '
             'glx_swap glxdecode_swapped glx_dispatch glx_config').split()
NV_UNITS = ('riva_glx', 'riva_ctx', 'riva_tex', 'riva_prim')
# nv/riva_symbols.c and hwglx/common/glx_symbols.c are the dlsym loaders that
# riva_glue.c replaces; glx_log.c is the debug-logging unit (GLX_LOG undefined
# turns every log_* macro into nothing, so nothing references it).
REPLACED = ('hwglx/nv/riva_symbols.c', 'hwglx/common/glx_symbols.c')
EXCLUDED = ('serverglx/glx_log.c',)
# Externals the closure may leave: libc/libm only.
LIBC = set('''__assert_fail __ctype_b_loc __ctype_toupper_loc __errno_location __isoc99_sscanf abort bcmp
calloc close cos exp fclose fopen fprintf fputc fputs free frexp fstat fwrite
getc getenv log malloc memcpy memmove memset open pow printf puts qsort read realloc sin sprintf
sqrt sqrtf stderr strcasecmp strcat strcmp strcpy strdup strerror strlen strncmp strncpy strtok strtol
ungetc'''.split())


def check_archive():
    manifest = json.loads((UTAH / 'UPSTREAM.json').read_text())
    entry = next(a for a in manifest['archives'] if a['id'] == 'debian-cvs-20010702')
    path = UTAH / entry['file']
    if hashlib.sha256(path.read_bytes()).hexdigest() != entry['sha256']:
        raise ValueError('pinned Utah-GLX archive hash mismatch')
    return path


def extract(out):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tarfile.open(check_archive()) as archive:
        archive.extractall(out / 'src', filter='data')
    tree = out / 'src' / ROOT_DIR
    (out / 'shim').mkdir(exist_ok=True)
    link = out / 'shim/mesaglx'
    if not link.is_symlink():
        link.symlink_to(tree / 'mesa/src')
    return tree


def mesa_units(tree):
    text = (tree / 'servGL/mesaglx/Makefile.in').read_text()
    text = re.sub(r'(?m)^#.*$', '', text)
    block = re.search(r'ifeq "\$\{USE_MESA_31\}" "yes"\s*\nSRCS =(.*?)\n\s*\nelse', text, re.S).group(1)
    return [name[:-2] for name in block.replace('\\\n', ' ').split() if name.endswith('.c')]


def replace(path, old, new, count=1):
    text = path.read_text()
    if text.count(old) != count:
        raise ValueError(('patch anchor count', path.name, text.count(old), count, old[:60]))
    path.write_text(text.replace(old, new))


def patch_build_copy(tree):
    """Counted edits of the build copy; see PATCHES.md."""
    nv = tree / 'servGL/hwglx/nv'
    header = nv / 'riva_glx.h'
    replace(header, '#include "riva_hw.h"\n', '#include "riva_hw.h"\n#include "riva_capture.h"\n')
    text = header.read_text()
    start = text.index('#define RIVA_CLIP3D')
    stop = text.index('#define RIVA_STATE3D_05')
    capture = r'''#define RIVA_CLIP3D(xx1, yy1, xx2, yy2)                                             \
{                                                                                   \
rivaReload3D=1;                                                                     \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_CLIP, RivaClip, TopLeft),             \
               ((yy1)     << 16) | (xx1));                                          \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_CLIP, RivaClip, WidthHeight),         \
               ((yy2-yy1) << 16) | (xx2-xx1));                                      \
}
#define RIVA_STATE3D_03(t0, t1, t2, fc, cc, at)                                     \
{                                                                                   \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, TextureOffset), t0); \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, TextureFormat), t1); \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, TextureFilter), t2); \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, FogColor), fc);      \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, Control), cc);       \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, AlphaTest), at);     \
if (rivaContext.BugFix & NV4_Z_ENABLE_BUG)                                          \
{                                                                                   \
    RivaSync();                                                                         \
    GLXSYM(riva).PGRAPH[0x00000818/4] |= 0x00004000;                                        \
}                                                                                   \
}
#define DEPTH_UNSCALE   (1.0F/(float)DEPTH_SCALE)
#define RIVA_VERTEX3D_03(fi, argb, xx, yy, zz, mm, ss, tt)                          \
{                                                                                   \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, FogAndIndex), fi);   \
ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, Color), argb);       \
ciuki_riva_putf(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, ScreenX), xx);      \
ciuki_riva_putf(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, ScreenY), yy);      \
ciuki_riva_putf(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, ScreenZ), (zz)*DEPTH_UNSCALE); \
ciuki_riva_putf(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, EyeM), mm);         \
ciuki_riva_putf(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, TextureS), (ss) - rivaContext.sAdjust); \
ciuki_riva_putf(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, TextureT), (tt) - rivaContext.tAdjust); \
}
'''
    header.write_text(text[:start] + capture + text[stop:])
    # Texture heap: RIVA_TEX_BLOCK_ADDRESS is the driver's only CPU path into the heap (texel
    # loads, default textures); it goes through the glue, which arms the client's diff.
    replace(header, '#define RIVA_TEX_BLOCK_ADDRESS(b)   ((char *)(GLXSYM(vgaLinearBase) + RIVA_TEX_BLOCK_OFFSET(b)))',
            '#define RIVA_TEX_BLOCK_ADDRESS(b)   ((char *)((char *)ciuki_riva_texture_base() + RIVA_TEX_BLOCK_OFFSET(b)))')
    # CPU access: the upstream clip tests use || where && is meant (always true),
    # and the row address is unbounded. Fix the test, bound the access.
    glx = nv / 'riva_glx.c'
    text = glx.read_text()
    text, n = re.subn(r'\(x >= (\S+)\.x1 \|\| x < (\S+)\.x2\)\n(\s+)\|\| \(y >= (\S+)\.y1 \|\| y < (\S+)\.y2\)\)',
                      r'(x >= \1.x1 && x < \2.x2)\n\3&& (y >= \4.y1 && y < \5.y2))', text)
    if n != 6:
        raise ValueError(('CPU clip test patch count', n))
    pattern = re.compile(r'rowaddr = \(char \*\)GLXSYM\(vgaLinearBase\)\s+\+ GLXSYM\(rivaBufferOffset\)\[(RIVA_\w+)\]\s+'
                         r'\+ ([^;]+?) \* y;(.*?)ptr2\s+= \((CARD\d+)\s*\*\)rowaddr;', re.S)

    def bounded(match):
        bits = int(re.search(r'\d+', match.group(4)).group())
        return ('rowaddr = (char *)ciuki_riva_pixel(%s, %s, x, y, %d);%sptr2    = (%s*)rowaddr;'
                % (match.group(1), match.group(2), bits // 8, match.group(3), match.group(4)))
    text, n = pattern.subn(bounded, text)
    if n != 6:
        raise ValueError(('CPU row patch count', n))
    for old, count in (('return (ptr2[x]);', 5), ('ptr2[x] = pixel;', 2), ('ptr2[x] = depth;', 1)):
        pass
    text, n = re.subn(r'ptr2\[x\]', 'ptr2[0]', text)
    if n != 6:
        raise ValueError(('CPU index patch count', n))
    glx.write_text(text)
    patch_point_clip(nv / 'riva_prim.c')
    patch_get_tex_image(tree / 'mesa/src/teximage.c')
    patch_matrix_mask(tree / 'mesa/src/matrix.c')
    patch_texel_pairs(nv / 'riva_tex.c')


def patch_texel_pairs(tex):
    """fx-gpuhist round 28 (found by the WineD3D harness's sanitized tier; PATCHES.md round 28): RivaLoadTexels forces
    every load to even texels ("so the inner loop can go at 2 texels per transfer") and its UV_ARGB_LOOP/UV_RGB_LOOP read
    the second texel of each pair at column i + sinc. A level one texel wide (WineD3D's 1x1 dummy textures,
    wined3d_device_gl_create_dummy_textures, and the last level of a mipmap chain) has no second texel: the read went past
    Mesa's copy of the level (ASan heap-buffer-overflow in RivaTexSubImage, 2 bytes after a 4-byte GL_RGBA8 1x1 image).
    The utah-glx levent 2003-02-20 snapshot has the same loops. The column of the second fetch is now kept inside the
    level's power-of-two width (img->Width2): past it, the pair's second half repeats the first texel. The chip samples
    only the texel at offset 0 of a one-texel row, so the high half is padding it never reads (the destination layout is
    unchanged). Four counted fetches: NV3 and NV4 branches of both loops."""
    text = tex.read_text()
    text, nv3 = re.subn(r'ii = \(\(i \+ sinc\) >> TEX_FIX_SCALE\) \+ img->Border;',
                        'ii = (((i + sinc) >> TEX_FIX_SCALE) < (unsigned)img->Width2 ? ((i + sinc) >> TEX_FIX_SCALE) '
                        ': (i >> TEX_FIX_SCALE)) + img->Border;', text)
    text, nv4 = re.subn(r'ii = \(i \+ sinc\) ?\+ img->Border;',
                        'ii = ((i + sinc) < (unsigned)img->Width2 ? (i + sinc) : i) + img->Border;', text)
    if (nv3, nv4) != (2, 2):
        raise ValueError(('texel pair patch count', nv3, nv4))
    tex.write_text(text)


def patch_matrix_mask(matrix):
    """fx-gpuhist round 28 (found by the WineD3D harness's sanitized tier; PATCHES.md round 28): Mesa 3.2's matrix.c
    analyze_from_scratch builds its GLuint classification mask with `mask |= (1<<31)` when m[15] == 1.0F, an int shifted
    into its sign bit (C11 6.5.7p4, undefined), and the MASK_* classes it compares with carry the same bit through
    `#define ONE(x) (1<<(x+16))` (ONE(15)); UBSan's shift check stopped D3D7/8/9 at matrix.c:721. Mesa 7.11.2 and
    21.3.9 math/m_matrix.c keep the same expressions (lines 1070-1071/1130 and 1161-1162/1221), so there is no upstream
    fix to take; unsigned constants give the bits the GLuint mask already receives. The same change as the shared Mesa
    6.5.3 core's m_matrix.c (sdk/mesa-historical/build.py, third_party/mesa-6.5.3-historical/PATCHES.md item 50)."""
    replace(matrix, '   if (m[15] == 1.0F) mask |= (1<<31);', '   if (m[15] == 1.0F) mask |= (1u<<31);')
    replace(matrix, '#define ZERO(x) (1<<x)\n#define ONE(x)  (1<<(x+16))',
            '#define ZERO(x) (1u<<x)\n#define ONE(x)  (1u<<(x+16))')


def patch_get_tex_image(teximage):
    """fx-gpuhist round 28 (lead decision b; PATCHES.md round 28): gl_GetTexImage checks its type with gl_sizeof_type,
    which knows no GL 1.2 packed type, so glGetTexImage(GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV) raised GL_INVALID_ENUM
    although the pack path it calls (image.c gl_pack_rgba_span) packs every packed type. Later Mesa checks the type with
    the packed-type table (Mesa 6.2.1 teximage.c _mesa_GetTexImage, Mesa 7.11.2 texgetimage.c getteximage_error_check:
    `_mesa_sizeof_packed_type(type) <= 0` -> GL_INVALID_ENUM). A packed type with a format of another component count is
    GL_INVALID_OPERATION, as Mesa 3.2's own pack path for glReadPixels refuses it (readpix.c read_rgba_pixels:
    gl_is_legal_format_and_type) before gl_pixel_addr_in_image's assert(bytes_per_pixel > 0) could see it."""
    replace(teximage, '   if (gl_sizeof_type(type) <= 0) {\n      gl_error( ctx, GL_INVALID_ENUM, "glGetTexImage(type)" );',
            '   if (gl_sizeof_packed_type(type) <= 0) {\n      gl_error( ctx, GL_INVALID_ENUM, "glGetTexImage(type)" );')
    replace(teximage, '      gl_error( ctx, GL_INVALID_ENUM, "glGetTexImage(format)" );\n      return;\n   }\n',
            '      gl_error( ctx, GL_INVALID_ENUM, "glGetTexImage(format)" );\n      return;\n   }\n\n'
            '   if (!gl_is_legal_format_and_type(format, type)) { /* CiukiOS round 28: as readpix.c */\n'
            '      gl_error( ctx, GL_INVALID_OPERATION, "glGetTexImage(format or type)" );\n      return;\n   }\n')


def patch_point_clip(prim):
    """Round 20 (found by the windowed host test under AddressSanitizer): the four point functions
    (RivaPoints3D03, RivaAAPoints3D03, RivaPoints3D05, RivaAAPoints3D05) advance the clip rectangle pointer
    once per POINT inside the per-point loop, so with one clip rectangle every point after the first reads the
    memory behind the window's clip list (a garbage rectangle: wrong clipping in the lease session's static
    window, a heap over-read in a per-context window record). The clip rectangle has to advance once per
    rectangle: the outer loop does it, the inner increment goes. The line and triangle functions already do
    it that way."""
    text = prim.read_text()
    text, n = re.subn(r'(y \+ pointSize\);\n            /\*\n             \* Intersect (?:point|line) bounds with clip rect\.\n'
                      r'             \*/\n(?:            intersectRect\.[xy][12] = m(?:ax|in)\(pclipRect->[xy][12], boundRect\.[xy][12]\);\n){4})'
                      r'            pclipRect\+\+;\n', r'\1', text)
    if n != 4:
        raise ValueError(('point clip anchor count', n))
    old_loop = '    while (nclipRects--)\n    {\n        /*\n         * Iterate throught all points.'
    if text.count(old_loop) != 4:
        raise ValueError(('point loop anchor count', text.count(old_loop)))
    text = text.replace(old_loop, old_loop.replace('while (nclipRects--)', 'for (; nclipRects > 0; --nclipRects, ++pclipRect)'))
    prim.write_text(text)


def patch_server_layer(tree):
    # glx_clients.c clears GLX_MAX_CLIENTS + 1 entries of a GLX_MAX_CLIENTS array
    # (found by UBSan in the host harness): bound the loop to the array.
    replace(tree / 'servGL/serverglx/glx_clients.c', 'i < (GLX_MAX_CLIENTS + 1); i++', 'i < GLX_MAX_CLIENTS; i++')
    # Round 18 (decision 6): a GL driver under WGL runs inside the game process and must not install
    # a process signal handler (glxInitLogs hooks SIGSEGV to flush a log the module never writes, then
    # chains to the previous handler) nor write the missing /etc/glx.conf to the game's stderr (the
    # file does not exist on CiukiOS and every session start printed the message).
    replace(tree / 'servGL/serverglx/glxmesa.c', 'OldSignalHandler = signal(SIGSEGV,glxSignalHandler);',
            'OldSignalHandler = SIG_DFL; /* CiukiOS: no process signal handler under WGL */')
    replace(tree / 'servGL/serverglx/glx_config.c',
            '    fprintf(stderr,"Cannot open %s: %s\\n",filename,strerror(errno));\n    return CONFIG_NOTREAD;',
            '    return CONFIG_NOTREAD; /* CiukiOS: no /etc/glx.conf is the normal case; no message */')


GENERATED = HERE / 'generated'
DECODE_FILES = ('glxdecode.c', 'glxdecode.h', 'glxdecode_swapped.c', 'glxdecode_swapped.h')


def regenerate_decode(tree, gen):
    """Run the archive's own gendecode.tcl (needs tclsh); returns the output folder."""
    gen.mkdir(parents=True, exist_ok=True)
    for name in ('glxcommon.c', 'glxcommon.h', 'genGL.tcl'):
        (gen / name).write_bytes((tree / 'libGL' / name).read_bytes())
    (gen / 'gendecode.tcl').write_bytes((tree / 'servGL/serverglx/gendecode.tcl').read_bytes())
    subprocess.run(['tclsh', 'gendecode.tcl', 'genGL.tcl'], cwd=gen, check=True,
                   stdout=subprocess.DEVNULL)
    return gen


def generate_decode(tree, gen):
    """Stage the decoder sources without needing tclsh (round 15, decision 4).

    The committed output of gendecode.tcl is checked against GENERATED.json
    (and the inputs against the pinned archive), then copied next to the
    unchanged glxcommon sources; tests/host/test_gpuhist_utah.py regenerates
    with tclsh and compares byte for byte.
    """
    manifest = json.loads((GENERATED / 'GENERATED.json').read_text())
    gen.mkdir(parents=True, exist_ok=True)
    for name, path in (('gendecode.tcl', tree / 'servGL/serverglx/gendecode.tcl'),
                       ('genGL.tcl', tree / 'libGL/genGL.tcl'), ('glxcommon.c', tree / 'libGL/glxcommon.c'),
                       ('glxcommon.h', tree / 'libGL/glxcommon.h')):
        if hashlib.sha256(path.read_bytes()).hexdigest() != manifest['inputs'][name]:
            raise ValueError(('decoder generator input changed', name))
        (gen / name).write_bytes(path.read_bytes())
    for name in DECODE_FILES:
        data = (GENERATED / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != manifest['outputs'][name]:
            raise ValueError(('committed decoder output hash mismatch', name))
        (gen / name).write_bytes(data)


def includes(tree, out, gen):
    xs = tree / 'xc-headers/programs/Xserver'
    xf = xs / 'hw/xfree86'
    paths = [HERE, gen, tree / 'servGL/hwglx', tree / 'servGL/serverglx', tree / 'include', tree / 'mesa/include',
             xf / 'vga256/drivers/nv', xf / 'common_hw', xf / 'common', xf / 'os-support', xf / 'vga256/vga',
             xf / 'xaa', xf, xs / 'include', tree / 'xc-headers/include/fonts', tree / 'xc-headers/include',
             tree / 'servGL/hwglx/common', tree / 'mesa/src', out / 'shim',
             # pinned xorgproto/libX11 client headers (round 15, decision 1), never the host's
             XHEADERS / 'xorgproto-2024.1/include', XHEADERS / 'libX11-1.8.12/include',
             # the nv driver's own headers for the module's GL half (round 17: riva_gl.c); last, so
             # that no earlier resolution changes
             tree / 'servGL/hwglx/nv']
    flags = []
    for path in paths:
        flags += ['-I', str(path)]
    return flags


def base_flags(extra=()):
    return ['-m32', '-O2', '-fno-pic', '-fcommon', '-fno-stack-protector', '-std=gnu89', '-w', '-DMESA_PATCH',
            '-DMESA31', '-DGLXEXT', '-D__i386__', '-DTNT', '-DGLXCONF="/etc/glx.conf"', *extra]


def unit_jobs(tree, gen):
    """(object name, source) of every unit of the module, in link order."""
    jobs = [('m_' + name, tree / 'mesa/src' / (name + '.c')) for name in mesa_units(tree)]
    for name in SERVERGLX:
        source = tree / 'servGL/serverglx' / (name + '.c')
        jobs.append(('s_' + name, source if source.exists() else gen / (name + '.c')))
    jobs.append(('s_glxcommon', gen / 'glxcommon.c'))
    for name in NV_UNITS:
        jobs.append(('n_' + name, tree / 'servGL/hwglx/nv' / (name + '.c')))
    jobs.append(('ciuki_riva_glue', HERE / 'riva_glue.c'))
    jobs.append(('ciuki_riva_client', HERE / 'riva_client.c'))
    jobs.append(('ciuki_riva_wire', HERE / 'riva_wire.c'))
    # round 17: the module's GL half (the module-private XFree86 3.3 server emulation around the
    # unmodified GLX layer) and its cm_* boundary; the proc table is generated from the Mesa units
    jobs.append(('ciuki_riva_gl', HERE / 'riva_gl.c'))
    jobs.append(('ciuki_riva_module', HERE / 'riva_module.c'))
    # round 27: GL_ARB_vertex_buffer_object in client memory (CiukiOS addition, PATCHES.md round 27)
    jobs.append(('ciuki_riva_bufobj', HERE / 'riva_bufobj.c'))
    return jobs


# Units that need more than the shared include set: the DRM exchange adapter reads the kernel's
# abi.h (the private -I keeps the kernel's include root away from the 2001 sources).
UNIT_FLAGS = {'ciuki_riva_wire': ['-I', str(ROOT / 'src/kernel/include')],
              'ciuki_riva_module': ['-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/mesa')]}

# Public Mesa 3.2 entry points: every GL function the core defines (gl followed by an upper case
# letter; glX* belongs to the GLX layer). cm_get_proc's table is generated from the compiled units,
# so it lists exactly what the core has, extension entries included.
PROC_NAME = re.compile(r'gl(?!X)[A-Z][A-Za-z0-9]*')


def proc_names(defined, decoration=''):
    names = set()
    for symbol in defined:
        if decoration and not symbol.startswith(decoration):
            continue
        name = symbol[len(decoration):]
        if PROC_NAME.fullmatch(name):
            names.add(name)
    return sorted(names)


def proc_table_source(names):
    """C source of ciuki_utah_proc(): a sorted table searched by bisection (no libc beyond strcmp)."""
    lines = ['/* Generated by sdk/utah-historical/build.py proc_table_source: the Mesa 3.2 GL entry points. */',
             '#include <string.h>',
             'struct ciuki_utah_proc_entry { const char *name; void *address; };']
    lines += ['extern void %s();' % n for n in names]
    lines.append('static const struct ciuki_utah_proc_entry table[] = {')
    lines += ['    {"%s", (void *)%s},' % (n, n) for n in names]
    lines += ['};',
              'void *ciuki_utah_proc(const char *name)',
              '{',
              '    unsigned low = 0, high = sizeof(table) / sizeof(table[0]);',
              '    while (low < high) {',
              '        unsigned mid = low + (high - low) / 2;',
              '        int order = strcmp(name, table[mid].name);',
              '        if (!order) return table[mid].address;',
              '        if (order < 0) high = mid; else low = mid + 1;',
              '    }',
              '    return 0;',
              '}', '']
    return '\n'.join(lines)


def write_proc_table(gen, defined, decoration=''):
    """Writes gen/riva_procs.c for the symbols the compiled units define; returns (path, names)."""
    names = proc_names(defined, decoration)
    path = gen / 'riva_procs.c'
    path.write_text(proc_table_source(names))
    return path, names


def compile_all(out, tree, *, extra_flags=(), cc='clang'):
    """Compile every unit of the closure candidates; returns name -> object."""
    gen = out / 'gen'
    generate_decode(tree, gen)
    flags = base_flags(extra_flags) + includes(tree, out, gen)
    objects = {}
    obj_dir = out / 'obj'
    obj_dir.mkdir(exist_ok=True)
    for name, source in unit_jobs(tree, gen):
        obj = obj_dir / (name + '.o')
        subprocess.run([cc, *flags, *UNIT_FLAGS.get(name, []), '-c', str(source), '-o', str(obj)], check=True)
        objects[name] = obj
    defined = set()
    for obj in objects.values():
        defined |= functions(obj)
    source, _ = write_proc_table(gen, defined)
    obj = obj_dir / 'ciuki_riva_procs.o'
    subprocess.run([cc, *flags, '-c', str(source), '-o', str(obj)], check=True)
    objects['ciuki_riva_procs'] = obj
    return objects


def functions(obj):
    """Global functions (text symbols) an object defines; data such as glContexts stays out."""
    out = set()
    for line in subprocess.check_output(['nm', str(obj)], text=True).splitlines():
        field = line.split()
        if len(field) == 3 and field[1] in 'TW':
            out.add(field[2])
    return out


def symbols(obj):
    defined, undefined = set(), set()
    for line in subprocess.check_output(['nm', str(obj)], text=True).splitlines():
        field = line.split()
        if len(field) == 3 and field[1] in 'TDBCRWV':
            defined.add(field[2])
        elif len(field) == 2 and field[0] == 'U':
            undefined.add(field[1])
    return defined, undefined


def closure(objects, roots):
    info = {name: symbols(obj) for name, obj in objects.items()}
    owner = {}
    for name, (defined, _) in info.items():
        for symbol in defined:
            owner.setdefault(symbol, name)
    chosen, pending, external = set(roots), list(roots), set()
    while pending:
        for symbol in info[pending.pop()][1]:
            if symbol in owner:
                if owner[symbol] not in chosen:
                    chosen.add(owner[symbol])
                    pending.append(owner[symbol])
            else:
                external.add(symbol)
    return sorted(chosen), sorted(external)


def build(out, *, extra_flags=(), cc='clang'):
    """Extract, patch, compile every unit, report the externals (libc only)."""
    out = out.resolve()
    tree = extract(out)
    patch_build_copy(tree)
    patch_server_layer(tree)
    objects = compile_all(out, tree, extra_flags=extra_flags, cc=cc)
    # Every unit of the selected configuration is part of the module (no
    # dead-section or closure pruning); the closure only reports externals.
    chosen, external = closure(objects, sorted(objects))
    unexpected = sorted(s for s in set(external) - LIBC
                        if not s.startswith(('__asan', '___asan', '__ubsan', '__sanitizer')))
    if unexpected:
        raise ValueError(('unresolved Utah-GLX externals', unexpected))
    return {'tree': tree, 'objects': [objects[name] for name in chosen], 'names': chosen,
            'external': external, 'units': sorted(objects)}



# ---- fx-gpuhist round 25: the Riva 128 module on the host, for the WineD3D harness ----
# tests/host/win32/d3d9 (module_family.py, fx-i740 round 7) runs Wine's Direct3D over the production opengl32,
# which loads the family's module through its host hooks (sdk/win32/opengl32/module.c gl_test_module_*) instead
# of LoadLibraryA. The units are build()'s, the ones tests/host/test_riva_module.py links (the whole Utah-GLX
# closure: Mesa 3.2, the server GLX layer, the nv units, riva_glue.c, the client library, riva_gl.c and the cm_*
# boundary riva_module.c), packaged as one relocatable object whose only global definitions are the cm_*
# boundary, as sdk/mesa-historical/i740/build.py build_host_module packages the i740's. The closure is 32-bit
# code (base_flags: -m32, the 3.3 server records), so the object is i386 and the harness that links it is the
# i386 one (module_family.py 'arch': 'i386').
HOST_MODULE = 'ciukigl-riva128-host.o'


def host_sanitizer_flags(sanitize=None):
    """The harness tier: None (no sanitizer), 'undefined' (UBSan) or 'address' (ASan and UBSan). As
    tests/host/test_riva_module.py: pointer-overflow is off for the closure (xsmesa2.c:204 offsets the NULL
    GLXImage.data the nv spans never dereference) and function is off (Mesa 3.2's GLenum is an enum type, the
    dispatch calls through unsigned prototypes). ASan's section-based globals registration does not survive a
    relocatable link and a symbol rename (fx-i740 round 7); the array registration does."""
    common = ['-fno-sanitize=pointer-overflow,function', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
    if sanitize == 'undefined':
        return ['-fsanitize=undefined', *common]
    if sanitize:
        return ['-fsanitize=address,undefined', *common, '-fno-sanitize-address-globals-dead-stripping']
    return []


def build_host_module(out, sanitize=None, jobs=2):
    """out/ciukigl-riva128-host.o (and out/exports.txt); returns its path. out must not exist. jobs is accepted
    for the module_family.py interface; the units compile one at a time."""
    del jobs
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    result = build(out, extra_flags=['-ffunction-sections', '-fdata-sections', *host_sanitizer_flags(sanitize)])
    names = sorted(n for obj in result['objects'] for n in symbols(obj)[0] if n.startswith('cm_'))
    keep = out / 'exports.txt'
    keep.write_text(''.join(n + '\n' for n in names))
    module, staging = out / HOST_MODULE, out / (HOST_MODULE + '.new')
    # GNU ld: -d gives the closure's -fcommon symbols their storage, so that they can be made local.
    subprocess.run(['ld', '-r', '-m', 'elf_i386', '-d', '-o', str(staging), *map(str, result['objects'])], check=True)
    subprocess.run(['llvm-objcopy', '--keep-global-symbols=' + str(keep), str(staging)], check=True)
    staging.replace(module)
    return module


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument('out', type=Path)
    result = build(parser.parse_args().out)
    print(json.dumps({'objects': result['names'], 'external': result['external']}, indent=1))
