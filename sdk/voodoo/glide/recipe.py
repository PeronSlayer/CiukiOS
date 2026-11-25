"""fx-voodoo12 round 2: Glide3x sst1 (Voodoo Graphics, 121a:0001) and cvg
(Voodoo2, 121a:0002) built as CiukiOS clients (sezero/glide 2f226f0f, the
vendored bytes in third_party/glide3x).

Each chip is its upstream Linux build (glide3x/<chip>/glide3/src/
Makefile.linux: GLIDE_OBJECTS and CDEFS, USE_X86 unset, so the C triangle
setup gxdraw.c and the C texture download xtexdl.c), with three changes:

1. The listed upstream changes of PATCHES.md (patches/*.patch): the
   CIUKI_GLIDE_SEAM store seam in the board-access macros (sst1/incsrc/
   sst.h, cvg/incsrc/fxhal.h) and the LFB window hooks in grLfbLock/
   grLfbUnlock (glfb.c). They are applied exactly (patch --fuzz=0) to copies
   in build/external/glide3x-ciuki/, compiled instead of the vendored files
   (the convention of sdk/gallium/build.py PATCHES).
2. The init library (sst1/init + initvg, cvg/init) and the PCI library
   (swlibs/newpci/pcilib) are not compiled: the CiukiOS glue (glue.c,
   init_sst1.c, init_cvg.c) provides every entry point Glide calls; the
   board's PCI configuration, clocks, DAC, video timing and relay belong to
   the kernel owner (src/kernel/drivers/video/voodoo), reached through the
   private CM_VOODOO_* requests (voodoo_wire.h). init/gdebug.c (debug
   printing, no hardware access) stays upstream.
3. Glide's generated headers are static files (generated/<chip>/fxinline.h:
   the same offsetof/sizeof expressions fxgasm.c -inline prints).

API for the module builds (sdk/voodoo/mesa, ciukigl-voodoo1.dll = sst1,
ciukigl-voodoo2.dll = cvg) and the host tests; `root` is the repository
root (pathlib.Path), `chip` is 'sst1' or 'cvg':

  sources(root, chip)           -> [Path] every C unit of the client build:
                                   Glide (patched copies where listed), the
                                   kept swlibs units and the glue
  flags(root, chip, source)     -> [str] the unit's own flags (force-included
                                   platform header, CDEFS, include paths,
                                   warning suppressions); the caller adds its
                                   profile flags (host -m32 or the PE profile
                                   of sdk/mesa/build.py) before them
  includes(root, chip)          -> [str] -I flags a Glide consumer needs
                                   (glide.h, glideutl.h, sst1vid.h, 3dfx.h,
                                   glue.h), patched directories first
  defines(chip)                 -> [str] the -D flags of the build (also what
                                   a consumer of glide.h should define:
                                   GLIDE3, GLIDE3_ALPHA)
  patched(root, chip)           -> Path, materializes the patched copies and
                                   returns build/external/glide3x-ciuki
  check(root)                   -> None, raises ValueError when an upstream
                                   Makefile no longer lists an object or a
                                   define this recipe relies on

The glue's C API (glue.h): cm_voodoo_glide_bind() with the transport and
the board window, before grGlideInit; see glue.h."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import subprocess

GLIDE = 'third_party/glide3x'
TREE = GLIDE + '/glide3x'
HERE = 'sdk/voodoo/glide'
PATCHED = 'build/external/glide3x-ciuki'

# Listed upstream changes (PATCHES.md): vendored path -> patches, in order.
PATCHES = {
    'glide3x/sst1/incsrc/sst.h': ('0001-sst1-store-seam.patch',),
    'glide3x/cvg/incsrc/fxhal.h': ('0002-cvg-store-seam.patch',),
    'glide3x/sst1/glide3/src/glfb.c': ('0003-sst1-lfb-window.patch',),
    'glide3x/cvg/glide3/src/glfb.c': ('0004-cvg-lfb-window.patch',),
}

# Makefile.linux GLIDE_OBJECTS (USE_X86, USE_MMX, USE_3DNOW and TEXUS2
# unset), in the Makefile's order.
GLIDE_SRC = {
    'cvg': ('fifo', 'distate', 'gstrip', 'distrip', 'diget', 'gsplash', 'g3df', 'gu', 'gpci', 'diglide',
            'disst', 'ditex', 'gbanner', 'gerror', 'gaa', 'gdraw', 'gglide', 'glfb', 'gsst', 'gtex',
            'gtexdl', 'xtexdl', 'gxdraw', 'digutex'),
    'sst1': ('distate', 'diget', 'gstrip', 'distrip', 'diglide', 'disst', 'ditex', 'g3df', 'gaa',
             'gbanner', 'gdraw', 'gerror', 'gglide', 'glfb', 'gpci', 'gsplash', 'gsst', 'gtex',
             'gtexdl', 'gu', 'gxdraw'),
}
# Makefile object name of a source when it differs (xtexdl_def.o: xtexdl.c).
OBJECT_NAME = {'xtexdl': 'xtexdl_def'}
# Kept upstream units outside glide3/src (paths relative to third_party/glide3x).
KEPT = {
    'cvg': ('glide3x/cvg/init/gdebug', 'swlibs/fxmisc/fxos', 'swlibs/fxmisc/fximg'),
    'sst1': ('glide3x/sst1/init/gdebug', 'swlibs/fxmisc/fxos', 'swlibs/fxmisc/fximg'),
}
# Upstream units the glue replaces (the init and PCI libraries).
REPLACED = {
    'cvg': ('swlibs/newpci/pcilib/fxmsr', 'swlibs/newpci/pcilib/fxpci', 'swlibs/newpci/pcilib/fxlinux',
            'glide3x/cvg/init/canopus', 'glide3x/cvg/init/dac', 'glide3x/cvg/init/gamma',
            'glide3x/cvg/init/info', 'glide3x/cvg/init/parse', 'glide3x/cvg/init/print',
            'glide3x/cvg/init/sli', 'glide3x/cvg/init/sst1init', 'glide3x/cvg/init/util',
            'glide3x/cvg/init/video'),
    'sst1': ('glide3x/sst1/init/init', 'glide3x/sst1/init/vgdrvr', 'glide3x/sst1/init/initvg/gamma',
             'glide3x/sst1/init/initvg/dac', 'glide3x/sst1/init/initvg/video', 'glide3x/sst1/init/initvg/parse',
             'glide3x/sst1/init/initvg/sli', 'glide3x/sst1/init/initvg/util', 'glide3x/sst1/init/initvg/info',
             'glide3x/sst1/init/initvg/print', 'glide3x/sst1/init/initvg/sst1init',
             'swlibs/newpci/pcilib/sst1_pci', 'swlibs/newpci/pcilib/fxmsr', 'swlibs/newpci/pcilib/fxpci',
             'swlibs/newpci/pcilib/fxlinux'),
}
GLUE = {'cvg': ('glue.c', 'init_cvg.c', 'transport.c'), 'sst1': ('glue.c', 'init_sst1.c', 'transport.c')}

# Makefile.linux CDEFS plus CFLAGS' -DGLIDE_USE_C_TRISETUP (USE_X86 unset).
# __linux__ selects Glide's Linux paths on the PE target too (as the h5
# recipe, sdk/mesa/drivers/tdfx/recipe.py); CIUKI_GLIDE_SEAM enables the
# listed changes; CIUKI_GLIDE_<CHIP> selects the glue's chip.
CDEFS = {
    'cvg': ['-DINIT_LINUX', '-D__3Dfx_PCI_CFG__', '-DGLIDE3', '-DGLIDE3_ALPHA', '-DGLIDE_HW_TRI_SETUP=1',
            '-DGLIDE_PACKED_RGB=0', '-DGLIDE_PACKET3_TRI_SETUP=1', '-DGLIDE_TRI_CULLING=1', '-DUSE_PACKET_FIFO=1',
            '-DGLIDE_DISPATCH_SETUP', '-DGLIDE_DISPATCH_DOWNLOAD', '-DGLIDE_CHIP_BROADCAST=1',
            '-DGLIDE_BLIT_CLEAR=1', '-DCVG', '-DGLIDE_PLUG', '-DGLIDE_SPLASH', '-DGLIDE_USE_C_TRISETUP'],
    'sst1': ['-DINIT_LINUX', '-DGLIDE3', '-DGLIDE3_ALPHA', '-DGLIDE_HARDWARE', '-DSST1', '-DGLIDE_PLUG',
             '-DGLIDE_SPLASH', '-DGLIDE_USE_C_TRISETUP'],
}
CIUKI_DEFINES = {'cvg': ['-D__linux__', '-DCIUKI_GLIDE_SEAM', '-DCIUKI_GLIDE_CVG'],
                 'sst1': ['-D__linux__', '-DCIUKI_GLIDE_SEAM', '-DCIUKI_GLIDE_SST1']}
# Upstream builds Glide with gcc -Wall only; these are the 1999 code's
# integer/pointer idioms (the h5 recipe's list), not changed behaviour.
GLIDE_WARNINGS = ['-Wno-int-to-pointer-cast', '-Wno-pointer-to-int-cast', '-Wno-format',
                  '-Wno-incompatible-pointer-types', '-Wno-int-conversion', '-Wno-parentheses',
                  '-Wno-implicit-function-declaration', '-Wno-unused-value', '-Wno-empty-body',
                  '-Wno-dangling-else', '-Wno-shift-negative-value', '-Wno-array-bounds', '-Wno-pointer-sign',
                  '-Wno-tautological-compare', '-Wno-implicit-int', '-Wno-deprecated-non-prototype',
                  '-Wno-strict-prototypes', '-Wno-missing-braces', '-Wno-self-assign',
                  '-Wno-unused-but-set-variable', '-Wno-switch', '-Wno-incompatible-library-redeclaration',
                  '-Wno-format-security', '-Wno-unsequenced', '-Wno-string-plus-int', '-Wno-absolute-value',
                  '-Wno-macro-redefined', '-Wno-builtin-requires-header', '-Wno-int-in-bool-context',
                  '-Wno-unused-label', '-Wno-comment', '-Wno-#warnings', '-Wno-builtin-macro-redefined',
                  '-Wno-unused-variable', '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-sign-compare',
                  '-Wno-missing-field-initializers', '-Wno-implicit-const-int-float-conversion',
                  '-Wno-constant-conversion', '-Wno-uninitialized', '-Wno-sometimes-uninitialized',
                  '-Wno-shift-count-overflow', '-Wno-enum-conversion', '-Wno-return-type',
                  '-Wno-non-literal-null-conversion', '-Wno-null-pointer-arithmetic',
                  '-Wno-pointer-bool-conversion', '-Wno-tautological-pointer-compare',
                  '-Wno-implicit-int-float-conversion', '-Wno-compare-distinct-pointer-types',
                  '-Wno-extra-tokens', '-Wno-unknown-pragmas', '-Wno-gnu-folding-constant',
                  '-Wno-shift-op-parentheses', '-Wno-bitwise-op-parentheses', '-Wno-logical-op-parentheses',
                  '-Wno-misleading-indentation', '-Wno-unused-command-line-argument',
                  '-Wno-incompatible-function-pointer-types', '-Wno-fortify-source',
                  '-Wno-single-bit-bitfield-constant-conversion', '-Wno-tautological-constant-out-of-range-compare',
                  '-Wno-varargs', '-Wno-cast-function-type-mismatch', '-Wno-cast-function-type', '-Wno-array-parameter', '-Wno-error']


def _chip(chip):
    if chip not in GLIDE_SRC:
        raise ValueError('unknown Glide chip ' + repr(chip))
    return chip


def check(root):
    """Cross-check the object lists and defines against both Makefile.linux."""
    root = Path(root)
    for chip in GLIDE_SRC:
        text = (root / TREE / chip / 'glide3/src/Makefile.linux').read_text(encoding='latin-1')
        for name in GLIDE_SRC[chip]:
            if not re.search(r'\b%s\.o\b' % re.escape(OBJECT_NAME.get(name, name)), text):
                raise ValueError('Glide %s object no longer in Makefile.linux: %s' % (chip, name))
        for path in KEPT[chip] + REPLACED[chip]:
            leaf = path.rsplit('/', 1)[1] + '.o'
            if leaf not in text:
                raise ValueError('Glide %s object no longer in Makefile.linux: %s' % (chip, path))
        for define in CDEFS[chip][:-1]:
            if define[2:].split('=')[0] not in text:
                raise ValueError('Glide %s define no longer in Makefile.linux: %s' % (chip, define))
        if 'GLIDE_USE_C_TRISETUP' not in text:
            raise ValueError('Glide %s: the C triangle setup define is gone' % chip)
    for rel, patches in PATCHES.items():
        for name in patches:
            if not (root / HERE / 'patches' / name).is_file():
                raise ValueError('missing listed patch ' + name)


def patched(root):
    """Patched copies of the listed files (PATCHES), rebuilt when the vendored
    file or a patch changes; returns the root of the patched copies."""
    root = Path(root)
    out_root = root / PATCHED
    for rel, names in PATCHES.items():
        src = root / GLIDE / rel
        patches = [root / HERE / 'patches' / n for n in names]
        key = hashlib.sha256(src.read_bytes() + b''.join(p.read_bytes() for p in patches)).hexdigest()
        out = out_root / rel
        stamp = out.with_name(out.name + '.stamp')
        if out.is_file() and stamp.is_file() and json.loads(stamp.read_text()).get('key') == key:
            continue
        out.parent.mkdir(parents=True, exist_ok=True)
        staging = out.with_name(out.name + '.new')
        shutil.copyfile(src, staging)
        for patch in patches:
            subprocess.run(['patch', '--batch', '--fuzz=0', '--no-backup-if-mismatch', '-i', str(patch),
                            str(staging)], check=True, stdout=subprocess.DEVNULL)
        os.replace(staging, out)
        stamp.write_text(json.dumps({'key': key}) + '\n')
    return out_root


def _unit(root, rel):
    """The vendored unit, or its patched copy when the unit is listed."""
    root = Path(root)
    if rel in PATCHES:
        return patched(root) / rel
    return root / GLIDE / rel


def sources(root, chip):
    root = Path(root)
    _chip(chip)
    check(root)
    units = [_unit(root, 'glide3x/%s/glide3/src/%s.c' % (chip, n)) for n in GLIDE_SRC[chip]]
    units += [root / GLIDE / (p + '.c') for p in KEPT[chip]]
    return units + [root / HERE / n for n in GLUE[chip]]


def defines(chip):
    return CDEFS[_chip(chip)] + CIUKI_DEFINES[chip]


def _include_dirs(root, chip):
    root = Path(root)
    patched_root = patched(root)
    t = root / TREE / chip
    dirs = [root / HERE / 'generated' / chip, root / HERE,
            patched_root / 'glide3x' / chip / 'incsrc', patched_root / 'glide3x' / chip / 'glide3/src',
            t / 'glide3/src', t / 'incsrc', t / 'init']
    if chip == 'sst1':
        dirs.append(t / 'init/initvg')
    dirs += [root / GLIDE / 'swlibs/fxmisc', root / GLIDE / 'swlibs/newpci/pcilib',
             root / GLIDE / 'swlibs/fxmemmap', root / 'src/kernel/drivers/video/voodoo', root / 'src/kernel/include']
    return dirs


def includes(root, chip):
    return [a for d in _include_dirs(root, _chip(chip)) for a in ('-I', str(d))]


def flags(root, chip, source):
    """Flags of one unit of the chip's build (after the caller's profile flags)."""
    root = Path(root)
    _chip(chip)
    base = ['-include', str(root / HERE / 'platform.h'), *includes(root, chip), *defines(chip)]
    name = Path(source).name
    if Path(source).parent == root / HERE and name in GLUE[chip]:
        return base
    return base + GLIDE_WARNINGS
