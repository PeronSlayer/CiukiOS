#!/usr/bin/env python3
"""Private historical driver/core recovery gate; no image or runtime admission.

Compile every upstream driver unit against its matching Mesa 6.5.3 headers.
The probes/loader shims replace, rather than duplicate, their included .c
units. Complete host modules retain every section, isolate the matching core
and reuse the shared DRI services. Target/WGL, kernel transport and admission
remain separate gates. Never execute an i386 target or change ASAN_OPTIONS.
"""
from pathlib import Path
import hashlib
import re
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
VENDOR = ROOT / 'third_party/mesa-6.5.3-historical'
ARCHIVE_SHA256 = '4818e4bad10155dcf0507c5290aec38e21aa029a260fd272754baddf23a06caf'


def extract(out):
    archive = VENDOR / 'MesaLib-6.5.3.tar.gz'
    if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
        raise ValueError('historical Mesa archive hash mismatch')
    with tarfile.open(archive) as source:
        for member in source.getmembers():
            if member.isfile() and member.name.startswith(
                    ('Mesa-6.5.3/include/', 'Mesa-6.5.3/src/mesa/')):
                # This is a pinned archive, but never allow an extraction escape.
                path = out / member.name
                if not path.resolve().is_relative_to(out.resolve()):
                    raise ValueError('unsafe archive path')
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(source.extractfile(member).read())
    return out / 'Mesa-6.5.3'


def driver_sources(mesa, family):
    directory = mesa / 'src/mesa/drivers/dri' / family
    make = (directory / 'Makefile').read_text().replace('\\\n', ' ')
    match = re.search(r'^DRIVER_SOURCES\s*=\s*(.*)$', make, re.M)
    if not match:
        raise ValueError('missing upstream driver source list')
    return [directory / name for name in match[1].split()]


def flags(mesa):
    result = ['-std=gnu99', '-D_GNU_SOURCE', '-DIN_DRI_DRIVER', '-O1', '-g',
              '-ffunction-sections', '-fdata-sections', '-fno-strict-aliasing',
              '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
              '-fno-omit-frame-pointer', '-Wno-constant-logical-operand',
              '-Wno-incompatible-pointer-types-discards-qualifiers',
              '-Wno-pointer-sign', '-Wno-int-to-pointer-cast']
    for path in (mesa / 'include', mesa / 'src/mesa', mesa / 'src/mesa/main',
                 mesa / 'src/mesa/math', mesa / 'src/mesa/glapi',
                 mesa / 'src/mesa/shader', mesa / 'src/mesa/shader/grammar',
                 mesa / 'src/mesa/shader/slang', mesa / 'src/mesa/drivers/dri/common',
                 ROOT / 'third_party/libdrm-headers', HERE):
        result += ['-I', str(path)]
    return result


def make_sources(path, variable):
    """Expand upstream's source-only make lists without invoking a build."""
    data = path.read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^([\w-]+)[ \t]*=[ \t]*(.*?)[ \t]*$', data, re.M))

    def expand(name, parents=()):
        if name in parents or name not in values:
            raise ValueError(('invalid source-list dependency', name, parents))
        value = re.sub(r'\$\(([^)]+)\)',
                       lambda m: expand(m[1], (*parents, name)), values[name])
        return value

    names = expand(variable).split()
    if len(names) != len(set(names)):
        raise ValueError(('duplicate source-list member', variable))
    return [path.parent / name for name in names]


def core_sources(mesa):
    return make_sources(mesa / 'src/mesa/sources', 'CORE_SOURCES')


def common_sources(mesa):
    return make_sources(mesa / 'src/mesa/drivers/dri/Makefile.template',
                        'COMMON_SOURCES')


def build_core(out, mesa, *, cflags=None, env=None):
    """Matching complete C core and DRI utilities, never another Mesa ABI."""
    objects = []
    core = core_sources(mesa)
    common = common_sources(mesa)
    for index, source in enumerate(core + common):
        # COMMON_SOURCES paths are relative to the family Makefile directory.
        extra = ['-UIN_DRI_DRIVER'] if source in core else []
        if source in common:
            source = mesa / 'src/mesa/drivers/dri/s3v' / source.relative_to(
                mesa / 'src/mesa/drivers/dri')
        obj = out / f'core-{index}.o'
        subprocess.run(['clang', *(flags(mesa) if cflags is None else cflags), *extra,
                        '-c', str(source), '-o', str(obj)], check=True, env=env)
        objects.append(obj)
    archive = out / 'core.a'
    subprocess.run(['ar', 'rcs', str(archive), *map(str, objects)], check=True)
    return archive, len(objects)


def build_platform(out, mesa, *, cflags=None, env=None):
    obj = out / 'dri-platform.o'
    subprocess.run(['clang', *(flags(mesa) if cflags is None else cflags), '-DCIUKI_MESA_DRI6',
                    '-idirafter', str(ROOT / 'src/kernel/include'),
                    '-c', str(ROOT / 'sdk/mesa/dri_platform.c'), '-o', str(obj)], check=True, env=env)
    return obj


def build_utilities(out, mesa, *, cflags=None, env=None):
    base = ROOT / ('third_party/historical-dri1-ddx/s3v/upstream/xc/programs/'
                   'Xserver/hw/xfree86/os-support/linux/drm')
    objects = []
    for name, blob in (('xf86drmHash.c', '1f1a05b3ac978e16ac48a52a7afd79b75bbe41f9'),
                       ('xf86drmRandom.c', '9e1e9ee2c34940a9f85a9b39c1cf7352ec855519')):
        data = (base / name).read_bytes()
        if hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest() != blob:
            raise ValueError(('libdrm utility source changed', name))
        source = out / name
        if name == 'xf86drmHash.c':
            text = data.decode()
            patches = [
                ('\tHASH_RANDOM_INIT(37);', '\tHASH_RANDOM_INIT(37);\n'
                 '\tif (!state) return HASH_SIZE;'),
                ('\tfor (i = 0; i < 256; i++) scatter[i] = HASH_RANDOM;',
                 '\tfor (i = 0; i < 256; i++) scatter[i] = HASH_RANDOM;\n'
                 '\tdrmRandomDestroy(state);'),
                ('    table->magic    = HASH_MAGIC;',
                 '    if (HashHash(0) == HASH_SIZE) { HASH_FREE(table); return NULL; }\n'
                 '    table->magic    = HASH_MAGIC;'),
                ('++table->p0, table->p1 = table->buckets[table->p0]',
                 '++table->p0, table->p1 = table->p0 < HASH_SIZE ? table->buckets[table->p0] : NULL'),
            ]
            for old, new in patches:
                if text.count(old) != 1:
                    raise ValueError(('libdrm utility patch source changed', old))
                text = text.replace(old, new)
            source.write_text(text)
        else:
            source.write_bytes(data)
        obj = out / (name + '.o')
        subprocess.run(['clang', *(flags(mesa) if cflags is None else cflags),
                        '-c', str(source), '-o', str(obj)], check=True, env=env)
        objects.append(obj)
    obj = out / 'libdrm-util.o'
    subprocess.run(['clang', *(flags(mesa) if cflags is None else cflags),
                    '-c', str(HERE / 'libdrm_util.c'),
                    '-o', str(obj)], check=True, env=env)
    objects.append(obj)
    archive = out / 'libdrm-utilities.a'
    subprocess.run(['ar', 'rcs', str(archive), *map(str, objects)], check=True)
    return archive


def strong_symbols(path):
    symbols = set()
    for line in subprocess.check_output(['nm', '-g', '--defined-only', str(path)], text=True).splitlines():
        fields = line.split()
        if len(fields) != 3 or fields[1] in ('W', 'V'):
            continue
        name = fields[2]
        if fields[1] == 'C' and name == '___asan_globals_registered':
            continue
        if name in symbols:
            raise ValueError(('duplicate external definition', path, name))
        symbols.add(name)
    return symbols


def comdat_symbols(path):
    """ELF group signatures are independent of nm's external definitions."""
    listing = subprocess.check_output(
        ['readelf', '--section-groups', '--wide', str(path)], text=True)
    return set(re.findall(r"COMDAT group section \[.*?\].*?\[(.*?)\] contains", listing))


def isolate_coff_constants(path, unit):
    """COFF's compiler-generated FP/string literals have external COMDAT keys.

    Give each unit's literal its own identity before the normal duplicate
    check. Rename its relocations too; never ignore a duplicate function or
    variable and never let different family libraries share COMDAT keys.
    """
    names = strong_symbols(path)
    literals = sorted(s for s in names if re.fullmatch(r'__real@[0-9a-f]+|\?\?_C@.+', s))
    if literals:
        subprocess.run(['llvm-objcopy', *('--redefine-sym=' + s +
            '=_gpuhist_const_' + unit + '_' + s for s in literals), str(path)], check=True)


def whole_module(out, family, driver, core, platform, utilities):
    """Keep every section, resolve private ABI, isolate the entire old core."""
    for path in (driver, core, platform, utilities):
        strong_symbols(path)
    obj = out / (family + '-whole.o')
    subprocess.run(['ld', '-r', '--whole-archive', str(driver), str(core), str(utilities),
                    '--no-whole-archive', str(platform), '-o', str(obj)], check=True)
    # Common DRI utilities refer back to the already-namespaced driver API.
    subprocess.run(['objcopy', '--redefine-syms=' + str(out / (family + '-symbols.txt')),
                    str(obj)], check=True)
    symbols = strong_symbols(obj)
    mapping = out / (family + '-whole-symbols.txt')
    mapping.write_text(''.join(f'{s} gpuhist_{family}_{s}\n' for s in sorted(symbols)
                               if not s.startswith('gpuhist_')))
    subprocess.run(['objcopy', '--redefine-syms=' + str(mapping), str(obj)], check=True)
    # ASan gives private globals/string records local COMDAT signatures
    # derived from the original source path. Both cores come from the same
    # files, so external-symbol isolation alone leaves equal group keys.
    # Keep instrumentation and every record; isolate the remaining local
    # signatures as well (LLVM LangRef COMDAT / binutils redefine-syms).
    groups = out / (family + '-comdat-symbols.txt')
    groups.write_text(''.join(f'{s} gpuhist_{family}_comdat_{s}\n'
        for s in sorted(comdat_symbols(obj)) if not s.startswith('gpuhist_')))
    subprocess.run(['objcopy', '--redefine-syms=' + str(groups), str(obj)], check=True)
    undefined = {line.split()[-1] for line in subprocess.check_output(
        ['nm', '-u', str(obj)], text=True).splitlines() if line.split()}
    # Full matching Mesa core/loader closure must never rely on libGL or on
    # --gc-sections concealing an unimplemented old private entry point.
    missing = sorted(s for s in undefined if s.startswith(
        ('_mesa_', '_tnl_', '_vbo_', '_swrast_', '_swsetup_', '_glapi_',
         'dri', '__dri', 'drm', 's3v', 'trident', 'gpuhist_')))
    if missing:
        raise ValueError(('unresolved historical private ABI', family, missing))
    (out / (family + '-undefined.txt')).write_text('\n'.join(sorted(undefined)) + '\n')
    return obj


def patch_build_copy(mesa):
    """Checked C/transport/lifetime glue; vendor originals stay byte-identical."""
    # CARD32 is the only Xlib declaration used by this state unit. Supply
    # its exact wire width without importing a host Xlib private header.
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_state.c'
    data = path.read_text()
    if data.count('#include <X11/Xlibint.h>') != 1:
        raise ValueError('s3v unused Xlib include source changed')
    path.write_text(data.replace('#include <X11/Xlibint.h>',
                                 '#include <stdint.h>\ntypedef uint32_t CARD32;'))
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_tritmp.h'
    data = path.read_text()
    # Colour deltas may be negative: multiplication preserves the intended
    # signed result without C's undefined negative left shift. Packed high
    # halves are unsigned bit operations, including alpha >= 128.
    data, deltas = re.subn(r'\(\((col\[2\]\[\d\] - col\[0\]\[\d\])\) << 7\)',
                          r'((\1) * 128)', data)
    data, packed = re.subn(r'\b(ctmp[234]?|[argb]x) << 16',
                          r'(unsigned int)\1 << 16', data)
    data, flat = re.subn(r'\(\(col\[0\]\[(\d)\]\) << 23\)',
                        r'((unsigned int)col[0][\1] << 23)', data)
    if (deltas, packed, flat) != (4, 8, 4):
        raise ValueError(('s3v portable shift patch changed', deltas, packed, flat))
    # fx-gpuhist round 28 (PATCHES.md item 51): SET_UVWD rounds the texture base down to whole texels, so basev (and
    # baseu) can be -1 when it scales them to the 16.16 base registers with `<< (16 - WidthLog2)`; the sanitized
    # WineD3D tier stopped there. Multiplication by the same power of two gives the two's-complement value the
    # register receives, as for the colour deltas above.
    data, bases = re.subn(r'(rbase[uv]) = \((base[uv])\) << \(16 - t->globj->Image\[0\]\[0\]->WidthLog2\);',
                          r'\1 = (\2) * (1 << (16 - t->globj->Image[0][0]->WidthLog2));', data)
    if bases != 2:
        raise ValueError(('s3v texture base shift source changed', bases))
    path.write_text(data)
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_regs.h'
    data = path.read_text()
    if data.count('(0x1 << 31)') != 1:
        raise ValueError('s3v command bit source changed')
    path.write_text(data.replace('(0x1 << 31)', '(0x1u << 31)'))
    # Spans moved from the context's swrast table to each driRenderbuffer;
    # s3v_xmesa.c already calls s3vSetSpanFunctions for every attachment.
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_context.c'
    data = path.read_text()
    if data.count('s3vInitSpanFuncs( ctx );') != 1:
        raise ValueError('s3v stale span initializer source changed')
    path.write_text(data.replace('s3vInitSpanFuncs( ctx );',
                                '/* Spans initialized per renderbuffer in s3v_xmesa.c. */'))
    # Restore ownership of the screen's allocated region descriptors. The
    # upstream unmap loop is disabled (no mappings were made there), but the
    # array itself is still allocated and must be released on every exit.
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_screen.c'
    data = path.read_text()
    marker = '   DEBUG(("sPriv->fd = %i\\nvDRIPriv->dmaBufHandle = %x\\n",'
    if data.count(marker) != 1 or data.count('      return GL_FALSE; \n') != 1:
        raise ValueError('s3v screen allocation source changed')
    data = data.replace(marker, '   if (!s3vScreen->regions) {\n'
                        '      FREE(s3vScreen);\n      return NULL;\n   }\n' + marker)
    data = data.replace('      return GL_FALSE; \n',
                        '      FREE(s3vScreen->regions);\n'
                        '      FREE(s3vScreen);\n      return NULL;\n')
    tail = '\tif (s3vScreen)\n\t    FREE(s3vScreen);'
    if data.count(tail) != 1:
        raise ValueError('s3v screen destruction source changed')
    path.write_text(data.replace(tail, '   if (s3vScreen) {\n'
                                '      FREE(s3vScreen->regions);\n'
                                '      FREE(s3vScreen);\n   }\n'
                                '   sPriv->private = NULL;'))
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_xmesa.c'
    data = path.read_text()
    marker = '      _mesa_free(vmesa);'
    if data.count(marker) != 1:
        raise ValueError('s3v context teardown source changed')
    path.write_text(data.replace(marker, '      mmDestroy(vmesa->texHeap);\n' + marker))
    path = mesa / 'src/mesa/drivers/dri/trident/trident_context.c'
    data = path.read_text()
    marker = '      /* free the Mesa context */'
    if data.count(marker) != 1:
        raise ValueError('Trident context teardown source changed')
    path.write_text(data.replace(marker, '      tridentFreeVB(tmesa->glCtx);\n\n' + marker))
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_vb.c'
    data = path.read_text()
    marker = '\t vmesa->vertex_stride_shift = 6 /* 4 */; /* FIXME - only one vertex setup */'
    if data.count(marker) != 1:
        raise ValueError('s3v vertex-stride source changed')
    data = data.replace(marker, '')
    marker = '   vmesa->verts = (char *)ALIGN_MALLOC(size * 4 * 16, 32);'
    if data.count(marker) != 1:
        raise ValueError('s3v vertex allocation source changed')
    path.write_text(data.replace(marker, marker + '\n   vmesa->vertex_stride_shift = 6;'))
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_tex.c'
    data = path.read_text()
    if data.count('#include "teximage.h"') != 1:
        raise ValueError('s3v texture header source changed')
    data = data.replace('#include "teximage.h"', '#include "teximage.h"\n#include "texobj.h"')
    marker = '\t}\n}\n\nstatic GLboolean s3vIsTextureResident'
    if data.count(marker) != 1:
        raise ValueError('s3v texture deletion source changed')
    path.write_text(data.replace(marker, '\t}\n'
                                '   _mesa_delete_texture_object(ctx, tObj);\n}\n\n'
                                'static GLboolean s3vIsTextureResident'))
    path = mesa / 'src/mesa/drivers/dri/trident/trident_context.h'
    data = path.read_text()
    original = '''static inline void MMIO_OUT32(unsigned char *base, unsigned int offset,
                              unsigned int val)
{
    unsigned int *addr = (unsigned int *)(base + offset);
    *addr = val;
}

static inline unsigned int MMIO_IN32(unsigned char *base, unsigned int offset)
{
    unsigned int *addr = (unsigned int *)(base + offset);
    return *addr;
}'''
    replacement = '''/* Private recovery transport: base is an opaque capture, never MMIO. */
extern void gpuhist_trident_write(unsigned char *, unsigned int, unsigned int);
extern unsigned int gpuhist_trident_read(unsigned char *, unsigned int);
#define MMIO_OUT32(base, offset, value) gpuhist_trident_write(base, offset, value)
#define MMIO_IN32(base, offset) gpuhist_trident_read(base, offset)'''
    if data.count(original) != 1:
        raise ValueError('Trident MMIO helper source changed')
    data = data.replace(original, replacement)
    original8 = ('#define MMIO_OUT8(base, offset, val) *((base) + (offset)) = (val)\n'
                 '#define MMIO_IN8(base, offset) *((base) + (offset))')
    replacement8 = ('extern void gpuhist_trident_write8(unsigned char *, unsigned int, unsigned int);\n'
                    'extern unsigned int gpuhist_trident_read8(unsigned char *, unsigned int);\n'
                    '#define MMIO_OUT8(base, offset, value) gpuhist_trident_write8(base, offset, value)\n'
                    '#define MMIO_IN8(base, offset) gpuhist_trident_read8(base, offset)')
    if data.count(original8) != 1:
        raise ValueError('Trident byte MMIO helper source changed')
    path.write_text(data.replace(original8, replacement8))
    patch_s3v_transport(mesa)
    patch_s3v_clear(mesa)
    patch_s3v_draw_buffer(mesa)
    patch_s3v_crossed_edges(mesa)
    patch_s3v_texture_formats(mesa)
    patch_s3v_extensions(mesa)
    patch_s3v_vertex_stride(mesa)
    patch_failure_paths(mesa)
    patch_drawable_lifetime(mesa)
    patch_trident_renderer(mesa)


def patch_trident_renderer(mesa):
    """Owner-authorized CiukiOS renderer additions, never vendor edits."""
    path = mesa / 'src/mesa/swrast_setup/ss_context.c'
    data = path.read_text()
    old = '#define SWOffset(MEMBER) (((char *)&(SWZ->MEMBER)) - ((char *)SWZ))'
    assert data.count(old) == 1
    path.write_text(data.replace(old, '#include <stddef.h>\n'
        '#define SWOffset(MEMBER) offsetof(SWvertex, MEMBER)'))
    path = mesa / 'src/mesa/swrast/s_blend.c'
    data = path.read_text()
    old = '((divtemp << 8) + divtemp + 256)'
    assert data.count(old) == 1
    # Input magnitude is at most 255*255. Multiplication fits signed GLint
    # and retains the original negative-channel rounding without shift UB.
    path.write_text(data.replace(old, '((divtemp * 256) + divtemp + 256)'))
    path = mesa / 'src/mesa/drivers/dri/trident/trident_tris.c'
    data = path.read_text()
    marker = '#include "trident_context.h"'
    assert data.count(marker) == 1
    data = data.replace(marker, marker + '\n#include "trident_render.h"\n'
        '#include "trident_span.h"\n'
        'static void gpuhist_trident_application_triangle(tridentContextPtr,\n'
        ' const tridentVertex *, const tridentVertex *, const tridentVertex *);\n'
        'static void gpuhist_trident_application_quad(tridentContextPtr,\n'
        ' const tridentVertex *, const tridentVertex *, const tridentVertex *,\n'
        ' const tridentVertex *);\n'
        'static void gpuhist_trident_application_point(tridentContextPtr, const tridentVertex *);\n'
        'static void gpuhist_trident_application_line(tridentContextPtr,\n'
        ' const tridentVertex *, const tridentVertex *);\n'
        'static void gpuhist_trident_hook_strips(void (**)(GLcontext *, GLuint, GLuint, GLuint),\n'
        ' void (**)(GLcontext *, GLuint, GLuint, GLuint));')
    # fx-tridentxp round 3: upstream's empty point and line slots carry the XP engine's vendor words
    for name, args, call in (('point', '\t\t\t     const tridentVertex *v0 )',
                              'gpuhist_trident_application_point(tmesa, v0);'),
                             ('line', '\t\t\t     const tridentVertex *v1 )',
                              'gpuhist_trident_application_line(tmesa, v0, v1);')):
        marker = (args + '\n{\n   unsigned char *MMIO = tmesa->tridentScreen->mmio.map;\n'
                  '   (void) MMIO;\n}')
        assert data.count(marker) == 1, 'original empty Trident %s changed' % name
        data = data.replace(marker, args + '\n{\n   ' + call + '\n}')
    marker = ('\t\t\t\t const tridentVertex *v2 )\n{\n}')
    assert data.count(marker) == 1, 'original empty Trident triangle changed'
    data = data.replace(marker, marker[:-1] +
        '   gpuhist_trident_application_triangle(tmesa, v0, v1, v2);\n}')
    start = data.index('   GLuint vertsize = tmesa->vertex_size;',
                       data.index('static INLINE void trident_draw_quad('))
    stop = data.index('\n/***********************************************************************\n'
                      ' *                    Rasterization fallback helpers', start)
    data = data[:start] + ('   gpuhist_trident_application_quad(tmesa, v0, v1, v2, v3);\n}\n' +
                          data[stop:])
    marker = '   if ( tmesa->new_state )'
    assert data.count(marker) == 1
    data = data.replace(marker, '   gpuhist_trident_select_pipeline(ctx);\n\n' + marker)
    # fx-tridentxp round 5 (PATCHES.md "Round 17e"): Mesa's render stage breaks strips and fans into triangles before
    # the CiukiOS slots; the hardware render table's strip and fan entries become CiukiOS wrappers that send them as the
    # engines' strip records (trident_probe.c gpuhist_trident_render_strip), upstream's per-triangle path otherwise.
    old = ('         tnl->Driver.Render.PrimTabVerts = trident_render_tab_verts;\n')
    assert data.count(old) == 1
    # fx-tridentxp round 6 (PATCHES.md "Round 17f"): the element table's strip and fan entries too (glDrawElements).
    data = data.replace(old, '         gpuhist_trident_hook_strips(trident_render_tab_verts, trident_render_tab_elts);\n' + old)
    # fx-tridentxp round 4 (PATCHES.md "Round 17d"): stippled lines are drawn by the engines (Blade style line,
    # XP 0x2c8c), so DD_LINE_STIPPLE no longer forces upstream's software line slot; upstream's empty
    # tridentResetLineStipple records the GL pattern restart that the next stippled line programs.
    old = '#define LINE_FALLBACK (DD_LINE_STIPPLE|DD_LINE_SMOOTH)'
    assert data.count(old) == 1
    data = data.replace(old, '#define LINE_FALLBACK (DD_LINE_SMOOTH)')
    old = ('   tridentContextPtr tmesa = TRIDENT_CONTEXT(ctx);\n   (void) tmesa;\n\n'
           '   /* Reset the hardware stipple counter.\n    */\n}')
    assert data.count(old) == 1
    data = data.replace(old, '   tridentContextPtr tmesa = TRIDENT_CONTEXT(ctx);\n\n'
                        '   /* Reset the hardware stipple counter: the next stippled line restarts it. */\n'
                        '   tmesa->gpuhist_line_continue = 0;\n}')
    path.write_text(data)
    # The shared template initializes format/size, never stride. Its tiny
    # emitter packs four DWORDs contiguously (and ignores its stride arg).
    # Larger formats use the original 64-byte allocation's padded slots.
    path = mesa / 'src/mesa/drivers/dri/trident/trident_vb.c'
    data = path.read_text()
    old = ('      tmesa->vertex_size = setup_tab[ind].vertex_size;\n'
           '      tmesa->vertex_stride_shift = setup_tab[ind].vertex_stride_shift;')
    assert data.count(old) == 1
    data = data.replace(old, '')
    marker = '   if (setup_tab[ind].vertex_format != tmesa->vertex_format) {'
    assert data.count(marker) == 1
    data = data.replace(marker,
        '   tmesa->vertex_size = setup_tab[ind].vertex_size;\n'
        '   tmesa->vertex_stride_shift = setup_tab[ind].vertex_size == 4 ? 4 : 6;\n' + marker)
    # fx-tridentxp round 9 (lead decision 3, PATCHES.md "Round 17i"): texture unit 1 enabled alone is the engine's
    # first stage, as the XP ICD programs it (T0,disable,T1 captures) and as Mesa 6.5.3's own mga driver does it
    # (mgavb.c mgaChooseVertexState: TEX0 bit when unit 1 alone is on; mga_texstate.c mgaUpdateTextureState:
    # tmu_source[0] = 1, "If only OpenGL TEXTURE1 is enabled, then the hardware TEXTURE0 must be used"). Upstream
    # Trident emitted no coordinates for unit 1 alone (TEX0 only with unit 0 on).
    old = ('   if (ctx->Texture.Unit[0]._ReallyEnabled) {\n'
           '      ind |= TRIDENT_TEX0_BIT;\n'
           '      if (ctx->Texture.Unit[1]._ReallyEnabled) {\n'
           '\t ind |= TRIDENT_TEX1_BIT;\n'
           '      }\n'
           '   }\n')
    assert data.count(old) == 1
    data = data.replace(old, old[:-1] +
        '\n   else if (ctx->Texture.Unit[1]._ReallyEnabled)\n'
        '      ind |= TRIDENT_TEX0_BIT;\n'
        '   tmesa->tmu_source[0] = !ctx->Texture.Unit[0]._ReallyEnabled && ctx->Texture.Unit[1]._ReallyEnabled;\n'
        '   tmesa->tmu_source[1] = 1;\n')
    path.write_text(data)
    path = mesa / 'src/mesa/drivers/dri/trident/trident_context.h'
    data = path.read_text()
    # fx-tridentxp round 3 (PATCHES.md "Round 17c"): tridentChooseVertexState reads ctx->Fog.Enabled (the fog
    # emit format), but upstream never re-runs it on a fog change; invalidate on _NEW_FOG as well.
    old = '#define _TRIDENT_NEW_VERTEX (_NEW_TEXTURE |\t\t\\\n'
    assert data.count(old) == 1
    data = data.replace(old, '#define _TRIDENT_NEW_VERTEX (_NEW_TEXTURE | _NEW_FOG |\t\\\n')
    marker = 'struct trident_context {'
    assert data.count(marker) == 1
    path.write_text(data.replace(marker, '#include "trident_span.h"\n' + marker +
        '\n    struct gpuhist_trident_cpu_access gpuhist_cpu;'
        '\n    struct gpuhist_trident_textures gpuhist_tex;'
        '\n    unsigned gpuhist_line_continue;      /* round 4: 0 = the next stippled line restarts the pattern */'
        '\n    unsigned gpuhist_stipple_valid, gpuhist_stipple_flushes; /* round 4: XP table loaded in this submission */'
        '\n    GLuint gpuhist_stipple_rows[32];'
        '\n    unsigned gpuhist_xptex_valid, gpuhist_xptex_flushes; /* round 6: XP texture blocks sent in this submission */'
        '\n    unsigned gpuhist_xptex_words[104];'))
    path = mesa / 'src/mesa/drivers/dri/trident/trident_context.c'
    data = path.read_text()
    # The four upstream attachment sites are still allocated by Mesa, with
    # failure checks applied above. Restore each disabled callback binding.
    for name in ('frontRb', 'backRb', 'depthRb'):
        old = '         /*\n         tridentSetSpanFunctions(' + name + ', mesaVis);\n         */'
        assert data.count(old) == (2 if name == 'depthRb' else 1)
        data = data.replace(old, '         gpuhist_trident_span_functions(' + name + ', mesaVis);')
    for bits, cpp in ((16, 2), (24, 4)):
        old = 'driNewRenderbuffer(GL_DEPTH_COMPONENT' + str(bits) + ', NULL, screen->cpp,'
        assert data.count(old) == 1
        data = data.replace(old, old.replace('screen->cpp', str(cpp)))
    marker = '   tridentDDInitStateFuncs( ctx );'
    assert data.count(marker) == 1
    data = data.replace(marker, marker + '\n   gpuhist_trident_span_init(ctx);')
    marker = '_tnl_install_pipeline( ctx, trident_pipeline )'
    assert data.count(marker) == 1
    data = data.replace(marker, '_tnl_install_pipeline( ctx, _tnl_default_pipeline )')
    marker = '         tridentCopyBuffer( dPriv );'
    assert data.count(marker) == 1
    data = data.replace(marker, '         gpuhist_trident_swap(dPriv);')
    path.write_text(data)


def patch_drawable_lifetime(mesa):
    """Use the original fallible attachment and current-context services."""
    for family, name in (('s3v', 's3v_xmesa.c'),
                         ('trident', 'trident_context.c')):
        path = mesa / 'src/mesa/drivers/dri' / family / name
        data = path.read_text()
        pattern = (r'      _mesa_add_soft_renderbuffers\(fb,.*?'
                   r'GL_FALSE /\* aux \*/\);')
        data, count = re.subn(pattern, '''      if ((mesaVis->stencilBits > 0 &&
           !_mesa_add_stencil_renderbuffer(NULL, fb, mesaVis->stencilBits)) ||
          (mesaVis->accumRedBits > 0 &&
           !_mesa_add_accum_renderbuffer(NULL, fb, mesaVis->accumRedBits,
                                        mesaVis->accumGreenBits,
                                        mesaVis->accumBlueBits,
                                        mesaVis->accumAlphaBits))) {
         _mesa_unreference_framebuffer(&fb);
         return GL_FALSE;
      }''', data, flags=re.S)
        if count != 1:
            raise ValueError(('historical software attachments changed', family, count))
        if family == 's3v':
            old = '\t__DRIdrawablePrivate *dPriv = driDrawPriv;'
            if data.count(old) != 1:
                raise ValueError('s3v null current-context source changed')
            data = data.replace(old, '   if (!driContextPriv) {\n'
                                '      _mesa_make_current(NULL, NULL, NULL);\n'
                                '      return GL_TRUE;\n   }\n' + old)
        path.write_text(data)


# Upstream Mesa commit 8da09e6924ca22ba7951d5a7673dfab2a711a997 (Brian Paul,
# 2009-05-21, "vbo: fix incorrect loop limit in bind_array_obj()", in Mesa
# 7.5 and every later release, 7.7 included): the 16-entry generic_array
# mirror was filled by a VERT_ATTRIB_MAX (32) loop. The hunk is applied as
# upstream wrote it; Mesa 6.5.3 defines MAX_VERTEX_ATTRIBS 16 (main/config.h)
# and Elements (main/mtypes.h), and its VertexAttrib[VERT_ATTRIB_MAX] holds
# the first assertion. Every Mesa 6.5.3 family (ViRGE and Trident through
# patch_failure_paths, the Intel740 through i740/build.py extract) takes it.
VBO_BIND_LOOP = ('''   for (i = 0; i < VERT_ATTRIB_MAX; i++)
      exec->array.generic_array[i] = &ctx->Array.ArrayObj->VertexAttrib[i];
''', '''   for (i = 0; i < MAX_VERTEX_ATTRIBS; i++) {
      assert(i < Elements(ctx->Array.ArrayObj->VertexAttrib));
      assert(i < Elements(exec->array.generic_array));
      exec->array.generic_array[i] = &ctx->Array.ArrayObj->VertexAttrib[i];
   }
''')


def patch_vbo_bind_array_obj(mesa):
    """Backport of upstream 8da09e69 to the build copy's vbo_exec_array.c."""
    path = mesa / 'src/mesa/vbo/vbo_exec_array.c'
    data = path.read_text()
    old, new = VBO_BIND_LOOP
    if data.count(old) != 1:
        raise ValueError('historical vbo_exec_array.c bind_array_obj source changed')
    path.write_text(data.replace(old, new))


def patch_failure_paths(mesa):
    """Retain original rendering; restore error/partial-lifetime boundaries."""
    def replace(relative, old, new):
        path = mesa / 'src/mesa' / relative
        data = path.read_text()
        if data.count(old) != 1:
            raise ValueError(('historical failure patch source changed', relative, old))
        path.write_text(data.replace(old, new))

    base = 'drivers/dri/'
    # All template callbacks return void; HW_LOCK precedes LOCAL_VARS and
    # therefore also precedes framebuffer pointer arithmetic/readback writes.
    replace(base + 's3v/s3v_span.c',
            '\tDMAFLUSH(); \\\n\tS3V_SIMPLE_FLUSH_LOCK(vmesa);',
            '\tif (gpuhist_s3v_span_begin(vmesa, rb)) return;')
    replace(base + 's3v/s3v_span.c', '(a << 24)', '((GLuint)a << 24)')
    replace(base + 's3v/s3v_span.c',
            'PACK_COLOR_8888( color[3], color[0], color[1], color[2] )',
            'PACK_COLOR_8888( (GLuint)color[3], color[0], color[1], color[2] )')
    replace(base + 's3v/s3v_texmem.c',
            '\t/* Do we need to eject LRU texture objects?',
            '\tif (gpuhist_s3v_texture_check(vmesa, t)) return;\n\n'
            '\t/* Do we need to eject LRU texture objects?')
    replace(base + 's3v/s3v_texmem.c', '\tS3V_SIMPLE_FLUSH_LOCK(vmesa);',
            '\tif (gpuhist_s3v_texture_check(vmesa, t)) return;\n'
            '\tif (gpuhist_s3v_cpu_begin(vmesa)) return;')
    replace(base + 's3v/s3v_texmem.c',
            '\tt->dirty_images = 0;\n#if _TEXLOCK\n\tS3V_SIMPLE_UNLOCK(vmesa);\n#endif',
            '#if _TEXLOCK\n\tif (S3V_SIMPLE_UNLOCK(vmesa)) return;\n#endif\n'
            '\tt->dirty_images = 0;')
    path = mesa / 'src/mesa' / base / 's3v/s3v_texmem.c'
    data, count = re.subn(r'(S3VIRGEPACKCOLOR(?:555|4444)\([^\n]*?\))(\s*<<\s*16)',
                          r'(GLuint)\1\2', path.read_text())
    if count != 6:
        raise ValueError(('s3v packed texel shifts changed', count))
    path.write_text(data)
    replace(base + 's3v/s3v_tex.c', '\t\tt = CALLOC_STRUCT(s3v_texture_object_t);',
            '\t\tt = CALLOC_STRUCT(s3v_texture_object_t);\n'
            '      if (!t) {\n'
            '         _mesa_error(ctx, GL_OUT_OF_MEMORY, "historical s3v texture");\n'
            '         return;\n      }')
    replace(base + 's3v/s3v_context.c', '\ts3vInitTextureFuncs( ctx );',
            '\ts3vInitTextureFuncs( ctx );\n'
            '   if (ctx->ErrorValue != GL_NO_ERROR) {\n'
            '      gpuhist_s3v_destroy(driContextPriv);\n      return GL_FALSE;\n   }')

    # The matching core's VBO helper omitted its very first null check;
    # arrayelt failure also left its provisional allocation behind.
    replace('vbo/vbo_context.c', '   ctx->swtnl_im = (void *)vbo;',
            '   if (!vbo) return GL_FALSE;\n   ctx->swtnl_im = (void *)vbo;')
    replace('vbo/vbo_context.c', '       !_ae_create_context( ctx )) {\n      return GL_FALSE;',
            '       !_ae_create_context( ctx )) {\n'
            '      FREE(vbo);\n      ctx->swtnl_im = NULL;\n      return GL_FALSE;')
    replace('vbo/vbo_context.c', '   vbo_exec_init( ctx );',
            '   vbo_exec_init( ctx );\n'
            '   if (!vbo->exec.vtx.buffer_map) {\n'
            '      _vbo_DestroyContext(ctx);\n      return GL_FALSE;\n   }')
    patch_vbo_bind_array_obj(mesa)
    # Attribute initialization has succeeded at this boundary. Its complete
    # original destructor releases both dispatches and decrements shared
    # ownership, preserving another context's group after either OOM.
    replace('main/context.c', '''   if (!ctx->Exec || !ctx->Save) {
      free_shared_state(ctx, ctx->Shared);
      if (ctx->Exec)
         _mesa_free(ctx->Exec);
   }''', '''   if (!ctx->Exec || !ctx->Save) {
      _mesa_free_context_data(ctx);
      return GL_FALSE;
   }''')
    # Shared construction owns only its provisional group; no context has
    # acquired references yet. The original cleanup already handles each
    # partial member except the omitted ATI table.
    for member in ('DisplayList', 'TexObjects', 'Programs', 'ATIShaders',
                   'BufferObjects', 'ArrayObjects', 'ShaderObjects'):
        old = f'   ss->{member} = _mesa_NewHashTable();'
        replace('main/context.c', old,
                old + f'\n   if (!ss->{member}) goto cleanup;')
    replace('main/context.c', '''#if FEATURE_ATI_fragment_shader
   if (ss->DefaultFragmentShader)''', '''#if FEATURE_ATI_fragment_shader
   if (ss->ATIShaders)
      _mesa_DeleteHashTable(ss->ATIShaders);
   if (ss->DefaultFragmentShader)''')
    replace('main/context.c', '''   if (!init_attrib_groups( ctx )) {
      free_shared_state(ctx, ctx->Shared);''',
            '''   if (!init_attrib_groups( ctx )) {
      _mesa_free_context_data(ctx);''')
    replace('main/texobj.c', '   obj = MALLOC_STRUCT(gl_texture_object);',
            '   obj = MALLOC_STRUCT(gl_texture_object);\n'
            '   if (!obj) return NULL;')
    # The proxy helper has already deleted its partial objects on failure.
    # Clear those pointers before the full attribute destructor sees them.
    replace('main/texstate.c', '''   return GL_FALSE;
}


/**
 * Initialize a texture unit.''', '''   ctx->Texture.Proxy1D = ctx->Texture.Proxy2D = NULL;
   ctx->Texture.Proxy3D = ctx->Texture.ProxyCubeMap = NULL;
   ctx->Texture.ProxyRect = NULL;
   return GL_FALSE;
}


/**
 * Initialize a texture unit.''')
    replace('main/texstate.c', '   _mesa_TexEnvProgramCacheInit( ctx );',
            '   _mesa_TexEnvProgramCacheInit( ctx );\n'
            '   if (!ctx->Texture.env_fp_cache.items) return GL_FALSE;')
    for member in ('Proxy1D', 'Proxy2D', 'Proxy3D', 'ProxyCubeMap', 'ProxyRect'):
        old = f'   (ctx->Driver.DeleteTexture)(ctx,  ctx->Texture.{member} );'
        replace('main/texstate.c', old,
                f'   if (ctx->Texture.{member})\n   ' + old)
    old = '   _mesa_TexEnvProgramCacheDestroy( ctx );'
    release = ''
    for member in ('Current1D', 'Current2D', 'Current3D', 'CurrentCubeMap', 'CurrentRect'):
        release += f'''      if (ctx->Texture.Unit[i].{member}) {{
         struct gl_texture_object *obj = ctx->Texture.Unit[i].{member};
         if (--obj->RefCount == 0) ctx->Driver.DeleteTexture(ctx, obj);
         ctx->Texture.Unit[i].{member} = NULL;
      }}
'''
    replace('main/texstate.c', old,
            '   for (i = 0; i < MAX_TEXTURE_UNITS; ++i) {\n' + release +
            '   }\n   if (ctx->Texture.env_fp_cache.items)\n   ' + old)

    # The original context is zero-filled. Its existing complete destructor
    # can release earlier attributes if absent later members are guarded.
    replace('main/bufferobj.c', '   obj = MALLOC_STRUCT(gl_buffer_object);',
            '   obj = MALLOC_STRUCT(gl_buffer_object);\n   if (!obj) return NULL;')
    replace('main/bufferobj.c', '''_mesa_delete_buffer_object( GLcontext *ctx, struct gl_buffer_object *bufObj )
{
   (void) ctx;''', '''_mesa_delete_buffer_object( GLcontext *ctx, struct gl_buffer_object *bufObj )
{
   (void) ctx;
   if (!bufObj) return;''')
    replace('main/queryobj.c',
            '   _mesa_HashDeleteAll(ctx->Query.QueryObjects, delete_queryobj_cb, NULL);',
            '   if (!ctx->Query.QueryObjects) return;\n'
            '   _mesa_HashDeleteAll(ctx->Query.QueryObjects, delete_queryobj_cb, NULL);')
    for helper, source, declaration in (
            ('eval', 'eval', 'extern void _mesa_init_eval( GLcontext *ctx );'),
            ('lighting', 'light', 'extern void _mesa_init_lighting( GLcontext *ctx );'),
            ('matrix', 'matrix', 'extern void \n_mesa_init_matrix( GLcontext * ctx );')):
        replace('main/' + source + '.h', declaration,
                declaration.replace('void', 'GLboolean', 1))
        if helper != 'matrix':
            replace('main/' + source + '.h',
                    f'#define _mesa_init_{helper}( c ) ((void)0)',
                    f'#define _mesa_init_{helper}( c ) GL_TRUE')
        signature = f'void _mesa_init_{helper}( GLcontext *'
        if helper == 'lighting':
            signature = 'void\n_mesa_init_lighting( GLcontext *'
        replace('main/' + source + '.c', signature,
                signature.replace('void', 'GLboolean', 1))
        replace('main/context.c', f'   _mesa_init_{helper}( ctx );',
                f'   if (!_mesa_init_{helper}( ctx )) return GL_FALSE;')

    for dimension in ('1d', '2d'):
        replace('main/eval.c', f'static void\ninit_{dimension}_map(',
                f'static GLboolean\ninit_{dimension}_map(')
        # Both helpers already avoid writing absent storage; propagate it.
        old = '         map->Points[i] = initial[i];\n   }\n}'
        path = mesa / 'src/mesa/main/eval.c'
        data = path.read_text()
        if data.count(old) != (2 if dimension == '1d' else 1):
            raise ValueError('historical evaluator return sites changed')
        path.write_text(data.replace(old, old[:-1] + '   return map->Points != NULL;\n}', 1))
    path = mesa / 'src/mesa/main/eval.c'
    data, count = re.subn(r'(      |         )(init_[12]d_map\([^;]+\));',
                          r'\1if (!\2) return GL_FALSE;', path.read_text())
    if count != 20:
        raise ValueError(('historical evaluator init sites changed', count))
    path.write_text(data)
    replace('main/eval.c', '''   }
}


void _mesa_free_eval_data''', '''   }
   return GL_TRUE;
}


void _mesa_free_eval_data''')
    replace('main/light.c', '   make_empty_list( ctx->_ShineTabList );',
            '   if (!ctx->_ShineTabList) return GL_FALSE;\n'
            '   make_empty_list( ctx->_ShineTabList );')
    replace('main/light.c', '      s->shininess = -1;',
            '      if (!s) return GL_FALSE;\n      s->shininess = -1;')
    replace('main/light.c', '   ctx->_ModelViewInvScale = 1.0;',
            '   ctx->_ModelViewInvScale = 1.0;\n   return GL_TRUE;')
    replace('main/light.c', '   foreach_s( s, tmps, ctx->_ShineTabList ) {',
            '   if (!ctx->_ShineTabList) return;\n'
            '   foreach_s( s, tmps, ctx->_ShineTabList ) {')

    replace('main/matrix.c', 'static void\ninit_matrix_stack(',
            'static GLboolean\ninit_matrix_stack(')
    replace('main/matrix.c',
            '   stack->Stack = (GLmatrix *) CALLOC(maxDepth * sizeof(GLmatrix));',
            '   stack->Stack = (GLmatrix *) CALLOC(maxDepth * sizeof(GLmatrix));\n'
            '   if (!stack->Stack) return GL_FALSE;')
    replace('main/matrix.c', '      _math_matrix_alloc_inv(&stack->Stack[i]);',
            '      if (!stack->Stack[i].m) return GL_FALSE;\n'
            '      _math_matrix_alloc_inv(&stack->Stack[i]);\n'
            '      if (!stack->Stack[i].inv) return GL_FALSE;')
    replace('main/matrix.c', '   stack->Top = stack->Stack;',
            '   stack->Top = stack->Stack;\n   return GL_TRUE;')
    replace('main/matrix.c', '   for (i = 0; i < stack->MaxDepth; i++) {',
            '   if (!stack->Stack) return;\n'
            '   for (i = 0; i < stack->MaxDepth; i++) {')
    path = mesa / 'src/mesa/main/matrix.c'
    data, count = re.subn(r'(   |      )(init_matrix_stack\([^;]+\));',
                          r'\1if (!\2) return GL_FALSE;', path.read_text())
    if count != 5:
        raise ValueError(('historical matrix stack sites changed', count))
    path.write_text(data)
    replace('main/matrix.c', '   _math_matrix_ctr( &ctx->_ModelProjectMatrix );',
            '   _math_matrix_ctr( &ctx->_ModelProjectMatrix );\n'
            '   return ctx->_ModelProjectMatrix.m != NULL;')
    replace('main/matrix.c', '   _math_matrix_ctr(&ctx->Viewport._WindowMap);',
            '   _math_matrix_ctr(&ctx->Viewport._WindowMap);\n'
            '   if (!ctx->Viewport._WindowMap.m) return;')
    for helper, check in (
            ('buffer_objects', '!ctx->Array.NullBufferObj'),
            ('program', '!ctx->Program.ErrorString'),
            ('query', '!ctx->Query.QueryObjects'),
            ('varray', '!ctx->Array.DefaultArrayObj'),
            ('viewport', '!ctx->Viewport._WindowMap.m')):
        old = f'   _mesa_init_{helper}( ctx );'
        replace('main/context.c', old, old + f'\n   if ({check}) return GL_FALSE;')

    # Keep the original TNL stages, but honor their fallible constructors.
    replace('main/imports.c', '''_mesa_align_free(void *ptr)
{''', '''_mesa_align_free(void *ptr)
{
   if (!ptr) return;''')
    replace('swrast_setup/ss_context.c',
            '   _tnl_init_vertices( ctx, ctx->Const.MaxArrayLockSize + 12, \n'
            '\t\t       sizeof(SWvertex) );', '''   _tnl_init_vertices( ctx, ctx->Const.MaxArrayLockSize + 12,
\t\t       sizeof(SWvertex) );
   if (!TNL_CONTEXT(ctx)->clipspace.vertex_buf) return GL_FALSE;''')
    for relative in ('tnl/t_pipeline.c', 'tnl/t_pipeline.h'):
        replace(relative, 'void _tnl_install_pipeline(',
                'GLboolean _tnl_install_pipeline(')
    replace('tnl/t_pipeline.c', '''      if (s->create)
\t s->create(ctx, s);''', '''      tnl->pipeline.nr_stages = i + 1;
      if (s->create && !s->create(ctx, s)) {
         _tnl_destroy_pipeline(ctx);
         return GL_FALSE;
      }''')
    replace('tnl/t_pipeline.c', '   tnl->pipeline.nr_stages = i;',
            '   tnl->pipeline.nr_stages = i;\n   return GL_TRUE;')
    for pipeline in ('_tnl_vp_pipeline', '_tnl_default_pipeline'):
        replace('tnl/t_context.c', f'      _tnl_install_pipeline( ctx, {pipeline} );',
                f'      if (!_tnl_install_pipeline( ctx, {pipeline} )) {{\n'
                '         _tnl_DestroyContext(ctx);\n         return GL_FALSE;\n      }')
    replace(base + 'trident/trident_context.c',
            '   _tnl_install_pipeline( ctx, trident_pipeline );',
            '   if (!_tnl_install_pipeline( ctx, trident_pipeline )) {\n'
            '      tridentDestroyContext(driContextPriv);\n      return GL_FALSE;\n   }')
    for file, vector in (('t_vb_normals.c', 'normal'), ('t_vb_points.c', 'PointSize')):
        path = mesa / 'src/mesa/tnl' / file
        data, count = re.subn(r'(_mesa_vector4f_alloc\( &store->' + vector + r', [^;]+;)',
                              r'\1\n   if (!store->' + vector + '.data) return GL_FALSE;',
                              path.read_text())
        if count != 1:
            raise ValueError(('historical TNL vector site changed', file))
        path.write_text(data)
    replace('tnl/t_vb_fog.c', '   _mesa_vector4f_init( &store->input, 0, NULL );',
            '   if (!store->fogcoord.data) return GL_FALSE;\n'
            '   _mesa_vector4f_init( &store->input, 0, NULL );')
    for file in ('t_vb_texgen.c', 't_vb_texmat.c'):
        old = '''   for (i = 0 ; i < ctx->Const.MaxTextureCoordUnits ; i++)
      _mesa_vector4f_alloc( &store->texcoord[i], 0, VB->Size, 32 );'''
        replace('tnl/' + file, old, old.splitlines()[0] + ' {\n' +
                old.splitlines()[1] + '\n'
                '      if (!store->texcoord[i].data) return GL_FALSE;\n   }')
    replace('tnl/t_vb_texgen.c',
            '   store->tmp_m = (GLfloat *) MALLOC(VB->Size * sizeof(GLfloat));',
            '   store->tmp_m = (GLfloat *) MALLOC(VB->Size * sizeof(GLfloat));\n'
            '   if (!store->tmp_f || !store->tmp_m) return GL_FALSE;')
    replace('tnl/t_vb_light.c', '   store->LitColor[0].size = 4;',
            '   if (!store->Input.data || !store->LitColor[0].data ||\n'
            '       !store->LitColor[1].data || !store->LitSecondary[0].data ||\n'
            '       !store->LitSecondary[1].data || !store->LitIndex[0].data ||\n'
            '       !store->LitIndex[1].data) return GL_FALSE;\n'
            '   store->LitColor[0].size = 4;')
    replace('tnl/t_vb_program.c',
            '   store->clipmask = (GLubyte *) ALIGN_MALLOC(sizeof(GLubyte)*size, 32 );',
            '   store->clipmask = (GLubyte *) ALIGN_MALLOC(sizeof(GLubyte)*size, 32 );\n'
            '   for (i = 0; i < VERT_RESULT_MAX; ++i)\n'
            '      if (!store->results[i].data) return GL_FALSE;\n'
            '   if (!store->ndcCoords.data || !store->clipmask) return GL_FALSE;')

    for family, prefix, context_source, destroy in (
            ('s3v', 'vmesa', 's3v_context.c', 'gpuhist_s3v_destroy'),
            ('trident', 'tmesa', 'trident_context.c', 'tridentDestroyContext')):
        relative = base + family + '/' + context_source
        if family == 'trident':
            replace(relative, 'static GLboolean\ntridentCreateContext(',
                    'static void tridentDestroyContext(__DRIcontextPrivate *);\n\n'
                    'static GLboolean\ntridentCreateContext(')
            replace(relative, '   tridentScreen->height = tDRIPriv->height;',
                    '   tridentScreen->height = tDRIPriv->height;\n'
                    '   tridentScreen->cpp = tDRIPriv->cpp;')
        else:
            replace(relative, '\tvmesa->RenderIndex = ~0;',
                    '\tif (!vmesa->texHeap) {\n'
                    '      _mesa_destroy_context(ctx);\n      FREE(vmesa);\n'
                    '      return GL_FALSE;\n   }\n\tvmesa->RenderIndex = ~0;')
        # Publish private ownership before helper creation so the original
        # destructor can unwind exactly the initialized subset on any error.
        for index, helper in enumerate(('_swrast', '_vbo', '_tnl', '_swsetup')):
            indent = '\t' if family == 's3v' else '   '
            old = indent + helper + '_CreateContext( ctx );'
            new = (f'   if (!{helper}_CreateContext(ctx)) {{\n'
                   f'      {destroy}(driContextPriv);\n      return GL_FALSE;\n   }}')
            if index == 0:
                new = f'   driContextPriv->driverPrivate = {prefix};\n' + new
            replace(relative, old, new)
        initvb = 's3vInitVB' if family == 's3v' else 'tridentInitVB'
        indent = '\t' if family == 's3v' else '   '
        replace(relative, indent + initvb + '( ctx );',
                indent + initvb + '( ctx );\n' +
                f'   if (!{prefix}->verts) {{\n'
                f'      {destroy}(driContextPriv);\n      return GL_FALSE;\n   }}')
        teardown = base + family + '/' + ('s3v_xmesa.c' if family == 's3v'
                                         else 'trident_context.c')
        for helper, member in (('_swsetup', 'swsetup_context'), ('_tnl', 'swtnl_context'),
                               ('_vbo', 'swtnl_im'), ('_swrast', 'swrast_context')):
            replace(teardown, f'      {helper}_DestroyContext( {prefix}->glCtx );',
                    f'      if ({prefix}->glCtx->{member})\n'
                    f'         {helper}_DestroyContext( {prefix}->glCtx );')
        replace(teardown,
                '      struct gl_framebuffer *fb = _mesa_create_framebuffer(mesaVis);',
                '      struct gl_framebuffer *fb = _mesa_create_framebuffer(mesaVis);\n'
                '      if (!fb) return GL_FALSE;')
        path = mesa / 'src/mesa' / teardown
        data, count = re.subn(
            r'(driRenderbuffer \*(frontRb|backRb|depthRb)\n.*?driDrawPriv\);)',
            lambda m: m[1] + '\n         if (!' + m[2] + ') {\n'
            '            _mesa_unreference_framebuffer(&fb);\n'
            '            return GL_FALSE;\n         }', path.read_text(), flags=re.S)
        if count != 4:
            raise ValueError(('historical renderbuffer allocation sites changed', family, count))
        path.write_text(data)
    # fx-gpuhist round 25 (addendum 2): no pointer arithmetic on a null base in the shared core's
    # glDrawElements path (C99 6.5.6p8; UBSan pointer-overflow stopped every family's sanitized tier).
    # main/api_validate.c:89 adds the byte count to `indices`, a buffer offset in that branch, as a
    # pointer (offset 0: NULL + bytes) and compares it with the buffer's Data + Size; later Mesa
    # compares integers: Mesa 7.11.2 main/api_validate.c:236-242 (_mesa_validate_DrawElements,
    # `index_bytes(type, count) > ctx->Array.ElementArrayBufferObj->Size`), taken here as is.
    replace('main/api_validate.c',
            '      if ((GLubyte *) indices + indexBytes >\n'
            '          ctx->Array.ElementArrayBufferObj->Data +\n'
            '          ctx->Array.ElementArrayBufferObj->Size) {',
            '      if (indexBytes > ctx->Array.ElementArrayBufferObj->Size) {')
    # tnl/t_draw.c:289 bind_indices adds the client's index pointer to the null buffer object's NULL
    # Pointer when no element buffer is bound. Later Mesa adds a mapping pointer only for a bound
    # buffer object and uses a client pointer directly: Mesa 21.3.9 main/draw.c:1174-1176
    # (`if (vao->IndexBufferObj) elements = ADD_POINTERS(...Mappings[MAP_INTERNAL].Pointer,
    # elements);`) and :1758-1764 (info.index.user = indices for user indices, an integer start
    # otherwise). Name 0 is 6.5.3's null buffer object (bufferobj.c _mesa_init_buffer_objects).
    replace('tnl/t_draw.c', '   ptr = ADD_POINTERS(ib->obj->Pointer, ib->ptr);',
            '   ptr = ib->obj->Name ? (void *) ADD_POINTERS(ib->obj->Pointer, ib->ptr)\n'
            '                       : (void *) ib->ptr;')
    # fx-gpuhist round 28 (PATCHES.md item 50): math/m_matrix.c analyse_from_scratch builds its GLuint classification
    # mask with `mask |= (1<<31)` when m[15] == 1.0F: an int shifted into its sign bit (C11 6.5.7p4, undefined), which
    # UBSan's shift check stopped in the sanitized WineD3D tier of the ViRGE (glLoadMatrixf reaches the scratch
    # analysis; glLoadIdentity does not), and the MASK_* classes it compares with carry the same bit through
    # `#define ONE(x) (1<<(x+16))` (ONE(15)). Mesa 7.11.2 and 21.3.9 keep the same expressions, so there is no upstream
    # fix to take; unsigned constants give the bits the GLuint mask already receives (every MASK_* is compared as GLuint).
    replace('math/m_matrix.c', '   if (m[15] == 1.0F) mask |= (1<<31);', '   if (m[15] == 1.0F) mask |= (1u<<31);')
    replace('math/m_matrix.c', '#define ZERO(x) (1<<x)\n#define ONE(x)  (1<<(x+16))',
            '#define ZERO(x) (1u<<x)\n#define ONE(x)  (1u<<(x+16))')
    # main/imports.h DIFFERENT_SIGNS (USE_IEEE branch) masks the XOR of two float bit patterns, held in int, with
    # `(1<<31)`: the same signed shift, reached by every triangle the tnl clipper cuts (tnl/t_vb_cliptmp.h POLY_CLIP).
    # Later Mesa tests the sign bits themselves: Mesa 21.3.9 main/macros.h:769-781 DIFFERENT_SIGNS returns
    # `signbit(x) != signbit(y)`, taken here as is (the same result for every pair, signed zeros included).
    replace('main/imports.h',
            '#define DIFFERENT_SIGNS(x,y) ((GET_FLOAT_BITS(x) ^ GET_FLOAT_BITS(y)) & (1<<31))',
            '#define DIFFERENT_SIGNS(x,y) (signbit(x) != signbit(y))')


def patch_s3v_extensions(mesa):
    """fx-gpuhist round 25: GL_ARB_vertex_buffer_object, as the release's own DRI drivers export it.

    s3vInitExtensions is `/* None... */`. Mesa 6.5.3's savage, mga and i915 drivers list GL_ARB_vertex_buffer_object in
    their card_extensions (driInitExtensions -> _mesa_enable_extension); the core's buffer objects (main/bufferobj.c,
    the vbo module this context already creates) serve it from client memory, so the extension is exported by the core
    and needs nothing from the chip. WineD3D 9 binds buffer objects unconditionally (dlls/wined3d/texture.c
    wined3d_texture_gl_allocate_mutable_storage: glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0); 75 glBindBuffer sites) and
    crashes on the NULL entry point of a GL that does not export it (fx-i740 round 7, i740_context.c). Mesa 6.5.3
    binds the pixel targets without GL_EXT_pixel_buffer_object (_mesa_BindBufferARB), which stays unexported."""
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_dd.c'
    data = path.read_text()
    old = '   /* None... */\n'
    if data.count(old) != 1 or data.count('#include "framebuffer.h"\n') != 1:
        raise ValueError('s3v extension patch source changed')
    data = data.replace('#include "framebuffer.h"\n', '#include "framebuffer.h"\n#include "extensions.h"\n')
    path.write_text(data.replace(old, '   _mesa_enable_extension( ctx, "GL_ARB_vertex_buffer_object" );\n'))


def patch_s3v_vertex_stride(mesa):
    """fx-gpuhist round 25: the vertex store's stride is one number, as in every other Mesa 6.5.3 DRI driver.

    s3v_vb.c stores a vertex at `verts + (index << vertex_stride_shift)` (s3vInitVB: shift 6, 64 bytes; s3vBuildVertices;
    the render templates' ELT/`s3vverts`) but GET_VERTEX_SIZE(), which the shared tnl_dd/t_dd_vbtmp.h interpolation and
    copy-provoking-vertex functions index the same store with, is `vertex_size * sizeof(GLuint)` and `vertex_size` is
    never assigned (0). Every vertex that tnl/t_vb_cliptmp.h creates for a primitive that crosses the clip volume
    (tnl->Driver.Render.Interp, then s3vRenderClippedPoly) therefore landed on vertex 0 and the triangle read zeros: the
    S11.20 edge registers of the textured packet were all 0x80000000 (cvttss2si of NaN), which the kernel's D5 verifier
    refused (s3v_verify.c s3v_geometry). WineD3D's screen-sized pre-transformed quad lies up to a pixel outside the
    clip volume (Wine 9 dlls/wined3d/state.c viewport_miscpart: pixel_center_offset and filling_convention_offset
    shift the viewport; the quad's vertices came out at clip x 1.003 and y -1.016) and exercised it. Mesa 6.5.3's own
    drivers keep the two equal (mga/mgavb.c:93, mach64/mach64_vb.c:91, i810/i810vb.c:109: `vertex_size *
    sizeof(GLuint)` with vertex_size assigned from the vertex format; savage/savagetris.c:1151-1154 assigns it on first
    use); here the stride is the constant 64, so the size is that stride."""
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_vb.c'
    data = path.read_text()
    old = '#define GET_VERTEX_SIZE() S3V_CONTEXT(ctx)->vertex_size * sizeof(GLuint)\n'
    if data.count(old) != 1:
        raise ValueError('s3v vertex size source changed')
    path.write_text(data.replace(old, '#define GET_VERTEX_SIZE() (1u << S3V_CONTEXT(ctx)->vertex_stride_shift)\n'))


def patch_s3v_clear(mesa):
    """fx-gpuhist round 21 (lead decision 4): the driver's hardware clear, where DB019-B 15.4.4.2 describes it.

    s3vDDClear's `#if 1 /* soft (0)/hw (1)*/` branch emits a 2D Rectangle Fill (BitBLT packet 0xa4d4..0xa50c, ROP 0xF0,
    pattern foreground = the colour) per buffer. The kernel's D5 verifier now admits exactly that packet for the client's
    own colour and depth planes (s3v_verify.c s3v_fill), so the hardware branch is selected again (round 20 had selected
    the `#else _swrast_Clear` branch). The branch as shipped needs these CiukiOS changes, each listed in PATCHES.md:
      - it cleared the colour buffer whatever `mask` named, ignored the scissor box ("XXX FIX ME: the cx,cy,cw,ch vars are
        currently ignored!") and the colour write mask, and left the other bits of `mask` uncleared: a new function
        s3vHardwareClearBits names the buffers the hardware may clear (the whole drawable, every colour channel writable, the
        back buffer when that is the driver's draw buffer, a writable depth buffer), and what it does not name goes to
        _swrast_Clear as before. Round 22 (lead decision 4): a single-buffered context's front plane is hardware-cleared
        too, after the front branch of s3vUpdateClipping is corrected (below);
      - s3vDDClearColor passed the float colour to s3vPackColor's GLubyte parameters (0 or 1 for any colour);
      - the depth fill's clip was (0, cw) x (0, ch), one pixel and one row past the inclusive bounds the other packets use
        (the verifier bounds the fill by the plane), and its height field was ch - 1 (DB019-B 15.4.4.2: H, the line count);
      - round 22: the front branch of s3vUpdateClipping programmed ScissorWH = (x1 << 16) | y1 with x1 = x0 + w - 1 and
        y1 = y0 + h - 1 (absolute coordinates: a rectangle of h - 1 lines, and for a window not at the origin a width
        field of x0 + w - 1) and DestXY = 0 (the fill's rectangle started at the screen's corner while the clip was the
        window's). It now programs W - 1 (DB019-B 15.4.4.2: RWIDTH, "W-1") and H = h, with the window's own corner as
        RDEST_XY, so the fill covers exactly the window's rectangle (the hardware clip is the same rectangle). Only
        s3vDDClear reads these two registers on the front branch (the back branch and the swap are unchanged);
      - the fill's rectangle width field is W - 1 (DB019-B): the colour fill's ScissorWH already is w, one more than the
        window, and the hardware clip cuts it, as before;
      - round 27 (lead decision 1): the box upstream computes and leaves unused (cx, cy, cw, ch from the draw buffer's
        _Xmin/_Ymin/_Xmax/_Ymax, which carry the GL scissor: "XXX FIX ME: the cx,cy,cw,ch vars are currently ignored!")
        becomes the hardware clip (CLIP_L_R / CLIP_T_B, DB019-B 19.4) of both fills, flipped to the engine's top-down rows,
        and the depth fill's rectangle (RDEST_XY, RWIDTH_HEIGHT) is that box; the colour fill keeps the drawable's
        rectangle and the clip cuts it. A scissored clear is therefore the engine's fill like any other, as upstream's
        clear always is; an empty box writes nothing. Unscissored, every word is the one round 22 emitted.
    No function is removed."""
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_state.c'
    data = path.read_text()

    def once(text, old, new):
        if text.count(old) != 1:
            raise ValueError(('s3v clear source changed', old[:60]))
        return text.replace(old, new)

    start = data.index('#if 1 /* soft (0)/hw (1)*/')
    end = data.index('#endif', start) + len('#endif')
    block = data[start:end]
    block = once(block, '#if 1 /* soft (0)/hw (1)*/\n\n\tDEBUG(("*** s3vDDClear ***\\n"));\n\n\tDMAOUT_CHECK(BITBLT_SRC_BASE, 15);\n\t\tDMAOUT(vmesa->SrcBase);',
                 '#if 1 /* soft (0)/hw (1): fx-gpuhist round 21 selects the hardware branch where DB019-B 15.4.4.2 describes it */\n'
                 '\t{\n\tGLbitfield hw = s3vHardwareClearBits( ctx, mask );\n'
                 '\t/* fx-gpuhist round 27: the box upstream computed and ignored (cx, cy, cw, ch: the GL scissor, "XXX FIX ME") is\n'
                 '\t * the fills\' hardware clip, inclusive (DB019-B 19.4), in the engine\'s top-down rows; the front branch is\n'
                 '\t * relative to the screen (the window corner), the back and depth planes to their own origin */\n'
                 '\tconst __DRIdrawablePrivate *cdPriv = vmesa->driDrawable;\n'
                 '\tconst GLint cox = (vmesa->EnabledFlags & S3V_BACK_BUFFER) ? 0 : cdPriv->x;\n'
                 '\tconst GLint coy = (vmesa->EnabledFlags & S3V_BACK_BUFFER) ? 0 : cdPriv->y;\n'
                 '\tconst GLint crow = cdPriv->h - (cy + ch);\n'
                 '\tconst GLboolean cbox = cw > 0 && ch > 0;\n'
                 '\tconst CARD32 clipLR = ((CARD32)(cox + cx) << 16) | (CARD32)(cox + cx + cw - 1);\n'
                 '\tconst CARD32 clipTB = ((CARD32)(coy + crow) << 16) | (CARD32)(coy + crow + ch - 1);\n'
                 '\tconst CARD32 zclipLR = ((CARD32)cx << 16) | (CARD32)(cx + cw - 1);\n'
                 '\tconst CARD32 zclipTB = ((CARD32)crow << 16) | (CARD32)(crow + ch - 1);\n\n'
                 '\tDEBUG(("*** s3vDDClear ***\\n"));\n\n'
                 '\tif (cbox && (hw & (BUFFER_BIT_BACK_LEFT | BUFFER_BIT_FRONT_LEFT))) {\n'
                 '\tDMAOUT_CHECK(BITBLT_SRC_BASE, 15);\n\t\tDMAOUT(vmesa->SrcBase);')
    block = once(block, '\t\tDMAOUT( vmesa->ScissorLR );\n\t\tDMAOUT( vmesa->ScissorTB );\n',
                 '\t\tDMAOUT( clipLR );   /* round 27: the scissor box (unscissored: ScissorLR) */\n'
                 '\t\tDMAOUT( clipTB );   /* round 27: (unscissored: ScissorTB) */\n')
    block = once(block, '\t\tDMAOUT(vmesa->DestXY);\n\tDMAFINISH();\n\n\tif (mask & BUFFER_BIT_DEPTH) { /* depth */',
                 '\t\tDMAOUT(vmesa->DestXY);\n\tDMAFINISH();\n\t}\n\n\tif (cbox && (hw & BUFFER_BIT_DEPTH)) { /* depth */')
    block = once(block, '\t\t\tDMAOUT( (0 << 16) | cw );\n                \tDMAOUT( (0 << 16) | ch );',
                 '\t\t\tDMAOUT( zclipLR );   /* round 21: inclusive bounds; round 27: the scissor box */\n                \tDMAOUT( zclipTB );')
    block = once(block, '\t\t        DMAOUT( ((cw-1) << 16) | (ch-1) );\n\t        \tDMAOUT(0);\n\t\t        DMAOUT( (0 << 16) | 0 );',
                 '\t\t        DMAOUT( ((cw-1) << 16) | ch );   /* W-1, H (DB019-B 15.4.4.2) */\n\t        \tDMAOUT(0);\n'
                 '\t\t        DMAOUT( ((CARD32)cx << 16) | (CARD32)crow );   /* round 27: the box\'s corner (unscissored: 0) */')
    block = once(block, '\t\tmask &= ~BUFFER_BIT_DEPTH;\n\t}\n\n\tif (!vmesa->NotClipped) {',
                 '\t}\n\n\tif (!vmesa->NotClipped) {')
    block = once(block, '\tif (!(vmesa->EnabledFlags & S3V_BACK_BUFFER)) {\n\t\tDEBUG(("!S3V_BACK_BUFFER -> flush\\n"));\n\t\tDMAFLUSH();\n\t}',
                 '\tif (hw && !(vmesa->EnabledFlags & S3V_BACK_BUFFER)) {\n\t\tDEBUG(("!S3V_BACK_BUFFER -> flush\\n"));\n\t\tDMAFLUSH();\n\t}\n'
                 '\tmask &= ~hw;\n\t}')
    block = once(block, '#else\n      _swrast_Clear( ctx, mask );\n#endif',
                 '#endif\n      if ( mask ) _swrast_Clear( ctx, mask );')
    data = data[:start] + block + data[end:]
    # the function deciding which buffers the hardware may clear, placed ahead of its caller
    # round 22 (lead decision 4): the front branch of the clip state programs the fill's rectangle (W - 1, H, the window's corner)
    old = ('\t\tvmesa->ScissorWH = ( (x1 << 16) | y1 );\n\t\tvmesa->SrcXY = 0;\n\t\tvmesa->DestXY = ( (0 << 16) | 0 );\n'
           '/*\t\tvmesa->DestXY = ( (dPriv->x << 16) | dPriv->y ); */')
    new = ('\t\t/* fx-gpuhist round 22: RWIDTH_HEIGHT is W - 1 and H (DB019-B 15.4.4.2), RDEST_XY the window corner; upstream\n'
           '\t\t * wrote (x1 << 16) | y1, one line short, and started the fill at the screen corner */\n'
           '\t\tvmesa->ScissorWH = ( ((dPriv->w - 1) << 16) | dPriv->h );\n\t\tvmesa->SrcXY = 0;\n'
           '\t\tvmesa->DestXY = ( (x0 << 16) | y0 );')
    data = once(data, old, new)
    marker = 'static void s3vDDClear( GLcontext *ctx, GLbitfield mask )\n{'
    function = (
        '/* fx-gpuhist round 21 (CiukiOS addition): the buffers of `mask` the 2D Rectangle Fill may clear. The fill is one rectangle of\n'
        ' * the driver\'s own draw plane or of its depth plane, painted with one colour, cut by the hardware clip to the draw\n'
        ' * buffer\'s box (round 27: the scissor box too, s3vDDClear),\n'
        ' * every colour channel writable (the colour mask is not applied), the buffer the context draws to (the back plane of a\n'
        ' * double-buffered one, the screen plane of a single-buffered one: round 22), and a\n'
        ' * writable depth buffer. Whatever is not named here is cleared by _swrast_Clear. */\n'
        'static GLbitfield s3vHardwareClearBits( GLcontext *ctx, GLbitfield mask )\n{\n'
        '\ts3vContextPtr vmesa = S3V_CONTEXT(ctx);\n'
        '\tconst struct gl_framebuffer *fb = ctx->DrawBuffer;\n'
        '\tconst GLbitfield colour = (vmesa->EnabledFlags & S3V_BACK_BUFFER) ? BUFFER_BIT_BACK_LEFT : BUFFER_BIT_FRONT_LEFT;\n'
        '\tGLbitfield bits = 0;\n\n'

        '\tif ( (mask & fb->_ColorDrawBufferMask[0]) &&\n'
        '\t     fb->_ColorDrawBufferMask[0] == colour &&\n'
        '\t     ctx->Color.ColorMask[RCOMP] && ctx->Color.ColorMask[GCOMP] && ctx->Color.ColorMask[BCOMP] )\n'
        '\t\tbits |= colour;\n'
        '\tif ( (mask & BUFFER_BIT_DEPTH) && ctx->Depth.Mask && fb->_DepthBuffer && vmesa->s3vScreen->depthOffset )\n'
        '\t\tbits |= BUFFER_BIT_DEPTH;\n'
        '\treturn bits;\n}\n\n')
    if data.count(marker) != 1:
        raise ValueError('s3v clear function source changed')
    data = data.replace(marker, function + marker)
    # s3vDDClearColor handed the float colour to GLubyte parameters
    old = ('   vmesa->ClearColor = s3vPackColor( 2, /* vmesa->s3vScreen->cpp, */\n'
           '\t\t\t\t      color[0], color[1], color[2], color[3] );')
    new = ('   {\n      GLubyte r, g, b, a;\n      UNCLAMPED_FLOAT_TO_UBYTE( r, color[0] );\n      UNCLAMPED_FLOAT_TO_UBYTE( g, color[1] );\n'
           '      UNCLAMPED_FLOAT_TO_UBYTE( b, color[2] );\n      UNCLAMPED_FLOAT_TO_UBYTE( a, color[3] );\n'
           '      /* fx-gpuhist round 21: the float colour was passed as GLubyte (0 or 1 for any colour) */\n'
           '      vmesa->ClearColor = s3vPackColor( 2, /* vmesa->s3vScreen->cpp, */ r, g, b, a );\n   }')
    data = once(data, old, new)
    path.write_text(data)
    # The back buffer's stride: s3vUpdateClipping gives it the WINDOW pitch ((w + 31) & ~31) * cpp, which the 3D
    # state block, the clear and the swap source use, while the CPU span routines (driNewRenderbuffer's pitch =
    # screen->backPitch = the screen pitch) and the planes the kernel pins and swaps use the screen pitch. The
    # two agree only for a full-screen drawable whose width is a multiple of 32. One geometry: the plane pitch.
    old = 'vmesa->SrcStride = ( ((dPriv->w+31)&~31) * vmesa->s3vScreen->cpp );'
    if data.count(old) != 1:
        raise ValueError('s3v back buffer stride source changed')
    data = data.replace(old, 'vmesa->SrcStride = vmesa->driScreen->fbWidth * vmesa->s3vScreen->cpp;')
    path.write_text(data)
    # s3v_span.c: the colour spans of the back buffer use the window pitch as well (the depth spans already use
    # the plane pitch, drb->pitch): the same single geometry.
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_span.c'
    data = path.read_text()
    data, spans = re.subn(r'\(\(dPriv->w\+31\)&~31\) \* cpp(\s*\\\s*): sPriv->fbWidth \* cpp\)',
                          r'sPriv->fbWidth * cpp\1: sPriv->fbWidth * cpp)', data)
    if spans != 1:
        raise ValueError('s3v back buffer span pitch source changed')
    # The 16 bit depth spans index rows by the window's packed width (_y*dPriv->w*2) while the hardware Z stride
    # (Z_STRIDE = SrcStride, 19.4) and the plane the kernel pins are one pitch; the unit's own (disabled) 32 bit and
    # 24/8 variants already index by `pitch` (drb->pitch, LOCAL_DEPTH_VARS).
    data, depth = re.subn(r'_y\*dPriv->w\*2\b', '_y*pitch', data)
    if depth != 2:
        raise ValueError('s3v depth span pitch source changed')
    path.write_text(data)



def patch_s3v_draw_buffer(mesa):
    """fx-gpuhist round 27: the engine draws where glDrawBuffer says.

    Upstream s3vDDSetDrawBuffer records the plane of the new draw buffer in vmesa->drawOffset (the front or the back
    offset) and nothing reads it: the destination of the 3D state block, the clears and their clip is chosen by
    vmesa->EnabledFlags & S3V_BACK_BUFFER in s3vUpdateClipping, fixed at context creation from the visual
    (s3v_context.c). A double-buffered context that selects GL_FRONT (WineD3D D3D7 after a DirectDraw Flip draws its next
    frame on the shown plane) therefore had its triangles drawn on the back plane while Mesa's spans and clear treated
    the front buffer as the target. The change keeps drawOffset and makes the engine follow the draw buffer Mesa resolved
    (ctx->DrawBuffer->_ColorDrawBufferMask[0], set by _mesa_drawbuffers before Driver.DrawBuffer is called; upstream's
    switch on GL_FRONT_LEFT/GL_BACK_LEFT never sees the GL_FRONT/GL_BACK an application passes): S3V_BACK_BUFFER is
    toggled in EnabledFlags for a context that has a back buffer, S3V_NEW_CLIP re-runs s3vUpdateClipping (DEST_BASE, the
    clip, the fill rectangle) and restore_primitive = -1 restates the state block before the next primitive (as
    s3vSwapBuffers and s3vDDClear do). The pending DMA buffer is sent first (DMAFLUSH), the flush upstream left commented
    out at the top of the function ("FLUSH_BATCH( vmesa );"): the kernel's D5 verifier binds one surface per stream
    (s3v_verify.c: every fill and state block of a stream names the plane of the first), so the packets for the old
    plane and the new one travel in separate streams. The front plane is the screen: in a windowed session the client never draws
    there (the kernel refuses it; the session's front buffer is the desktop's), so the engine keeps the back plane and
    Mesa's front-buffer paths keep failing as before. Other draw buffers (GL_FRONT_AND_BACK, GL_NONE) leave the engine
    as it is."""
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_state.c'
    data = path.read_text()
    old = '\tDEBUG(("vmesa->drawOffset = 0x%x\\n", vmesa->drawOffset));\n/*\treturn GL_TRUE; */\n}'
    new = ('\t/* fx-gpuhist round 27: the engine follows the draw buffer Mesa resolved (see build.py patch_s3v_draw_buffer) */\n'
           '\t(void) found;\n'
           '\tif ( (vmesa->Flags & S3V_BACK_BUFFER) && !gpuhist_s3v_wire_windowed() ) {\n'
           '\t\tconst GLbitfield draw = ctx->DrawBuffer->_ColorDrawBufferMask[0];\n'
           '\t\tGLuint enabled = vmesa->EnabledFlags;\n'
           '\t\tif ( draw == BUFFER_BIT_BACK_LEFT ) enabled |= S3V_BACK_BUFFER;\n'
           '\t\telse if ( draw == BUFFER_BIT_FRONT_LEFT ) enabled &= ~S3V_BACK_BUFFER;\n'
           '\t\tif ( enabled != vmesa->EnabledFlags ) {\n'
           '\t\t\tDMAFLUSH();   /* upstream\'s own FLUSH_BATCH( vmesa ) above: one destination per stream */\n'
           '\t\t\tvmesa->EnabledFlags = enabled;\n'
           '\t\t\tvmesa->new_state |= S3V_NEW_CLIP;\n'
           '\t\t\tvmesa->restore_primitive = -1;\n'
           '\t\t}\n'
           '\t}\n'
           '\tDEBUG(("vmesa->drawOffset = 0x%x\\n", vmesa->drawOffset));\n/*\treturn GL_TRUE; */\n}')
    if data.count(old) != 1:
        raise ValueError('s3v draw buffer source changed')
    data = data.replace(old, new)
    marker = 'static void s3vDDSetDrawBuffer( GLcontext *ctx, GLenum mode )\n{'
    if data.count(marker) != 1:
        raise ValueError('s3v draw buffer function source changed')
    data = data.replace(marker, 'extern int gpuhist_s3v_wire_windowed(void); /* s3v_session.h (CiukiOS client library) */\n' + marker)
    path.write_text(data)

def patch_s3v_crossed_edges(mesa):
    """fx-gpuhist round 28 (lead decision a, A; PATCHES.md item 49): a triangle whose setup crosses its edges is dropped
    where the original setup drops the triangles it cannot describe (`if (dy02 == 0)`), with the same action."""
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_tritmp.h'
    data = path.read_text()
    pattern = re.compile(r'(if \(dy02 == 0\) (return|goto second);(\s*)SET_XY\(\);(\s*)SET_DIR\(\);)')

    def drop(match):
        return (match.group(1) + match.group(4) +
                '/* CiukiOS round 28: edges crossed (gpuhist_s3v_edges_cross) */' + match.group(4) +
                'if (gpuhist_s3v_edges_cross(start02, delt02, end01, delt01, end12, delt12, (unsigned)y01y12)) ' +
                match.group(2) + ';')
    data, count = pattern.subn(drop, data)
    if count != 3 or [m.group(2) for m in pattern.finditer(path.read_text())] != ['return', 'goto second', 'return']:
        raise ValueError(('s3v triangle setup source changed', count))
    path.write_text(data)


def patch_s3v_texture_formats(mesa):
    """fx-gpuhist round 28 (PATCHES.md item 52), found by the sanitized WineD3D tier: s3vUploadTexLevel (s3v_texmem.c)
    converts Mesa's copy of a level by its base format as arrays of GLubyte components (GL_RGB 3 bytes, GL_RGBA 4,
    GL_LUMINANCE_ALPHA 2, GL_LUMINANCE/GL_INTENSITY/GL_ALPHA/GL_COLOR_INDEX 1), but s3vInitTextureFuncs installs the
    core's generic _mesa_choose_tex_format, which stores sized formats packed (GL_RGB5 -> rgb565 and GL_RGB5_A1 ->
    argb1555, 2 bytes a texel; GL_RGBA8 -> rgba8888, one 32-bit word with R in the high byte). WineD3D always asks
    for sized formats, so the converter read past a 16-bit level (ASan: heap-buffer-overflow at s3v_texmem.c:153) and
    swapped the channels of a 32-bit one. As Mesa 6.5.3's DRI drivers whose upload takes fixed layouts do
    (r128_tex.c:178 r128ChooseTextureFormat, mgatex.c:165 mgaChooseTextureFormat), the driver now chooses the formats
    its own upload reads: the GLubyte format of the base format."""
    path = mesa / 'src/mesa/drivers/dri/s3v/s3v_tex.c'
    data = path.read_text()
    old = '\tctx->Driver.ChooseTextureFormat = _mesa_choose_tex_format;'
    marker = 'void s3vInitTextureFuncs( GLcontext *ctx )\n'
    if data.count(old) != 1 or data.count(marker) != 1:
        raise ValueError('s3v texture format chooser source changed')
    chooser = (
        '/* CiukiOS round 28: the formats s3vUploadTexLevel reads (GLubyte components of the base format). */\n'
        'static const struct gl_texture_format *\n'
        's3vChooseTextureFormat( GLcontext *ctx, GLint internalFormat, GLenum format, GLenum type )\n'
        '{\n'
        '\tswitch (_mesa_base_tex_format(ctx, internalFormat)) {\n'
        '\tcase GL_RGB: return &_mesa_texformat_rgb;\n'
        '\tcase GL_RGBA: return &_mesa_texformat_rgba;\n'
        '\tcase GL_LUMINANCE: return &_mesa_texformat_luminance;\n'
        '\tcase GL_LUMINANCE_ALPHA: return &_mesa_texformat_luminance_alpha;\n'
        '\tcase GL_INTENSITY: return &_mesa_texformat_intensity;\n'
        '\tcase GL_ALPHA: return &_mesa_texformat_alpha;\n'
        '\tcase GL_COLOR_INDEX: return &_mesa_texformat_ci8;\n'
        '\tdefault: return _mesa_choose_tex_format(ctx, internalFormat, format, type);\n'
        '\t}\n'
        '}\n\n')
    data = data.replace(marker, chooser + marker)
    path.write_text(data.replace(old, '\tctx->Driver.ChooseTextureFormat = s3vChooseTextureFormat;'))


def patch_s3v_transport(mesa):
    """Bound the original client's protocol; keep hardware authority external."""
    directory = mesa / 'src/mesa/drivers/dri/s3v'

    def replace(name, old, new):
        path = directory / name
        data = path.read_text()
        if data.count(old) != 1:
            raise ValueError(('s3v transport patch source changed', name, old))
        path.write_text(data.replace(old, new))

    replace('s3v_context.h', '\tint\t\tbufCount;',
            '\tint\t\tbufCount;\n'
            '   int transport_error;\n   unsigned packet_remaining;\n'
            # fx-gpuhist round 25: the 3D state replayed at the head of a stream (s3v_transport.c
            # gpuhist_s3v_reserve): the last state block and the command record after it, the packet
            # being written, and whether the stream being filled holds a state block.
            '   unsigned replay[15], replay_words, replay_command;\n'
            '   unsigned *packet_start, packet_kind;\n   int stream_state;\n'
            # fx-gpuhist round 28: streams the kernel refused, each dropped alone (gpuhist_s3v_flush)
            '   unsigned refused_streams;')
    path = directory / 's3v_context.h'
    data = path.read_text()
    position = data.rfind('#endif')
    if position < 0:
        raise ValueError('s3v context header guard changed')
    path.write_text(data[:position] + '#include "s3v_transport.h"\n' + data[position:])
    # The full original context has initialized all helper modules here;
    # its original destructor can unwind a transport failure in one place.
    path = directory / 's3v_context.c'
    data = path.read_text()
    start = data.index('\tGET_FIRST_DMA(')
    end = data.index('\tvmesa->buf = vmesa->_buf[vmesa->_bufNum];', start)
    end += len('\tvmesa->buf = vmesa->_buf[vmesa->_bufNum];')
    data = data[:start] + ('   if (gpuhist_s3v_dma_init(vmesa)) {\n'
                         '      gpuhist_s3v_destroy(driContextPriv);\n'
                         '      return GL_FALSE;\n   }\n') + data[end:]
    path.write_text(data)
    replace('s3v_context.c', '\ts3vInitHW( vmesa );',
            '\ts3vInitHW( vmesa );\n'
            '   if (vmesa->transport_error) {\n'
            '      gpuhist_s3v_destroy(driContextPriv);\n'
            '      return GL_FALSE;\n   }')
    replace('s3v_inithw.c', '\t\tioctl(vmesa->driFd, 0x41); /* reset */',
            '   if (gpuhist_s3v_control(vmesa, 1)) return; /* original reset */')
    for command, original in ((10, '0x4a'), (11, '0x4b'), (12, '0x4c')):
        replace('s3v_lock.h', f'ioctl(vmesa->driFd, {original})',
                f'gpuhist_s3v_control(vmesa, {command})')


def build(out, mesa, family, *, cflags=None, objcopy='objcopy', decoration='', env=None):
    common = flags(mesa) if cflags is None else cflags
    objects = []
    symbols = {}
    directory = mesa / 'src/mesa/drivers/dri' / family
    originals = driver_sources(mesa, family)
    sources = originals + ([HERE / 's3v_transport.c', HERE / 's3v_records.c', HERE / 's3v_session.c',
                            HERE / 's3v_gl.c']
                           if family == 's3v' else [HERE / 'trident_render.c', HERE / 'trident_span.c',
                                                    # fx-tridentxp round 3: the XP builder, the client library
                                                    # and the X-less loader of the production module
                                                    HERE / 'trident_xp.c', HERE / 'trident_client.c',
                                                    HERE / 'trident_gl.c'])
    for source in sources:
        original = source
        extra = ['-I', str(directory)]
        if source.name in ('trident_render.c', 'trident_span.c', 'trident_xp.c'):
            extra += ['-Wall', '-Wextra', '-Werror']
        if source.name in ('trident_client.c', 'trident_gl.c'):
            # fx-tridentxp round 3: the client library and the X-less loader (CiukiOS glue, built -Werror)
            extra += ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-sign-compare',
                      '-Wno-missing-field-initializers', '-idirafter', str(ROOT / 'src/kernel/include')]
        if source.name in ('s3v_session.c', 's3v_gl.c'):
            # fx-gpuhist round 20: the client library and the X-less loader (CiukiOS glue, built -Werror)
            extra += ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-sign-compare',
                      '-Wno-missing-field-initializers', '-idirafter', str(ROOT / 'src/kernel/include')]
        if source.name == family + '_tris.c':
            source = HERE / (family + '_probe.c')
            extra += ['-I', str(directory)]
        if original.name == {'s3v': 's3v_xmesa.c', 'trident': 'trident_context.c'}[family]:
            source = HERE / (family + '_loader.c')
            extra += ['-I', str(directory)]
        obj = out / (original.stem + '.o')
        subprocess.run(['clang', *common, *extra, '-c', str(source), '-o', str(obj)], check=True, env=env)
        if decoration == '_':
            isolate_coff_constants(obj, family + '_' + original.stem)
        objects.append(obj)
        for line in subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True).splitlines():
            fields = line.split()
            if len(fields) == 3 and fields[1] not in ('W', 'V'):
                name = fields[2]
                if fields[1] == 'C' and name == '___asan_globals_registered':
                    continue  # Clang's coalescible sanitizer registration flag.
                if name in symbols:
                    raise ValueError(('duplicate external symbol', name, original.name, symbols[name]))
                symbols[name] = original.name
    # Each whole family is independently namespaced, including references to
    # definitions in other units. Other Mesa libraries cannot interpose these
    # old private-ABI symbols. Names not defined here (matching core/libdrm)
    # are deliberately not rebound to another Mesa release.
    mapping = out / (family + '-symbols.txt')
    mapping.write_text(''.join(f'{s} {decoration}gpuhist_{family}_{s[len(decoration):]}\n'
                               for s in sorted(symbols)
                               if not s.removeprefix(decoration).startswith('gpuhist_')))
    for obj in objects:
        subprocess.run([objcopy, '--redefine-syms=' + str(mapping), str(obj)], check=True)
    archive = out / (family + '.a')
    subprocess.run(['ar', 'rcs', str(archive), *map(str, objects)], check=True)
    return archive, len(originals)


# ---- fx-gpuhist round 25: the ViRGE module on the host, for the WineD3D harness ----
# tests/host/win32/d3d9 (module_family.py, fx-i740 round 7) runs Wine's Direct3D over the production
# opengl32, which loads the family's module through its host hooks (sdk/win32/opengl32/module.c
# gl_test_module_*) instead of LoadLibraryA. The units are the ones tests/host/test_gpuhist_s3v_module.py
# builds (the namespaced whole module of whole_module(): the original s3v driver with the X-less loader and
# the client library, the matching Mesa 6.5.3 core, the DRI platform and the libdrm utilities; then
# s3v_module.c, the cm_* boundary), packaged as one relocatable object whose only global definitions are
# the cm_* boundary, as sdk/mesa-historical/i740/build.py build_host_module packages the i740's.
S3V_HOST_MODULE = 'ciukigl-s3v-host.o'
SANITIZERS = ('-fsanitize=address,undefined', '-fno-sanitize-recover=all')


def host_sanitizer_flags(sanitize=None):
    """The harness tier: None (no sanitizer), 'undefined' (UBSan) or 'address' (ASan and UBSan). ASan's
    section-based globals registration does not survive a relocatable link and a symbol rename (fx-i740
    round 7: the program crashed in __asan_register_elf_globals); the array registration does."""
    if sanitize == 'undefined':
        return ['-fsanitize=undefined', '-fno-sanitize-recover=all']
    if sanitize:
        return [*SANITIZERS, '-fno-sanitize-address-globals-dead-stripping']
    return []


def build_s3v_host_module(out, sanitize=None, jobs=2):
    """out/ciukigl-s3v-host.o (and out/exports.txt); returns its path. out must not exist. jobs is accepted for
    the module_family.py interface; the units compile one at a time."""
    del jobs
    out = Path(out).resolve()
    out.mkdir(parents=True, exist_ok=False)
    mesa = extract(out)
    patch_build_copy(mesa)
    tier = host_sanitizer_flags(sanitize)
    cflags = [f for f in flags(mesa) if f not in SANITIZERS] + tier
    driver, _ = build(out, mesa, 's3v', cflags=cflags)
    core, _ = build_core(out, mesa, cflags=cflags)
    platform = build_platform(out, mesa, cflags=cflags)
    utilities = build_utilities(out, mesa, cflags=cflags)
    whole = whole_module(out, 's3v', driver, core, platform, utilities)
    boundary = out / 's3v_module.o'
    subprocess.run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections', '-Wall', '-Wextra',
                    '-Werror', '-Wno-unused-parameter', '-Wno-unused-function', *tier, '-fno-omit-frame-pointer',
                    '-I', str(ROOT / 'sdk/mesa'), '-I', str(ROOT / 'src/kernel/include'),
                    '-I', str(ROOT / 'src/kernel/drivers/video/historical'),
                    '-c', str(HERE / 's3v_module.c'), '-o', str(boundary)], check=True)
    names = sorted(s for s in strong_symbols(boundary) if s.startswith('cm_'))
    keep = out / 'exports.txt'
    keep.write_text(''.join(n + '\n' for n in names))
    module, staging = out / S3V_HOST_MODULE, out / (S3V_HOST_MODULE + '.new')
    subprocess.run(['ld.lld', '-r', '-o', str(staging), str(boundary), str(whole)], check=True)
    subprocess.run(['llvm-objcopy', '--keep-global-symbols=' + str(keep), str(staging)], check=True)
    staging.replace(module)
    return module


def build_host_module(out, sanitize=None, jobs=2):
    """module_family.py's recipe entry (fx-i740 round 7 interface): the ViRGE module, ciukigl-s3v.dll's host build."""
    return build_s3v_host_module(out, sanitize=sanitize, jobs=jobs)
