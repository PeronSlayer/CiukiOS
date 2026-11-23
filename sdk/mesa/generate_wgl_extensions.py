#!/usr/bin/env python3
"""Generate private stdcall-to-Mesa thunks for wglGetProcAddress.

A Mesa context answers wglGetProcAddress for every entry point of Mesa's
static GL dispatch table (glapi/glprocs.h, the names upstream
_glapi_get_proc_address resolves and Mesa's own WGL returns), plus WineD3D's
procedures. Microsoft Learn wglGetProcAddress: it "returns the address of an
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
                functions.setdefault('gl' + child.get('name'), (category, child))
            else:
                walk(child, category)
    walk(ET.parse(path).getroot(), category)
load(GLAPI / 'gen/gl_API.xml')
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
missing = sorted(static - existing - {n for n, _ in aliases} - {n for _, n, _, _ in rows})
if missing:
    raise SystemExit('Mesa static entry points without a WGL procedure: ' + ', '.join(missing))

out = ['/* Generated by sdk/mesa/generate_wgl_extensions.py; ABI forwarding only. */',
       '#include "internal.h"', '#include "mesa.h"',
       '#if !defined(W32_HOST_MODEL) || defined(CIUKI_MESA_HOST)',
       '#include "../../mesa/ciuki_mesa.h"',
       'typedef float GLclampf; typedef double GLclampd;',
       'typedef char GLchar; typedef char GLcharARB; typedef unsigned GLhandleARB;',
       'typedef intptr_t GLintptr; typedef intptr_t GLsizeiptr;',
       'typedef intptr_t GLintptrARB; typedef intptr_t GLsizeiptrARB;',
       'typedef int64_t GLint64; typedef uint64_t GLuint64;',
       'typedef int64_t GLint64EXT; typedef uint64_t GLuint64EXT; typedef void *GLsync;']
for ret, name, args, values in rows:
    # Mesa's GLenum is unsigned; match its actual C function type.
    ret = re.sub(r'\bGLenum\b', 'unsigned', ret)
    args = re.sub(r'\bGLenum\b', 'unsigned', args)
    out += [f'static {ret} W32API mesa_{name}({args}) {{', '    GL_GUARD;',
            '    struct gl_context *c=gl_current();',
            f'    {ret} (*entry)({args})=cm_get_proc("{name}");',
            '    if(!c || !c->mesa_private || !entry || !cm_make_current(gl_mesa_context(c))) {',
            '        if(c)gl_error(c,GL_INVALID_OPERATION);',
            '        return' + (';' if ret == 'void' else ' 0;'), '    }',
            *(['    if(c->capability) { gl_error(c,GL_INVALID_OPERATION); return' + (';' if ret == 'void' else ' 0;') + ' }'] if name.startswith(('glDraw','glMultiDraw','glClearBuffer','glCopy','glBlit','glDispatch','glBegin')) else []),
            '    ' + ('' if ret == 'void' else 'return ') + 'entry(' + ','.join(values) + ');', '}']
out += ['void *gl_mesa_extension_proc(const char *name) {',
        '    if(!cm_get_proc(name))return 0;',
        '    /* Upstream aliases of this DLL\'s exports (gl_API.xml alias=). */']
out += [f'    if(!w32_strcmp(name,"{name}"))return (void *)w32_{core};' for name, core in aliases]
out += [f'    if(!w32_strcmp(name,"{name}"))return (void *)mesa_{name};' for _, name, _, _ in rows]
out += ['    return 0;', '}', '#else',
        'void *gl_mesa_extension_proc(const char *name) { (void)name;return 0; }', '#endif']
source = '\n'.join(out) + '\n'

# Host conformance table: every static Mesa entry point outside the GL 1.1
# exports, with its gl_API.xml category ("1.2"..."2.1" or the extension name).
spaced = [f'    {{"{functions[n][0]}","{n}"}},' for n in sorted(static - abi, key=lambda n: (functions[n][0], n))]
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
