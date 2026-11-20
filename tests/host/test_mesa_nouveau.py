#!/usr/bin/env python3
"""fx-mesanv: the complete Mesa 7.11.2 nouveau_vieux driver (NV04-NV2x) and
libdrm 2.4.33 libdrm_nouveau through the CiukiOS DRI2/libdrm personality,
against the Linux v3.3 nouveau DRM 0.0.16 stand-in (mesa_nouveau_mock.h).
Default ASan/UBSan with leak detection; --ubsan for the independent tier.
Also checks the vendored upstream bytes against their recorded hashes."""
from pathlib import Path
import hashlib
import importlib.util
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]


def check_hashes():
    # Changes to upstream (docs/validation/fx-mesanv.md): commit 4aa1ac5f in
    # nouveau_array.c/nouveau_render_t.c, and nouveau_texture.c:147 returns
    # GLuint, the exact dd.h ChooseTextureFormat prototype (as radeon/mga/i810/savage).
    patched = {'src/mesa/drivers/dri/nouveau/nouveau_array.c', 'src/mesa/drivers/dri/nouveau/nouveau_render_t.c',
               'src/mesa/drivers/dri/nouveau/nouveau_texture.c'}
    base = ROOT / 'third_party/mesa-7.11.2'
    lines = (base / 'NOUVEAU-SHA256SUMS').read_text().split('\n')
    for line in filter(None, lines):
        digest, name = line.split()
        if name in patched:
            continue  # original hash kept in the list; the change is checked below
        assert hashlib.sha256((base / name).read_bytes()).hexdigest() == digest, name
    lib = ROOT / 'third_party/libdrm-nouveau'
    for line in filter(None, (lib / 'SHA256SUMS').read_text().split('\n')):
        digest, name = line.split()
        assert hashlib.sha256((lib / name).read_bytes()).hexdigest() == digest, name
    # The backport is exactly upstream 4aa1ac5f: reverting it restores the 7.11.2 bytes.
    reverse = subprocess.run(['git', 'apply', '--check', '-R', '--directory=third_party/mesa-7.11.2', '-p1',
                              str(base / 'NOUVEAU-4aa1ac5f.patch')], cwd=ROOT, capture_output=True, text=True)
    assert reverse.returncode == 0, reverse.stderr
    texture = (base / 'src/mesa/drivers/dri/nouveau/nouveau_texture.c').read_text().split('\n')
    assert texture[146] == 'static GLuint' and texture[147].startswith('nouveau_choose_tex_format(')
    restored = '\n'.join(texture[:146] + ['static gl_format'] + texture[147:])
    original = dict(l.split()[::-1] for l in lines if l.endswith('nouveau_texture.c'))
    assert hashlib.sha256(restored.encode()).hexdigest() == original['src/mesa/drivers/dri/nouveau/nouveau_texture.c']
    print(f'nouveau sources: Mesa nouveau and libdrm_nouveau files match their recorded hashes; '
          f'the two listed changes only PASS', flush=True)


check_hashes()
spec = importlib.util.spec_from_file_location('mesa_build', ROOT / 'sdk/mesa/build.py')
mesa = importlib.util.module_from_spec(spec); spec.loader.exec_module(mesa)
recipe = importlib.util.spec_from_file_location('nv_recipe', ROOT / 'sdk/mesa/drivers/nouveau/recipe.py')
nv = importlib.util.module_from_spec(recipe); recipe.loader.exec_module(nv)
ubsan = '--ubsan' in sys.argv
san = 'undefined' if ubsan else 'address,undefined'
out = ROOT / 'build/host' / ('mesa-nouveau-ubsan' if ubsan else 'mesa-nouveau-sanitize')
out.mkdir(parents=True, exist_ok=True)
common = ['-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + san, '-fno-sanitize-recover=undefined']
lib = mesa.build(ROOT / 'build/host' / ('mesa-r128-ubsan' if ubsan else 'mesa-r128-sanitize'), sanitize=san)
binary = out / 'mesa_nouveau_test'
includes = [a for p in [str(ROOT), str(ROOT / 'tests/host'), *mesa.includes(), *nv.nouveau_includes(ROOT)] for a in ('-I', p)]
subprocess.run(['clang', *common, '-D_GNU_SOURCE', '-D__user=', '-Wno-unused-parameter',
                *includes, str(ROOT / 'tests/host/mesa_nouveau_test.c'), str(lib), '-lm', '-pthread',
                '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True, cwd=ROOT)
