#!/usr/bin/env python3
"""fx-d3dbeta round 2: the Mesa 7.11.2 core patches 0005-0010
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
3. The GLSL host units are compiled from the patched copies too.

The behaviour itself runs in every Direct3D family boundary
(tests/host/win32/d3d9/mesa_common.inc texture_matrix_units, at the highest
unit glActiveTexture accepts) and under UBSan on Intel gen2 and the E7221
(tests/host/win32/d3d9 build_runner(sanitize='undefined'))."""
from pathlib import Path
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
        [],
        ['if (unlikely((pname == GL_CURRENT_MATRIX_ARB ||', 'pname == GL_TRANSPOSE_CURRENT_MATRIX_ARB ||',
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
    mesa = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
    pins = json.loads((VENDOR / 'UPSTREAM.json').read_text())['files']
    listing = (VENDOR / 'CORE-PATCHES.md').read_text()
    sources = mesa['sources']()
    for rel, (removed_expected, added_expected) in EXPECTED.items():
        vendored = VENDOR / rel
        assert hashlib.sha256(vendored.read_bytes()).hexdigest() == pins[rel], rel + ': vendored file changed'
        names = mesa['CORE_PATCHES'][rel]
        assert all(n in listing for n in names), (rel, names)
        copy = mesa['core_patched'](rel)
        assert copy.is_file() and copy.read_bytes() != vendored.read_bytes(), copy
        assert copy in sources and vendored not in sources, rel + ': the SDK compiles the patched copy'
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
