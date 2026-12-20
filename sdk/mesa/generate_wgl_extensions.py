#!/usr/bin/env python3
"""Generate private stdcall-to-Mesa thunks for wglGetProcAddress.

A Mesa context answers wglGetProcAddress for every entry point of Mesa's
static GL dispatch table (glapi/glprocs.h) whose extension or core version
the current context supports, plus supported WineD3D procedures.
Microsoft Learn wglGetProcAddress: it "returns the address of an
OpenGL extension function for use with the current OpenGL rendering
context"; a context that advertises an extension in GL_EXTENSIONS must give
its entry points (fx-hlcd2: Half-Life's hw.dll Sys_Errors when
"GL_EXT_texture_object " is listed and glBindTextureEXT is not returned).

- A name upstream declares as an alias (gl_API.xml alias=) of a function this
  DLL already exports is that export: glBindTextureEXT is w32_glBindTexture,
  with the same CiukiOS dispatch (capability refusal, GL error record,
  software provider after a lease change) as the core name.
- Every other name gets a stdcall thunk that makes the Mesa context current
  and calls Mesa's cdecl entry. Shapes come from the pinned upstream WGL
  driver declarations (Wine wgl_driver.h), else from Mesa's gl_API.xml.
  WineD3D's names keep the thunks they had before fx-hlcd2.

No state is translated here. The software provider keeps its own extension
namespace. --check compares the generated files with the tree.
"""
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VENDOR = ROOT / 'third_party/wine9-d3d'
GLAPI = ROOT / 'third_party/mesa-7.11.2/src/mapi/glapi'
HERE = ROOT / 'sdk/win32/opengl32'
OUTPUT = HERE / 'mesa_extensions.c'
NAMESPACE = ROOT / 'tests/host/mesa_wgl_namespace.inc'
abi = {r['name'] for r in json.loads((HERE / 'abi.json').read_text())['functions']}
existing = abi | {r['name'] for r in json.loads((HERE / 'extensions.json').read_text())}
d3d = set(re.findall(r'USE_GL_FUNC\((gl\w+)\)', (VENDOR / 'dlls/wined3d/adapter_gl.c').read_text()))
table = (GLAPI / 'glprocs.h').read_text()
table = table[table.index('gl_string_table[] ='):]
static = set(re.findall(r'"(gl\w+)\\0"', table[:table.index(';')]))
wanted = d3d | static
types = {'void', 'GLenum', 'GLboolean', 'GLbitfield', 'GLbyte', 'GLshort', 'GLint', 'GLubyte',
         'GLushort', 'GLuint', 'GLsizei', 'GLfloat', 'GLdouble', 'GLclampf', 'GLclampd',
         'GLchar', 'GLcharARB', 'GLhandleARB', 'GLintptr', 'GLsizeiptr', 'GLintptrARB',
         'GLsizeiptrARB', 'GLint64', 'GLuint64', 'GLint64EXT', 'GLuint64EXT', 'GLsync'}

# Mesa's API description: categories, aliases and parameter shapes.
functions = {}
requirements = {}
seen = set()
def load(path, category=None):
    if path in seen:
        return
    seen.add(path)
    def walk(node, category):
        for child in node:
            tag = child.tag.split('}')[-1]
            if tag == 'include':
                load(path.parent / child.get('href'), category)
            elif tag == 'category':
                walk(child, child.get('name'))
            elif tag == 'function':
                name = 'gl' + child.get('name')
                functions.setdefault(name, (category, child))
                requirements.setdefault(name, set()).add(category)
            else:
                walk(child, category)
    walk(ET.parse(path).getroot(), category)
load(GLAPI / 'gen/gl_API.xml')
# fx-d3dbeta round 2: the Gallium family modules (ciukigl-r300/nv30/svga/i915.dll, sdk/gallium) are
# Mesa 21.3.9. WineD3D's procedures that Mesa 7.11.2's API lacks take their extension and core-version
# categories from Mesa 21.3.9's API description, so a module context that advertises the extension or
# the version returns them, as Wine's unix_wgl.c checks a procedure's extension and version; a classic
# Mesa 7.11.2 context advertises neither and still refuses them. Before this those thunks had no
# requirement: wglGetProcAddress refused them on every context, while WineD3D (Wine 9 adapter_gl.c
# load_gl_funcs, then wined3d_adapter_init_gl_caps) found their extensions in a Mesa 21.3.9
# GL_EXTENSIONS and called the NULL pointer (the Gallium i915 context: glGetInternalformativ in
# utils.c query_format_cap, GL_ARB_internalformat_query).
MODULE_GLAPI = ROOT / 'third_party/mesa-21.3.9/src/mapi/glapi'
module_requirements = {}
def load_module(path, seen=set()):
    if path in seen:
        return
    seen.add(path)
    def walk(node, category):
        for child in node:
            tag = child.tag.split('}')[-1]
            if tag == 'include':
                load_module(path.parent / child.get('href'))
            elif tag == 'category':
                walk(child, child.get('name'))
            elif tag == 'function':
                module_requirements.setdefault('gl' + child.get('name'), set()).add(category)
            else:
                walk(child, category)
    walk(ET.parse(path).getroot(), None)
load_module(MODULE_GLAPI / 'gen/gl_API.xml')
for name in d3d - set(functions):
    if name in module_requirements:
        requirements[name] = module_requirements[name] - {None}
def target(name):
    for _ in range(8):
        if name not in functions or not functions[name][1].get('alias'):
            return name
        name = 'gl' + functions[name][1].get('alias')
    raise ValueError('alias cycle at ' + name)

def xml_shape(name):
    node = functions[name][1]
    ret = 'void'
    for child in node:
        if child.tag.split('}')[-1] == 'return':
            ret = child.get('type')
    params = [(p.get('type'), p.get('name')) for p in node if p.tag.split('}')[-1] == 'param'
              and not p.get('padding')]
    fix = lambda t: re.sub(r'\s*\*', ' *', re.sub(r'\bGLvoid\b', 'void', t)).strip()
    args = ', '.join(fix(t) + ('' if fix(t).endswith('*') else ' ') + n for t, n in params) or 'void'
    return fix(ret), args

shapes = {}
for ret, name, args in re.findall(r'^\s*(\w+(?:\s*\*)?)\s*\(WINE_GLAPI \*p_(gl\w+)\)\(([^;]+)\);',
                                  (VENDOR / 'include/wine/wgl_driver.h').read_text(), re.M):
    shapes[name] = (ret.strip(), args.strip())
order = list(shapes)
order += sorted(n for n in static if n not in shapes and n in functions)
for name in order:
    if name not in shapes:
        shapes[name] = xml_shape(name)

rows = []
aliases = []
skipped = []
for name in order:
    if name not in wanted or name in existing:
        continue
    if name not in d3d and target(name) in existing:
        aliases.append((name, target(name)))
        continue
    ret, args = shapes[name]
    tokens = set(re.findall(r'\bGL\w+\b', ret + ' ' + args))
    if tokens - types:
        skipped.append(name)
        continue  # e.g. debug callback ABI: not a classic DRI capability.
    values = []
    for arg in args.split(',') if args != 'void' else []:
        values.append(re.search(r'(\w+)$', arg.strip())[1])
    rows.append((ret, name, args, values))
# fx-sis315 round 12: entry points a classic family module answers through cm_get_proc outside
# Mesa's glapi (the SiS 315/330 module: the extensions sisgl.dll advertises that Mesa 6.5.3 lacks,
# docs/design/sis315-3d-commands.md 9.1). Shapes: GL_SGIS_multitexture as the OpenGL registry's
# SGIS_multitexture.txt (MultiTexCoord<n><T>[v]SGIS(enum target, T coords); its revision 1.20 drops
# MultiTexCoordPointerSGIS, which the vendor driver still exports with TexCoordPointer's parameters
# after the target, and glMTexCoord2fSGIS, its alias of MultiTexCoord2fSGIS); GL_WIN_swap_hint as
# Microsoft's glAddSwapHintRectWIN reference; GL_KTX_buffer_region as Kinetix's entry points (the
# WGL_ARB_buffer_region specification's issues name them). A procedure is returned only when the
# module resolves it and its extension is in the context's GL_EXTENSIONS (mesa_requirements).
FAMILY = [('void', 'glSelectTextureSGIS', 'unsigned target', 'GL_SGIS_multitexture'),
          ('void', 'glSelectTextureCoordSetSGIS', 'unsigned target', 'GL_SGIS_multitexture'),
          ('void', 'glMultiTexCoordPointerSGIS',
           'unsigned target, GLint size, unsigned type, GLsizei stride, const void *pointer', 'GL_SGIS_multitexture'),
          ('void', 'glMTexCoord2fSGIS', 'unsigned target, GLfloat s, GLfloat t', 'GL_SGIS_multitexture'),
          ('void', 'glAddSwapHintRectWIN', 'GLint x, GLint y, GLsizei width, GLsizei height', 'GL_WIN_swap_hint'),
          ('GLuint', 'glBufferRegionEnabled', 'void', 'GL_KTX_buffer_region'),
          ('GLuint', 'glNewBufferRegion', 'unsigned type', 'GL_KTX_buffer_region'),
          ('void', 'glDeleteBufferRegion', 'unsigned region', 'GL_KTX_buffer_region'),
          ('void', 'glReadBufferRegion', 'GLuint region, GLint x, GLint y, GLsizei width, GLsizei height',
           'GL_KTX_buffer_region'),
          ('void', 'glDrawBufferRegion',
           'GLuint region, GLint x, GLint y, GLsizei width, GLsizei height, GLint xDest, GLint yDest',
           'GL_KTX_buffer_region')]
for n in '1234':
    for t, ty in (('d', 'GLdouble'), ('f', 'GLfloat'), ('i', 'GLint'), ('s', 'GLshort')):
        names = ['s', 't', 'r', 'q'][:int(n)]
        FAMILY.append(('void', f'glMultiTexCoord{n}{t}SGIS', 'unsigned target, ' + ', '.join(f'{ty} {c}' for c in names),
                       'GL_SGIS_multitexture'))
        FAMILY.append(('void', f'glMultiTexCoord{n}{t}vSGIS', f'unsigned target, const {ty} *v', 'GL_SGIS_multitexture'))
for ret, name, args, extension in FAMILY:
    if name in functions or name in existing:
        raise SystemExit('family entry point now in Mesa or the exports: ' + name)
    values = [re.search(r'(\w+)$', a.strip())[1] for a in args.split(',')] if args != 'void' else []
    rows.append((ret, name, args, values))
    requirements[name] = {extension}
    wanted.add(name)
# fx-d3dbeta round 2: the debug-output callbacks (GL_KHR_debug glDebugMessageCallback, GL_ARB_debug_output
# glDebugMessageCallbackARB; WineD3D registers wined3d_debug_callback when the context advertises either,
# Wine 9 context_gl.c wined3d_context_gl_init). The application's GLDEBUGPROC is APIENTRY (stdcall on x86,
# Khronos glext.h/wglext.h; the KHR_debug specification's callback), Mesa's is cdecl, so the thunk
# registers a cdecl trampoline with the context's record as its user parameter, which calls the
# application's callback with the application's user parameter, as Wine 9's opengl32 wraps it
# (dlls/opengl32/unix_wgl.c wrap_glDebugMessageCallback and wrap_glDebugMessageCallbackARB: the context's
# debug_callback/debug_user, Mesa given gl_debug_message_callback and the context; Mesa 21.3.9 has no
# GL_AMD_debug_output, the third name Wine wraps). The
# record lives in the WGL context (internal.h gl_context.debug_callback); both names set it, as both set
# one Mesa state (Mesa 21.3.9 main/debug_output.c _mesa_DebugMessageCallback).
DEBUG_CALLBACKS = ('glDebugMessageCallback', 'glDebugMessageCallbackARB')
for name in DEBUG_CALLBACKS:
    if name not in skipped or name not in module_requirements:
        raise SystemExit('debug callback shape or requirement changed: ' + name)
    skipped.remove(name)
    requirements[name] = module_requirements[name] - {None}
missing = sorted(static - existing - {n for n, _ in aliases} - {n for _, n, _, _ in rows})
if missing:
    raise SystemExit('Mesa static entry points without a WGL procedure: ' + ', '.join(missing))

out = ['/* Generated by sdk/mesa/generate_wgl_extensions.py; ABI forwarding only. */',
       '#include "internal.h"', '#include "fast.h"', '#include "mesa.h"',
       '#if !defined(W32_HOST_MODEL) || defined(CIUKI_MESA_HOST)',
       '#include "../../mesa/ciuki_mesa.h"',
       'typedef float GLclampf; typedef double GLclampd;',
       'typedef char GLchar; typedef char GLcharARB; typedef unsigned GLhandleARB;',
       'typedef intptr_t GLintptr; typedef intptr_t GLsizeiptr;',
       'typedef intptr_t GLintptrARB; typedef intptr_t GLsizeiptrARB;',
       'typedef int64_t GLint64; typedef uint64_t GLuint64;',
       'typedef int64_t GLint64EXT; typedef uint64_t GLuint64EXT; typedef void *GLsync;']
# fx-glfast (opengl32 fast.h): one fast-call table per module slot, the
# exports' ids first (ids.h), then these thunks in order. The armed thread's
# thunk calls Mesa's entry point straight from its table; the locked path
# below resolves it, calls it and arms the thread (context.c gl_fast_arm).
out += [f'#define GL_FAST_ENTRIES (GL_FUNCTION_COUNT+{len(rows)})',
        'static void *fast_entries[2][GL_FAST_ENTRIES];',
        'void **gl_fast_entries(unsigned module_slot) { return module_slot<2?fast_entries[module_slot]:0; }']
for number, (ret, name, args, values) in enumerate(rows):
    # Mesa's GLenum is unsigned; match its actual C function type.
    ret = re.sub(r'\bGLenum\b', 'unsigned', ret)
    args = re.sub(r'\bGLenum\b', 'unsigned', args)
    call = 'entry(' + ','.join(values) + ')'
    index = f'GL_FUNCTION_COUNT+{number}'
    out += [f'static {ret} W32API mesa_{name}({args}) {{',
            '    struct gl_fast *fast_record;',
            f'    {ret} (*entry)({args})=({ret} (*)({args}))gl_fast_enter({index},&fast_record);',
            '    if(entry) { ' + (call + '; gl_fast_leave(fast_record); return; }' if ret == 'void' else
                                 f'{ret} fast_result=' + call + '; gl_fast_leave(fast_record); return fast_result; }'),
            '    GL_GUARD;',
            '    struct gl_context *c=gl_current();',
            f'    entry=cm_get_proc("{name}");',
            '    if(!c || !c->mesa_private || !entry || !cm_make_current(gl_mesa_context(c))) {',
            '        if(c)gl_error(c,GL_INVALID_OPERATION);',
            '        return' + (';' if ret == 'void' else ' 0;'), '    }',
            *(['    if(c->capability) { gl_error(c,GL_INVALID_OPERATION); return' + (';' if ret == 'void' else ' 0;') + ' }'] if name.startswith(('glDraw','glMultiDraw','glClearBuffer','glCopy','glBlit','glDispatch','glBegin')) else []),
            *(['    ' + call + ';', f'    gl_fast_arm(c,{index},(void *)entry);'] if ret == 'void' else
              [f'    {ret} result=' + call + ';', f'    gl_fast_arm(c,{index},(void *)entry);', '    return result;']), '}']

out += ['/* fx-d3dbeta round 2: the debug-output callbacks through a cdecl trampoline (generator comment). */',
        'static void mesa_debug_trampoline(unsigned source, unsigned type, GLuint id, unsigned severity, GLsizei length,',
        '                                  const GLchar *message, const void *record) {',
        '    const struct gl_debug_callback *d=record;',
        '    if(d && d->callback) d->callback(source,type,id,severity,length,message,d->user);',
        '}']
for name in DEBUG_CALLBACKS:
    out += [f'static void W32API mesa_{name}(gl_debug_proc callback, const void *user) {{',
            '    GL_GUARD;',
            '    struct gl_context *c=gl_current();',
            '    void (*entry)(void (*)(unsigned, unsigned, GLuint, unsigned, GLsizei, const GLchar *, const void *),'
            ' const void *)=cm_get_proc("' + name + '");',
            '    if(!c || !c->mesa_private || !entry || !cm_make_current(gl_mesa_context(c))) {',
            '        if(c)gl_error(c,GL_INVALID_OPERATION);',
            '        return;',
            '    }',
            '    c->debug_callback.callback=callback;c->debug_callback.user=user;',
            '    if(callback) entry(mesa_debug_trampoline,&c->debug_callback);',
            '    else entry(0,0);',
            '}']
# fx-d3dbeta review r2 Low 1: three API-description category names are not extension strings, so a
# context advertising the extension never matched them and wglGetProcAddress answered NULL. Mesa 21.3.9
# EXT_external_objects.xml names its category EXT_external_objects (the strings are GL_EXT_memory_object
# and GL_EXT_semaphore, main/extensions_table.h; Wine 10 dlls/opengl32/unix_thunks.c requires
# "GL_EXT_memory_object GL_EXT_semaphore"); ARB_shader_storage_buffer_object.xml names it
# GL_ARB_shader_storage_buffer (string GL_ARB_shader_storage_buffer_object); Mesa 7.11.2
# NV_conditional_render.xml misspells GL_NV_condtitional_render (main/extensions.c advertises
# GL_NV_conditional_render). Review Low 2: glPolygonOffsetClamp is also GL_ARB_polygon_offset_clamp,
# as Wine's registry lists it.
CATEGORY_EXTENSIONS = {'EXT_external_objects': {'GL_EXT_memory_object', 'GL_EXT_semaphore'},
                       'GL_ARB_shader_storage_buffer': {'GL_ARB_shader_storage_buffer_object'},
                       'GL_NV_condtitional_render': {'GL_NV_conditional_render'}}
for name, categories in requirements.items():
    if categories & CATEGORY_EXTENSIONS.keys():
        requirements[name] = set().union(*(CATEGORY_EXTENSIONS.get(c, {c}) for c in categories))
if 'glPolygonOffsetClamp' in requirements:
    requirements['glPolygonOffsetClamp'] = requirements['glPolygonOffsetClamp'] | {'GL_ARB_polygon_offset_clamp'}
# Wine unix_wgl.c checks extension/version support in addition to the
# driver's global procedure namespace. Apply this also to existing thunks
# and aliases of exports, before context.c chooses a procedure.
out += ['static const struct { const char *name, *requirements; } mesa_requirements[] = {']
out += [f'    {{"{n}","{" ".join(sorted(requirements[n]))}"}},'
        for n in sorted((wanted | existing) - abi) if n in requirements]
out += ['};',
        'static int mesa_category_supported(const char *category, size_t len, const char *extensions, const char *version) {',
        '    if(category[0]>=\'0\' && category[0]<=\'9\') {',
        '        unsigned major=0,minor=0,need_major=0,need_minor=0;',
        '        const char *p=version,*end=category+len;',
        '        if(!p)return 0;',
        '        while(*p>=\'0\' && *p<=\'9\')major=major*10+(unsigned)(*p++-\'0\');',
        '        if(*p++!=\'.\')return 0;',
        '        while(*p>=\'0\' && *p<=\'9\')minor=minor*10+(unsigned)(*p++-\'0\');',
        '        p=category;',
        '        while(p<end && *p>=\'0\' && *p<=\'9\')need_major=need_major*10+(unsigned)(*p++-\'0\');',
        '        if(p==end || *p++!=\'.\')return 0;',
        '        while(p<end && *p>=\'0\' && *p<=\'9\')need_minor=need_minor*10+(unsigned)(*p++-\'0\');',
        '        return p==end && (major>need_major || (major==need_major && minor>=need_minor));',
        '    }',
        '    const char *p=extensions;',
        '    while(p && *p) {',
        '        while(*p==\' \')p++;',
        '        const char *start=p;while(*p && *p!=\' \')p++;',
        '        if((size_t)(p-start)==len) {',
        '            size_t i=0;while(i<len && start[i]==category[i])i++;',
        '            if(i==len)return 1;',
        '        }',
        '    }',
        '    return 0;',
        '}',
        'int gl_mesa_extension(const char *name) {',
        '    struct gl_context *c=gl_current();',
        '    if(!name || !c || !c->mesa_private || !cm_get_proc(name) || !cm_make_current(gl_mesa_context(c)))return 0;',
        '    size_t lo=0,hi=sizeof(mesa_requirements)/sizeof(mesa_requirements[0]);',
        '    while(lo<hi) {',
        '        size_t mid=lo+(hi-lo)/2;int cmp=w32_strcmp(name,mesa_requirements[mid].name);',
        '        if(cmp<0)hi=mid;',
        '        else if(cmp>0)lo=mid+1;',
        '        else {',
        '            const GLubyte *(*get_string)(unsigned)=cm_get_proc("glGetString");',
        '            if(!get_string)return 0;',
        '            const char *extensions=(const char *)get_string(GL_EXTENSIONS),*version=(const char *)get_string(GL_VERSION);',
        '            const char *p=mesa_requirements[mid].requirements;',
        '            while(*p) {',
        '                const char *start=p;while(*p && *p!=\' \')p++;',
        '                if(mesa_category_supported(start,(size_t)(p-start),extensions,version))return 1;',
        '                if(*p)p++;',
        '            }',
        '            return 0;',
        '        }',
        '    }',
        '    return 0;',
        '}']
out += ['void *gl_mesa_extension_proc(const char *name) {',
        '    if(!cm_get_proc(name))return 0;',
        '    /* Upstream aliases of this DLL\'s exports (gl_API.xml alias=). */']
out += [f'    if(!w32_strcmp(name,"{name}"))return (void *)w32_{core};' for name, core in aliases]
out += [f'    if(!w32_strcmp(name,"{name}"))return (void *)mesa_{name};' for _, name, _, _ in rows]
out += [f'    if(!w32_strcmp(name,"{name}"))return (void *)mesa_{name};' for name in DEBUG_CALLBACKS]
out += ['    return 0;', '}', '#else',
        'void *gl_mesa_extension_proc(const char *name) { (void)name;return 0; }',
        '/* No Mesa provider in this build: no thread is ever armed (fx-glfast). */',
        'void **gl_fast_entries(unsigned module_slot) { (void)module_slot;return 0; }', '#endif']
source = '\n'.join(out) + '\n'

# Host conformance table: every static Mesa entry point outside the GL 1.1
# exports, with its gl_API.xml category ("1.2"..."2.1" or the extension name).
# The extension string of a misnamed category (CATEGORY_EXTENSIONS, one string each).
def namespace_category(n):
    mapped = CATEGORY_EXTENSIONS.get(functions[n][0], {functions[n][0]})
    return next(iter(mapped)) if len(mapped) == 1 else functions[n][0]
spaced = [f'    {{"{namespace_category(n)}","{n}"}},' for n in sorted(static - abi, key=lambda n: (namespace_category(n), n))]
namespace = '\n'.join(['/* Generated by sdk/mesa/generate_wgl_extensions.py: Mesa 7.11.2 static',
                       ' * glapi entry points (glprocs.h) outside the GL 1.1 exports, by gl_API.xml',
                       ' * category. A Mesa context must resolve each one whose category it',
                       ' * advertises (GL_VERSION or GL_EXTENSIONS) through wglGetProcAddress. */',
                       'static const struct { const char *category, *name; } mesa_wgl_namespace[] = {',
                       *spaced, '};']) + '\n'
if '--check' in sys.argv:
    stale = [str(p.relative_to(ROOT)) for p, text in ((OUTPUT, source), (NAMESPACE, namespace))
             if not p.exists() or p.read_text() != text]
    if stale:
        raise SystemExit('stale generated files (run sdk/mesa/generate_wgl_extensions.py): ' + ', '.join(stale))
    print(f'Generated WGL procedures current: {len(rows)} thunks, {len(aliases)} aliases')
else:
    OUTPUT.write_text(source)
    NAMESPACE.write_text(namespace)
    print(f'Generated {len(rows)} private Mesa GL thunks and {len(aliases)} aliases of exports'
          + (f'; skipped shapes: {", ".join(skipped)}' if skipped else ''))
