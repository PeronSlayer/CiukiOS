#!/usr/bin/env python3
"""fx-d3dbeta round 2, fx-gtaperf and fx-hlslow, Mesa 7.11.2 core patches 0005-0021
(third_party/mesa-7.11.2/CORE-PATCHES.md, sdk/mesa/build.py CORE_PATCHES).

1. Each vendored file is the release file (its UPSTREAM.json pin), its listed
   patches are named in CORE-PATCHES.md, the patched copy is what
   sdk/mesa/build.py sources() compiles (the vendored file is not), and the
   copy differs from the release file by exactly the listed change.
2. The texture matrix class (0005-0007): every function of the patched
   matrix.c that reaches ctx->CurrentStack either refuses a texture unit at or
   above MaxTextureCoordUnits (invalid_texture_matrix) or, in glMatrixMode,
   selects a stack only below it; every other TextureMatrixStack[] index in
   the core is bounded by MaxTextureCoordUnits, a parser limit, a MIN2 clamp
   or get.c's EXTRA_VALID_TEXTURE_UNIT (audited 2026-12-20; a new unbounded
   index fails here).
3. Check input pins and source selection for the additional TNL, texture,
   array and Savage changes. The Savage port already carries two local changes.
   The WGL, Savage and D3D8 tests cover behaviour.

The behaviour itself runs in every Direct3D family boundary
(tests/host/win32/d3d9/mesa_common.inc texture_matrix_units, at the highest
unit glActiveTexture accepts) and under UBSan on Intel gen2 and the E7221
(tests/host/win32/d3d9 build_runner(sanitize='undefined'))."""
from pathlib import Path
import ast
import hashlib
import json
import re
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
VENDOR = ROOT / 'third_party/mesa-7.11.2'

# rel -> (removed lines, added non-comment lines), whitespace-stripped.
EXPECTED = {
    'src/mesa/main/texstate.c': (
        ['if (ctx->Transform.MatrixMode == GL_TEXTURE) {'],
        ['if (ctx->Transform.MatrixMode == GL_TEXTURE &&', 'texUnit < ctx->Const.MaxTextureCoordUnits) {']),
    'src/mesa/main/matrix.c': (
        ['ASSERT(ctx->Texture.CurrentUnit < Elements(ctx->TextureMatrixStack));',
         'ctx->CurrentStack = &ctx->TextureMatrixStack[ctx->Texture.CurrentUnit];'],
        ['static GLboolean', 'invalid_texture_matrix(struct gl_context *ctx, const char *func)', '{',
         'if (ctx->Transform.MatrixMode == GL_TEXTURE &&',
         'ctx->Texture.CurrentUnit >= ctx->Const.MaxTextureCoordUnits) {',
         '_mesa_error(ctx, GL_INVALID_OPERATION, "%s(texture unit %u)",', 'func, ctx->Texture.CurrentUnit);',
         'return GL_TRUE;', '}', 'return GL_FALSE;', '}',
         'if (ctx->Texture.CurrentUnit < ctx->Const.MaxTextureCoordUnits) {',
         'ASSERT(ctx->Texture.CurrentUnit < Elements(ctx->TextureMatrixStack));',
         'ctx->CurrentStack = &ctx->TextureMatrixStack[ctx->Texture.CurrentUnit];', '}']
        + [x for name in ('glFrustum', 'glOrtho', 'glPushMatrix', 'glPopMatrix', 'glLoadIdentity', 'glLoadMatrix',
                          'glMultMatrix', 'glRotate', 'glScale', 'glTranslate')
           for x in ('if (invalid_texture_matrix(ctx, "%s"))' % name, 'return;')]),
    'src/mesa/main/get.c': (
        ['{ GL_COLOR_ARRAY_SIZE, ARRAY_INT(Color.Size), NO_EXTRA },',
         '{ GL_SECONDARY_COLOR_ARRAY_SIZE_EXT, ARRAY_INT(SecondaryColor.Size),'],
        ['{ GL_COLOR_ARRAY_SIZE, LOC_CUSTOM, TYPE_INT, NO_OFFSET, NO_EXTRA },',
         '{ GL_SECONDARY_COLOR_ARRAY_SIZE_EXT, LOC_CUSTOM, TYPE_INT, NO_OFFSET,',
         'case GL_COLOR_ARRAY_SIZE:', 'case GL_SECONDARY_COLOR_ARRAY_SIZE_EXT:',
         'array = d->pname == GL_COLOR_ARRAY_SIZE ? &ctx->Array.ArrayObj->Color',
         ': &ctx->Array.ArrayObj->SecondaryColor;',
         'v->value_int = array->Format == GL_BGRA ? GL_BGRA : array->Size;', 'break;',
         'if (unlikely((pname == GL_CURRENT_MATRIX_ARB ||', 'pname == GL_TRANSPOSE_CURRENT_MATRIX_ARB ||',
         'pname == GL_CURRENT_MATRIX_STACK_DEPTH_ARB) &&', 'ctx->Transform.MatrixMode == GL_TEXTURE &&',
         'ctx->Texture.CurrentUnit >= ctx->Const.MaxTextureCoordUnits)) {',
         '_mesa_error(ctx, GL_INVALID_OPERATION, "%s(pname=%s, texture unit %u)",',
         'func, _mesa_lookup_enum_by_nr(pname),', 'ctx->Texture.CurrentUnit);', 'return &error_value;', '}']),
    'src/glsl/opt_copy_propagation.cpp': ([], ['killed_all = false;']),
    'src/glsl/opt_copy_propagation_elements.cpp': ([], ['this->killed_all = false;']),
    'src/glsl/opt_constant_propagation.cpp': ([], ['killed_all = false;']),
}

# Every TextureMatrixStack[...] index of the release core outside matrix.c's
# CurrentStack selection, with the bound that keeps it in the array.
BOUNDED = {
    ('src/mesa/drivers/common/meta.c', 'TextureMatrixStack[0]'): 'unit 0',
    ('src/mesa/main/matrix.c', 'TextureMatrixStack[i]'): 'init/free loops over Elements(TextureMatrixStack)',
    ('src/mesa/program/prog_statevars.c', 'TextureMatrixStack[index]'): 'program_parse.y: index < MaxTextureCoordUnits',
    ('src/mesa/program/prog_statevars.c', 'TextureMatrixStack[unit]'): 'MIN2(CurrentUnit, Elements - 1)',
    ('src/mesa/main/get.c', 'TextureMatrixStack[unit]'): 'EXTRA_VALID_TEXTURE_UNIT',
    ('src/mesa/tnl/t_rasterpos.c', 'TextureMatrixStack[u]'): 'loop over MaxTextureCoordUnits',
    ('src/mesa/tnl/t_vb_texmat.c', 'TextureMatrixStack[i]'): 'loop over MaxTextureCoordUnits',
    ('src/mesa/main/texstate.c', 'TextureMatrixStack[u]'): 'loop over MaxTextureCoordUnits',
    ('src/mesa/main/texstate.c', 'TextureMatrixStack[unit]'): 'loop over MaxTextureCoordUnits',
    ('src/mesa/main/texstate.c', 'TextureMatrixStack[texUnit]'): 'patch 0005: texUnit < MaxTextureCoordUnits',
    ('src/mesa/main/matrix.c', 'TextureMatrixStack[ctx->Texture.CurrentUnit]'): 'patch 0006: CurrentUnit < MaxTextureCoordUnits',
}


def main():
    sys.dont_write_bytecode = True
    build = ROOT / 'sdk/mesa/build.py'
    tree = ast.parse(build.read_text())
    literals = [n.value for n in tree.body if isinstance(n, ast.Assign)
                and any(isinstance(t, ast.Name) and t.id == 'CORE_PATCHES' for t in n.targets)]
    assert len(literals) == 1 and isinstance(literals[0], ast.Dict)
    keys = [ast.literal_eval(k) for k in literals[0].keys]
    assert len(keys) == len(set(keys)), 'CORE_PATCHES has duplicate keys'
    print('CORE_PATCHES literal: unique keys PASS', flush=True)
    mesa = runpy.run_path(str(build))
    pins = json.loads((VENDOR / 'UPSTREAM.json').read_text())['files']
    # 0018 applies to the port at a2bba879b. Keep the upstream manifest
    # intact and pin the input including cm_texture_update and fx-gtamenu2.
    port_pins = {'src/mesa/drivers/dri/savage/savagetex.c':
                 '1434c0cbeb4d31d66deb61629602606de57e6c0b45d9c4bb91d3e415ea5051d0'}
    listing = (VENDOR / 'CORE-PATCHES.md').read_text()
    sources = mesa['sources']()
    header = 'src/mesa/drivers/dri/common/texmem.h'
    assert hashlib.sha256((VENDOR / header).read_bytes()).hexdigest() == pins[header]
    assert all(n in listing for n in mesa['CORE_PATCHES'][header])
    assert next(Path(d) / 'texmem.h' for d in mesa['includes']()
                if (Path(d) / 'texmem.h').exists()) == mesa['core_patched'](header)
    extra = ('tnl/t_vb_light.c', 'tnl/t_draw.c', 'tnl/t_context.c', 'main/api_arrayelt.c', 'vbo/vbo_split_copy.c',
             'main/varray.c', 'main/texstore.c', 'drivers/dri/savage/savagetex.c', 'drivers/dri/common/texmem.c')
    for rel in [*EXPECTED, *('src/mesa/' + unit for unit in extra)]:
        vendored = VENDOR / rel
        assert hashlib.sha256(vendored.read_bytes()).hexdigest() == port_pins.get(rel, pins[rel]), rel + ': input changed'
        names = mesa['CORE_PATCHES'][rel]
        assert names and all(n in listing for n in names), (rel, names)
        copy = mesa['core_patched'](rel)
        assert copy.is_file() and copy.read_bytes() != vendored.read_bytes(), copy
        assert sources.count(copy) == 1 and vendored not in sources, rel + ': the SDK compiles the patched copy'
        if rel not in EXPECTED:
            print(f'{rel} input pin, patch records and compiled copy PASS', flush=True)
            continue
        removed_expected, added_expected = EXPECTED[rel]
        diff = subprocess.run(['diff', '-u', str(vendored), str(copy)], capture_output=True, text=True).stdout
        added = [l[1:].strip() for l in diff.splitlines() if l.startswith('+') and not l.startswith('+++')]
        removed = [l[1:].strip() for l in diff.splitlines() if l.startswith('-') and not l.startswith('---')]
        code = [a for a in added if a and not a.startswith(('/*', '*'))]
        assert removed == removed_expected, (rel, removed)
        assert sorted(code) == sorted(added_expected), (rel, code)
        print(f'{rel}: release pin; {", ".join(names)} applied exactly to {copy.relative_to(ROOT)}, '
              f'which sdk/mesa/build.py compiles; the copy differs by the listed change only PASS', flush=True)

    matrix = mesa['core_patched']('src/mesa/main/matrix.c').read_text()
    functions = re.findall(r'\n(\w+)\s*\([^;{]*\)\s*\n\{\n(.*?)\n\}\n', matrix, re.S)
    stack_users = {name: body for name, body in functions if 'CurrentStack' in body}
    assert set(stack_users) >= {'_mesa_Frustum', '_mesa_Ortho', '_mesa_MatrixMode', '_mesa_PushMatrix',
                                '_mesa_PopMatrix', '_mesa_LoadIdentity', '_mesa_LoadMatrixf', '_mesa_MultMatrixf',
                                '_mesa_Rotatef', '_mesa_Scalef', '_mesa_Translatef'}, sorted(stack_users)
    for name, body in stack_users.items():
        if name == '_mesa_MatrixMode':
            assert 'if (ctx->Texture.CurrentUnit < ctx->Const.MaxTextureCoordUnits) {' in body, name
        elif 'ctx->CurrentStack = ' in body:
            raise AssertionError(name + ' selects a stack')
        else:
            # The pointer may be copied first (struct gl_matrix_stack *stack =
            # ctx->CurrentStack;); the check precedes every use of the stack.
            guard = body.find('invalid_texture_matrix(ctx, ')
            uses = [m.start() for m in re.finditer(r'\bstack->|ctx->CurrentStack->', body)]
            assert uses and 0 <= guard < min(uses), name + ': matrix command without the unit check'
    print(f'matrix.c: {len(stack_users) - 1} matrix commands refuse a unit at or above MaxTextureCoordUnits before '
          'ctx->CurrentStack; glMatrixMode selects a stack only below it PASS', flush=True)

    found = set()
    for path in sorted((VENDOR / 'src/mesa').rglob('*.c')):
        rel = str(path.relative_to(VENDOR))
        if '/drivers/dri/' in rel:
            continue
        text = path.read_text(errors='replace')
        for index in re.findall(r'TextureMatrixStack\[[^\]]+\]', text):
            found.add((rel, index))
    unknown = found - set(BOUNDED)
    assert not unknown, ('unaudited TextureMatrixStack index', sorted(unknown))
    print(f'core: {len(found)} TextureMatrixStack indexes, each bounded by MaxTextureCoordUnits, a parser limit, '
          'a clamp or EXTRA_VALID_TEXTURE_UNIT PASS', flush=True)


if __name__ == '__main__':
    main()
