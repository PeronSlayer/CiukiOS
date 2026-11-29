#!/usr/bin/env python3
"""fx-sis315 round 3: the SiS 315/330 GL module of the image.

Built by `make apps` (apps/build_apps.py) into build/apps/win32/sis315 and staged by
scripts/build_image.py (win32_payloads) from its manifest, never built from the image path:

  CIUKIGL-SIS315.DLL   the module opengl32 loads by name for the kernel's DRM family 17
      (sdk/win32/opengl32/module.c gl_module_dll): the Mesa 6.5.3 core, the CiukiOS SiS 315/330
      renderer, its DRI bootstrap and the shared copied device (sdk/mesa-historical/sis315_module.py
      build_pe).

It goes to C:\\WINDOWS\\SYSTEM beside the other GL modules, where LoadLibraryA finds a system DLL;
it is not a builtin. The Mesa 6.5.3 notices are already staged (/system/licenses/Mesa-historical-*,
build_image.py). The build is cached on the hash of its inputs; a cached build is accepted only when
the DLL still has its recorded hash. The same pattern as scripts/win32/i740.py (fx-i740 round 3);
where scripts/win32/glmodules.py exists (wt/gpuhist round 18), this module is its entry
'CIUKIGL-SIS315.DLL': ('sis315', 17, 'ciukigl-sis315.dll') with this recipe.

  sis315.py [--out DIR]           build (or accept the cached build) and print the manifest
  sis315.py --check [--out DIR]   verify the manifest only (exit 1 when stale)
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
OUT = ROOT / 'build/apps/win32/sis315'
RECIPE = ROOT / 'sdk/mesa-historical/sis315_module.py'
NAME = 'CIUKIGL-SIS315.DLL'
SOURCE = 'ciukigl-sis315.dll'
FAMILY = 17
ALLOWED_IMPORTS = {'msvcrt.dll', 'kernel32.dll'}
SYSTEM = '/WINDOWS/SYSTEM/'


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
    """The files the DLL is built from, relative to ROOT."""
    sdk = ROOT / 'sdk/mesa-historical'
    files = [Path(__file__).resolve(), RECIPE, sdk / 'build.py']
    files += sorted(sdk.glob('sis315_*.[ch]'))
    files += [p for p in (ROOT / 'sdk/gallium/platform').rglob('*') if p.is_file()]
    files += [ROOT / 'sdk/mesa/ciuki_mesa.h', ROOT / 'sdk/mesa/device.h', ROOT / 'sdk/mesa/device.c',
              ROOT / 'sdk/mesa/driver.h', ROOT / 'sdk/gallium/profiles.py',
              ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json', ROOT / 'src/kernel/include/ciuki/abi.h',
              ROOT / 'third_party/mesa-6.5.3-historical/SHA256SUMS']
    return sorted({p for p in files if p.is_file() and '__pycache__' not in p.parts})


def inputs_key():
    h = hashlib.sha256()
    for path in inputs():
        h.update(path.relative_to(ROOT).as_posix().encode() + b'\0' + sha(path).encode() + b'\n')
    return h.hexdigest()


def imports(path):
    text = subprocess.run(['llvm-readobj', '--coff-imports', str(path)], capture_output=True, text=True,
                          check=True).stdout
    return sorted({m.lower() for m in re.findall(r'^\s*Name: (\S+\.dll)\s*$', text, re.M | re.I)})


def exports(path):
    text = subprocess.run(['llvm-readobj', '--coff-exports', str(path)], capture_output=True, text=True,
                          check=True).stdout
    return sorted(set(re.findall(r'^\s*Name: (\S+)\s*$', text, re.M)))


def manifest_ok(out=OUT, key=None):
    path = Path(out) / 'sis315.json'
    if not path.is_file():
        return False
    data = json.loads(path.read_text())
    if key is not None and data.get('inputs_sha256') != key:
        return False
    dll = Path(out) / 'pe' / NAME
    return dll.is_file() and sha(dll) == data.get('dlls', {}).get(NAME, {}).get('sha256')


def build(out=OUT, jobs=2, log=print):
    """Build the DLL (or accept the cached build of the same inputs); returns the manifest."""
    out = Path(out)
    key = inputs_key()
    if manifest_ok(out, key):
        log('[sis315] cached SiS 315/330 GL module current')
        return json.loads((out / 'sis315.json').read_text())
    work = out / 'work'
    shutil.rmtree(work, ignore_errors=True)
    shutil.rmtree(out / 'pe', ignore_errors=True)
    recipe = _load('ciuki_sis315_module_build', RECIPE)
    built = Path(recipe.build_pe(work, min(jobs, 2)))
    if built.name.lower() != SOURCE:
        raise ValueError(f'sis315: the recipe produced {built.name}, not {SOURCE}')
    (out / 'pe').mkdir(parents=True, exist_ok=True)
    target = out / 'pe' / NAME
    shutil.copyfile(built, target)
    found = imports(target)
    extra = sorted(set(found) - ALLOWED_IMPORTS)
    if extra:
        raise ValueError(f'sis315: {NAME} imports {extra} (allowed: {sorted(ALLOWED_IMPORTS)})')
    names = exports(target)
    record = {'sha256': sha(target), 'size': target.stat().st_size, 'source': SOURCE, 'imports': found,
              'exports': names}
    data = {'schema': 1, 'inputs_sha256': key, 'image_directory': SYSTEM, 'dlls': {NAME: record},
            'drm_family': FAMILY, 'runtime_qualified': False,
            'note': 'fx-sis315 round 3: host-model evidence only (verifier, executor, chip model, vendor-capture '
                    'diagnostic, module path over the copied device); runtime_qualified is set by the lead\'s '
                    'hardware gate'}
    (out / 'sis315.json').write_text(json.dumps(data, indent=1, sort_keys=True) + '\n')
    shutil.rmtree(work, ignore_errors=True)
    log(f'[sis315] built {NAME} -> {out / "pe"}')
    return data


def stage(out=OUT):
    """The image path of the DLL, verified against the manifest (build_image.py win32_payloads);
    never builds."""
    out = Path(out)
    if not manifest_ok(out):
        raise ValueError('sis315 GL module missing or changed (run make apps: scripts/win32/sis315.py)')
    return {SYSTEM + NAME: out / 'pe' / NAME}


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=OUT)
    ap.add_argument('--jobs', type=int, default=2)
    ap.add_argument('--check', action='store_true')
    args = ap.parse_args()
    if args.check:
        ok = manifest_ok(args.out, inputs_key())
        print('[sis315] ' + ('current' if ok else 'stale or missing'))
        sys.exit(0 if ok else 1)
    print(json.dumps(build(args.out, args.jobs), indent=1, sort_keys=True))
