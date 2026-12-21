#!/usr/bin/env python3
"""fx-gpuhist round 18 (decision 1): the GL modules of the display driver model, staged in the image.

opengl32.dll selects one module per process by the DRM family the kernel reports
(sdk/win32/opengl32/module.c gl_module_dll) and loads it by name, as the Windows OpenGL runtime
loads the ICD a display driver names. Until this recipe no image carried any of them, so every
Gallium family and the Riva 128 fell back to the software provider (the module load is refused and
recorded once). Built by `make apps` (apps/build_apps.py) into build/apps/win32/glmodules and staged
by scripts/build_image.py (win32_payloads) from its manifest, never built from the image path:

  CIUKIGL-SOFTPIPE.DLL   Mesa 21.3.9 Gallium core with softpipe: the selectable software provider
                         (CIUKI_GL_SOFTWARE=softpipe, family 0x8001, lead decision D4);
  CIUKIGL-SVGA.DLL       softpipe + the VMware SVGA II pipe driver (family 13);
  CIUKIGL-I915.DLL       softpipe + Mesa i915 + libdrm_intel (family 14, gen2/gen3);
  CIUKIGL-NV30.DLL       softpipe + Mesa nv30 + libdrm_nouveau (family 12, NV30-NV4x);
  CIUKIGL-RIVA128.DLL    the Utah-GLX NV03 driver (Mesa 3.2 core), family 16 (fx-gpuhist round 17);
  CIUKIGL-S3V.DLL        the original Mesa 6.5.3 s3v DRI client (S3 ViRGE/Trio3D), its X-less loader and the client
                         library, family 20 (fx-gpuhist round 20; no Expat code is linked, round 22).
  CIUKIGL-TRIDENT.DLL    the Mesa 6.5.3 trident DRI client with the CiukiOS renderer (every Trident 3D chip: Blade
                         engine and XP engine), its X-less loader and client library, family 21 (fx-tridentxp round 3;
                         no Expat code is linked, round 7).
  CIUKIGL-I740.DLL       the Mesa 6.5.3 core with the CiukiOS Intel740 renderer, its DRI bootstrap and the shared
                         copied device (sdk/mesa-historical/i740/build.py build_pe), family 19 (fx-i740 round 3; its
                         own recipe scripts/win32/i740.py was folded into this one by fx-gpumerge round 4, driver
                         rule 3: one staging implementation for every family's ICD).
  CIUKIGL-R300.DLL       softpipe + Mesa r300 + libdrm_radeon (family 11, ATI R300-R500; fx-r300 continuation 16),
                         staged by fx-gpumerge round 4 (lead decision 2: family 11 gets hardware 3D).
  CIUKIGL-SIS315.DLL     the Mesa 6.5.3 core with the CiukiOS SiS 315/330 renderer (the command grammar of SiS's own
                         Windows ICD, owner decision 2026-11-28), its DRI bootstrap and the shared copied device
                         (sdk/mesa-historical/sis315_module.py build_pe), family 17 (fx-sis315 round 3; its own
                         recipe scripts/win32/sis315.py was folded into this one by fx-gpumerge round 5, as the i740's).
  CIUKIGL-CHROME9.DLL    softpipe + the VIA Chrome9 Gallium driver (rxrbln/via-chrome9 f27a5925, written for Mesa 26.2.2)
                         back-ported onto the Mesa 21.3.9 core with three Mesa 26.2.2 NIR passes, family 24 (VX900
                         Chrome9 HD; fx-chromeh6 part 4, owner decision D1; sdk/gallium/chrome9/).

All go to C:\\WINDOWS\\SYSTEM beside the 3dfx modules (scripts/win32/voodoo.py), where LoadLibrary finds
them: plain system DLLs, so the System File Checker baseline (/windows/system/) covers them.

Every family in opengl32's table has its module staged (fx-gpumerge round 4, lead decision 2, admitted the last one,
family 11 ATI R300); FALLBACK records a family whose module is deliberately left out (none today), and the
host check (tests/host/test_glmodules_image.py) fails when a family appears in opengl32's table
without either a staged module or a recorded fallback.

The build is cached on the hash of its inputs (the recipes, sdk/gallium, sdk/utah-historical, the
cm_* boundary headers, the vendored trees); a cached build is accepted only when every DLL still has its
recorded hash.

  glmodules.py [--out DIR] [--jobs N]     build (or accept the cached build) and print the manifest
  glmodules.py --check [--out DIR]        verify the manifest only (exit 1 when stale)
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
OUT = ROOT / 'build/apps/win32/glmodules'
GALLIUM_RECIPE = ROOT / 'sdk/gallium/build.py'
RIVA_RECIPE = ROOT / 'sdk/utah-historical/target.py'
S3V_RECIPE = ROOT / 'sdk/mesa-historical/target.py'
I740_RECIPE = ROOT / 'sdk/mesa-historical/i740/build.py'
SIS315_RECIPE = ROOT / 'sdk/mesa-historical/sis315_module.py'
SYSTEM = '/WINDOWS/SYSTEM/'
CRT = {'msvcrt.dll', 'kernel32.dll'}
# image name -> (family key, opengl32 family number, DLL name the recipe produces)
MODULES = {
    'CIUKIGL-SOFTPIPE.DLL': ('softpipe', 0x8001, 'ciukigl-softpipe.dll'),
    'CIUKIGL-SVGA.DLL': ('svga', 13, 'ciukigl-svga.dll'),
    'CIUKIGL-I915.DLL': ('i915', 14, 'ciukigl-i915.dll'),
    'CIUKIGL-NV30.DLL': ('nv30', 12, 'ciukigl-nv30.dll'),
    'CIUKIGL-RIVA128.DLL': ('riva128', 16, 'ciukigl-riva128.dll'),
    'CIUKIGL-S3V.DLL': ('s3v', 20, 'ciukigl-s3v.dll'),
    'CIUKIGL-TRIDENT.DLL': ('trident', 21, 'ciukigl-trident.dll'),
    'CIUKIGL-I740.DLL': ('i740', 19, 'ciukigl-i740.dll'),        # fx-i740 round 3; here since fx-gpumerge round 4
    'CIUKIGL-R300.DLL': ('r300', 11, 'ciukigl-r300.dll'),        # fx-gpumerge round 4, lead decision 2
    'CIUKIGL-SIS315.DLL': ('sis315', 17, 'ciukigl-sis315.dll'),  # fx-sis315 round 3; here since fx-gpumerge round 5
    'CIUKIGL-CHROME9.DLL': ('chrome9', 24, 'ciukigl-chrome9.dll'),  # fx-chromeh6 part 4 (Mesa 26.2.2 driver back-port)
}
# opengl32 families whose module is not staged, with the reason (the software provider serves them).
# fx-gpumerge round 4 (lead decision 2): empty; family 11 (ATI R300) left it when its module was staged.
FALLBACK = {}
NOTICES = {
    '/system/licenses/Mesa-21.3.9-NOTICE.txt': ROOT / 'third_party/mesa-21.3.9/NOTICE.txt',
    '/system/licenses/Mesa-21.3.9-UPSTREAM.json': ROOT / 'third_party/mesa-21.3.9/UPSTREAM.json',
    '/system/licenses/libdrm-2.4.110-NOTICE.txt': ROOT / 'third_party/libdrm-2.4.110/NOTICE.txt',
    '/system/licenses/UtahGLX-NOTICE.txt': ROOT / 'third_party/utah-glx-historical/NOTICE.txt',
    '/system/licenses/UtahGLX-UPSTREAM.json': ROOT / 'third_party/utah-glx-historical/UPSTREAM.json',
    '/system/licenses/Mesa-6.5.3-historical-NOTICE.txt': ROOT / 'third_party/mesa-6.5.3-historical/NOTICE.txt',
    '/system/licenses/Mesa-6.5.3-historical-UPSTREAM.json': ROOT / 'third_party/mesa-6.5.3-historical/UPSTREAM.json',
    '/system/licenses/XorgClientHeaders-NOTICE.txt': ROOT / 'third_party/xorg-client-headers/NOTICE.txt',
    '/system/licenses/XorgClientHeaders-UPSTREAM.json': ROOT / 'third_party/xorg-client-headers/UPSTREAM.json',
    # fx-chromeh6 part 4: the Chrome9 Gallium driver and the Mesa 26.2.2 NIR passes in CIUKIGL-CHROME9.DLL
    '/system/licenses/VIA-Chrome9-NOTICE.txt': ROOT / 'third_party/via-chrome9-f27a5925/NOTICE.txt',
    '/system/licenses/VIA-Chrome9-UPSTREAM.json': ROOT / 'third_party/via-chrome9-f27a5925/UPSTREAM.json',
    '/system/licenses/Mesa-26.2.2-NIR-NOTICE.txt': ROOT / 'third_party/mesa-26.2.2-nir/NOTICE.txt',
    '/system/licenses/Mesa-26.2.2-NIR-UPSTREAM.json': ROOT / 'third_party/mesa-26.2.2-nir/UPSTREAM.json',
}
# The vendored trees the modules are compiled from (hashed whole into the cache key).
TREES = ('third_party/mesa-21.3.9', 'third_party/libdrm-2.4.110', 'third_party/libdrm-intel',
         'third_party/libdrm-nouveau', 'third_party/libdrm-headers', 'third_party/utah-glx-historical',
         'third_party/xorg-client-headers/upstream', 'third_party/mesa-6.5.3-historical',
         'third_party/historical-dri1-ddx/s3v', 'third_party/via-chrome9-f27a5925/mesa', 'third_party/mesa-26.2.2-nir')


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


def _files(folder, suffixes=None):
    return [p for p in Path(folder).rglob('*')
            if p.is_file() and '__pycache__' not in p.parts and (suffixes is None or p.suffix in suffixes)]


def inputs():
    """The files the eleven DLLs are built from, relative to ROOT."""
    files = [Path(__file__).resolve()]
    for folder in ('sdk/gallium', 'sdk/utah-historical', 'sdk/mesa-historical'):
        files += _files(ROOT / folder)
    files += [p for p in (ROOT / 'sdk/mesa').glob('*') if p.is_file()]
    files += [ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json']
    files += _files(ROOT / 'src/kernel/include/ciuki', {'.h'})
    files += _files(ROOT / 'src/kernel/drivers/video/riva128', {'.h'})
    files += _files(ROOT / 'src/kernel/drivers/video/trident', {'.h'})   # the Trident wire numbers (round 3)
    files += [ROOT / 'config/netsurf.json']   # the pin of the Expat declarations xmlconfig.c includes (no Expat code is linked)
    for tree in TREES:
        files += _files(ROOT / tree)
    return sorted({p for p in files if p.is_file()})


def inputs_key():
    h = hashlib.sha256()
    for path in inputs():
        h.update(path.relative_to(ROOT).as_posix().encode() + b'\0' + sha(path).encode() + b'\n')
    return h.hexdigest()


def imported_functions(path):
    """{dll: sorted names} of a PE's named imports (llvm-readobj)."""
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


def exported_names(path):
    text = subprocess.run(['llvm-readobj', '--coff-exports', str(path)], capture_output=True, text=True,
                          check=True).stdout
    return sorted(re.findall(r'^\s*Name: (\S+)\s*$', text, re.M))


def manifest_ok(out=OUT, key=None):
    path = Path(out) / 'glmodules.json'
    if not path.is_file():
        return False
    data = json.loads(path.read_text())
    if key is not None and data.get('inputs_sha256') != key:
        return False
    return set(data.get('dlls', {})) == set(MODULES) and all(
        (Path(out) / 'pe' / name).is_file() and sha(Path(out) / 'pe' / name) == entry['sha256']
        for name, entry in data['dlls'].items())


def build(out=OUT, jobs=4, log=print):
    """Build the eleven DLLs (or accept the cached build of the same inputs); returns the manifest."""
    out = Path(out)
    key = inputs_key()
    if manifest_ok(out, key):
        log('[glmodules] cached GL modules current')
        return json.loads((out / 'glmodules.json').read_text())
    work = out / 'work'
    shutil.rmtree(out / 'pe', ignore_errors=True)
    shutil.rmtree(work, ignore_errors=True)
    gallium = _load('ciuki_glmodules_gallium', GALLIUM_RECIPE)
    riva = _load('ciuki_glmodules_riva', RIVA_RECIPE)
    s3v = _load('ciuki_glmodules_s3v', S3V_RECIPE)
    built = {}
    for name, (family, _number, source) in MODULES.items():
        if family == 'riva128':
            result = riva.build(work / 'riva128', profile='pe')
            built[source] = work / 'riva128' / result['module']['file']
        elif family in ('s3v', 'trident'):
            result = s3v.build_module(work / family, family)
            built[source] = work / family / result['module']['file']
        elif family == 'i740':
            built[source] = Path(_load('ciuki_glmodules_i740', I740_RECIPE).build_pe(work / 'i740', jobs))
        elif family == 'sis315':
            built[source] = Path(_load('ciuki_glmodules_sis315', SIS315_RECIPE).build_pe(work / 'sis315', min(jobs, 2)))
        else:
            built[source] = Path(gallium.build_profile(work / family, 'pe', jobs, family))
        log(f'[glmodules] {name}: {built[source].stat().st_size} bytes')
    (out / 'pe').mkdir(parents=True, exist_ok=True)
    records = {}
    for name, (family, number, source) in sorted(MODULES.items()):
        target = out / 'pe' / name
        shutil.copyfile(built[source], target)
        found = imported_functions(target)
        extra = sorted(set(found) - CRT)
        if extra:
            raise ValueError(f'glmodules: {name} imports {extra} (allowed: {sorted(CRT)})')
        records[name] = {'sha256': sha(target), 'size': target.stat().st_size, 'source': source, 'family': family,
                         'opengl32_family': number, 'imports': sorted(found),
                         'exports': exported_names(target)}
    data = {'schema': 1, 'inputs_sha256': key, 'image_directory': SYSTEM, 'dlls': records,
            'fallback': {str(k): v for k, v in sorted(FALLBACK.items())},
            'notices': {k: v.relative_to(ROOT).as_posix() for k, v in NOTICES.items()},
            'runtime_qualified': False,
            'note': 'fx-gpuhist round 18: host-model and Wine/PE evidence only; runtime_qualified is set by '
                    'the lead\'s hardware gate'}
    (out / 'glmodules.json').write_text(json.dumps(data, indent=1, sort_keys=True) + '\n')
    shutil.rmtree(work, ignore_errors=True)
    log(f'[glmodules] built {len(records)} DLLs -> {out / "pe"}')
    return data


def stage(out=OUT):
    """The image paths of the eleven DLLs, verified against the manifest (build_image.py
    win32_payloads); never builds."""
    out = Path(out)
    if not manifest_ok(out):
        raise ValueError('GL module DLLs missing or changed (run make apps: scripts/win32/glmodules.py)')
    return {SYSTEM + name: out / 'pe' / name for name in sorted(MODULES)}


def notice_sources():
    """The Mesa 21.3.9, libdrm, Utah-GLX and X11 header notices for /system/licenses (build_image.py)."""
    return dict(NOTICES)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=OUT)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--check', action='store_true')
    args = ap.parse_args()
    if args.check:
        ok = manifest_ok(args.out, inputs_key())
        print('[glmodules] ' + ('current' if ok else 'stale or missing'))
        sys.exit(0 if ok else 1)
    print(json.dumps(build(args.out, args.jobs), indent=1, sort_keys=True))
