#!/usr/bin/env python3
"""fx-voodoo12 round 4: the 3dfx Voodoo Graphics (121a:0001) / Voodoo2
(121a:0002) payload of the image.

Built by `make apps` (apps/build_apps.py) into build/apps/win32/voodoo and
staged by scripts/build_image.py (win32_payloads) from its manifest, never
built from the image path:

  CIUKIGL-VOODOO1.DLL, CIUKIGL-VOODOO2.DLL   the GL modules opengl32 loads by
      name for the board (sdk/win32/opengl32/module.c): the complete Mesa
      6.2.1 core with fxMesa over Glide3x sst1 / cvg (sdk/voodoo/mesa/build.py,
      PE profile);
  GLIDE2X.DLL, GLIDE3X.DLL                   the Glide game DLLs: front DLLs
      that load the board's build (sdk/voodoo/glide/dll.py, front.c);
  GLIDE2X-VOODOO1.DLL, GLIDE2X-VOODOO2.DLL,
  GLIDE3X-VOODOO1.DLL, GLIDE3X-VOODOO2.DLL   the per-chip Glide2x/Glide3x
      builds with the CiukiOS window copy (window.c).

All eight go to C:\\WINDOWS\\SYSTEM, where the 3dfx kits copied GLIDE2X.DLL
and GLIDE3X.DLL (Voodoo Graphics kit 3.01.00 voodoo.inf and Voodoo2 kit
3.02.02 voodoo2.inf, [Voodoo.Copy]/[Voodoo2.Copy] to DestDirs 11, the
Windows 98 system directory). They are not builtins: a builtin binds to the
system copy whatever the program ships (scripts/win32/import_closure.py,
the loader's locate()), while a plain system DLL leaves a game's own
glide2x.dll next to its executable first, as the Windows search order does.

The image also carries the Mesa 6.2.1 notices (notice_sources); Glide's
LICENSE/NOTICE/UPSTREAM.json are already staged for the h5 Glide
(build_image.py). The build is cached on the hash of its inputs (the
recipes, sdk/voodoo, the cm_* boundary headers, the Gallium PE profile and
the vendored trees' SHA256SUMS); a cached build is accepted only when every
DLL still has its recorded hash.

  voodoo.py [--out DIR]     build (or accept the cached build) and print the manifest
  voodoo.py --check [--out DIR]   verify the manifest only (exit 1 when stale)
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import argparse
import hashlib
import importlib.util
import json
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/apps/win32/voodoo'
MESA_RECIPE = ROOT / 'sdk/voodoo/mesa/build.py'
GLIDE_RECIPE = ROOT / 'sdk/voodoo/glide/dll.py'
# image name -> (recipe output name, imports the DLL may have)
CRT = {'msvcrt.dll', 'kernel32.dll'}
DLLS = {
    'CIUKIGL-VOODOO1.DLL': ('ciukigl-voodoo1.dll', CRT),
    'CIUKIGL-VOODOO2.DLL': ('ciukigl-voodoo2.dll', CRT),
    'GLIDE2X.DLL': ('glide2x.dll', CRT | {'advapi32.dll'}),
    'GLIDE3X.DLL': ('glide3x.dll', CRT | {'advapi32.dll'}),
    'GLIDE2X-VOODOO1.DLL': ('glide2x-voodoo1.dll', CRT | {'advapi32.dll', 'user32.dll', 'gdi32.dll'}),
    'GLIDE2X-VOODOO2.DLL': ('glide2x-voodoo2.dll', CRT | {'advapi32.dll', 'user32.dll', 'gdi32.dll'}),
    'GLIDE3X-VOODOO1.DLL': ('glide3x-voodoo1.dll', CRT | {'advapi32.dll', 'user32.dll', 'gdi32.dll'}),
    'GLIDE3X-VOODOO2.DLL': ('glide3x-voodoo2.dll', CRT | {'advapi32.dll', 'user32.dll', 'gdi32.dll'}),
}
SYSTEM = '/WINDOWS/SYSTEM/'
NOTICES = {
    '/system/licenses/Mesa-6.2.1-NOTICE.txt': ROOT / 'third_party/mesa-6.2.1/NOTICE.txt',
    '/system/licenses/Mesa-6.2.1-COPYING.txt': ROOT / 'third_party/mesa-6.2.1/docs/COPYING',
    '/system/licenses/Mesa-6.2.1-license.html': ROOT / 'third_party/mesa-6.2.1/docs/license.html',
    '/system/licenses/Mesa-6.2.1-UPSTREAM.json': ROOT / 'third_party/mesa-6.2.1/UPSTREAM.json',
}


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


def inputs():
    """The files the eight DLLs are built from, relative to ROOT."""
    files = [Path(__file__).resolve()]
    for folder in (ROOT / 'sdk/voodoo', ROOT / 'sdk/gallium/platform'):
        files += [p for p in folder.rglob('*') if p.is_file() and '__pycache__' not in p.parts]
    # The client now includes a generated original INI compilation view.
    # SHA256SUMS covers original bytes, so it cannot invalidate the payload
    # cache when a CiukiOS adaptation or generated dependency changes.
    ini = ROOT / 'third_party/glide3x/ciuki'
    files += list(ini.glob('ini*')) + list((ini / 'gen').glob('ini_*.h')) + list(ini.glob('generate_ini*.py'))
    files += [ini / 'gen/video_settings.h']
    files += [ROOT / 'sdk/mesa/ciuki_mesa.h', ROOT / 'sdk/mesa/device.h', ROOT / 'sdk/gallium/profiles.py',
              ROOT / 'sdk/mesa/build.py', ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json',
              ROOT / 'third_party/mesa-6.2.1/SHA256SUMS', ROOT / 'third_party/glide3x/SHA256SUMS',
              ROOT / 'src/kernel/drivers/video/voodoo/voodoo_wire.h']
    return sorted({p for p in files if p.is_file()})


def inputs_key():
    h = hashlib.sha256()
    for path in inputs():
        h.update(path.relative_to(ROOT).as_posix().encode() + b'\0' + sha(path).encode() + b'\n')
    return h.hexdigest()


def imports(path):
    """Imported DLL names (lower case) of a PE, from llvm-readobj."""
    text = subprocess.run(['llvm-readobj', '--coff-imports', str(path)], capture_output=True, text=True,
                          check=True).stdout
    return sorted({m.lower() for m in re.findall(r'^\s*Name: (\S+\.dll)\s*$', text, re.M | re.I)})


def imported_functions(path):
    """{dll: sorted names} of a PE's named imports."""
    text = subprocess.run(['llvm-readobj', '--coff-imports', str(path)], capture_output=True, text=True,
                          check=True).stdout
    out, current = {}, None
    for line in text.splitlines():
        m = re.match(r'^\s*Name: (\S+\.dll)\s*$', line, re.I)
        if m:
            current = m.group(1).lower()
            out.setdefault(current, set())
            continue
        m = re.match(r'^\s*Symbol: (\S+)', line)
        if m and current:
            out[current].add(m.group(1))
    return {k: sorted(v) for k, v in out.items()}


def manifest_ok(out=OUT, key=None):
    path = Path(out) / 'voodoo.json'
    if not path.is_file():
        return False
    data = json.loads(path.read_text())
    if key is not None and data.get('inputs_sha256') != key:
        return False
    return set(data.get('dlls', {})) == set(DLLS) and all(
        (Path(out) / 'pe' / name).is_file() and sha(Path(out) / 'pe' / name) == entry['sha256']
        for name, entry in data['dlls'].items())


def build(out=OUT, jobs=4, log=print):
    """Build the eight DLLs (or accept the cached build of the same inputs);
    returns the manifest."""
    out = Path(out)
    key = inputs_key()
    if manifest_ok(out, key):
        log('[voodoo] cached Voodoo Graphics/Voodoo2 DLLs current')
        return json.loads((out / 'voodoo.json').read_text())
    work = out / 'work'
    shutil.rmtree(out / 'pe', ignore_errors=True)
    mesa = _load('ciuki_voodoo_mesa_build', MESA_RECIPE)
    archives = mesa.build(work / 'mesa', 'pe', tuple(mesa.CHIPS), False, jobs, True)
    built = {}
    for chip in mesa.CHIPS:
        dll = Path(mesa.link_pe(work / 'mesa', chip, archives, [mesa.glide_archive(work / 'mesa', 'pe', chip, jobs)]))
        built[dll.name.lower()] = dll
    glide = _load('ciuki_voodoo_glide_dll', GLIDE_RECIPE)
    images, _exports = glide.build(work / 'glide')
    for name, path in images.items():
        built[Path(path).name.lower()] = Path(path)
    (out / 'pe').mkdir(parents=True, exist_ok=True)
    records = {}
    for name, (source, allowed) in sorted(DLLS.items()):
        if source not in built:
            raise ValueError(f'voodoo: the recipes did not produce {source}')
        target = out / 'pe' / name
        shutil.copyfile(built[source], target)
        found = imports(target)
        extra = sorted(set(found) - allowed)
        if extra:
            raise ValueError(f'voodoo: {name} imports {extra} (allowed: {sorted(allowed)})')
        records[name] = {'sha256': sha(target), 'size': target.stat().st_size, 'source': source, 'imports': found}
    data = {'schema': 1, 'inputs_sha256': key, 'image_directory': SYSTEM, 'dlls': records,
            'notices': {k: v.relative_to(ROOT).as_posix() for k, v in NOTICES.items()},
            'runtime_qualified': False,
            'note': 'fx-voodoo12: host-model evidence only (no board, no QEMU model); runtime_qualified is '
                    'set by the lead\'s hardware gate'}
    (out / 'voodoo.json').write_text(json.dumps(data, indent=1, sort_keys=True) + '\n')
    shutil.rmtree(work, ignore_errors=True)
    log(f'[voodoo] built {len(records)} DLLs -> {out / "pe"}')
    return data


def stage(out=OUT):
    """The image paths of the eight DLLs, verified against the manifest
    (build_image.py win32_payloads); never builds."""
    out = Path(out)
    if not manifest_ok(out):
        raise ValueError('voodoo DLLs missing or changed (run make apps: scripts/win32/voodoo.py)')
    return {SYSTEM + name: out / 'pe' / name for name in sorted(DLLS)}


def notice_sources():
    """The Mesa 6.2.1 notices for /system/licenses (build_image.py)."""
    return dict(NOTICES)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=OUT)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--check', action='store_true')
    args = ap.parse_args()
    if args.check:
        ok = manifest_ok(args.out, inputs_key())
        print('[voodoo] ' + ('current' if ok else 'stale or missing'))
        sys.exit(0 if ok else 1)
    print(json.dumps(build(args.out, args.jobs), indent=1, sort_keys=True))
