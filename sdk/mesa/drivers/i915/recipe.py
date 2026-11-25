"""fx-i915 round 2: registration data for the complete Mesa 7.11.2 classic
i915 DRI driver (its i830 context for gen2: 830M, 845G, 852GM/855GM, 865G;
its i915 context also builds, gen3 runs on Gallium, docs/design/
f7-family-intel-gen2-gen3.md) with libdrm 2.4.33 libdrm_intel.

Both source lists come from the upstream make files (DRIVER_SOURCES of the
Mesa driver, libdrm_intel_la_SOURCES of libdrm), never from globs. Only these
units see the i915/intel include directories and platform.h."""


# Changes to upstream code (third_party/mesa-7.11.2/I915-PATCHES.md; round
# 6): unified diffs against the vendored tree, applied exactly (--fuzz=0) to
# a copy in build/external, as the i915 kernel recipe
# (src/kernel/drivers/video/intel2d/i915/build.py) and fx-svga's vmwgfx
# recipe do; the vendored files stay byte-identical to the release archive.
PATCHES = {'src/mesa/drivers/dri/i915/i915_program.c': ('0001-i915-upload-program-declarations.patch',)}


def patched(root, rel):
    import hashlib
    import json
    import shutil
    import subprocess
    here = root / 'sdk/mesa/drivers/i915'
    tree = root / 'build/external/mesa-7.11.2-i915-ciuki'
    src = root / 'third_party/mesa-7.11.2' / rel
    patches = [here / 'patches' / n for n in PATCHES[rel]]
    key = hashlib.sha256(src.read_bytes() + b''.join(p.read_bytes() for p in patches)).hexdigest()
    out = tree / rel
    stamp = out.with_name(out.name + '.stamp')
    if out.is_file() and stamp.is_file() and json.loads(stamp.read_text()).get('key') == key:
        return out
    out.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, out)
    for patch in patches:
        subprocess.run(['patch', '--batch', '--fuzz=0', '--no-backup-if-mismatch', '-p1', '-i', str(patch)],
                       cwd=tree, check=True, stdout=subprocess.DEVNULL)
    stamp.write_text(json.dumps({'key': key}) + '\n')
    return out


def sources(root, variables):
    mesa = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/i915'
    libdrm = root / 'third_party/libdrm-intel/intel'
    def unit(p):
        rel = 'src/mesa/drivers/dri/i915/' + p
        return patched(root, rel) if rel in PATCHES else mesa / p
    return ([unit(p) for p in variables(mesa / 'Makefile')('DRIVER_SOURCES')] +
            [libdrm / p for p in variables(libdrm / 'Makefile.am')('libdrm_intel_la_SOURCES') if p.endswith('.c')] +
            [root / 'sdk/mesa/drivers/i915' / p for p in ('i915.c', 'wire.c')])


def i915_includes(root):
    return [str(root / p) for p in (
        'third_party/mesa-7.11.2/src/mesa/drivers/dri/intel', 'third_party/mesa-7.11.2/src/mesa/drivers/dri/i915',
        'third_party/libdrm-intel/intel', 'third_party/libdrm-intel/include/drm', 'third_party/libdrm-intel',
        'sdk/mesa/drivers/i915', 'sdk/mesa/drivers/i915/compat')]


def includes(root):
    return []


def flags(root, source):
    parts = source.parts
    mine = source.parent == root / 'sdk/mesa/drivers/i915'
    if not (mine or ('dri' in parts and 'i915' in parts) or 'libdrm-intel' in parts):
        return []
    glue = ['-DCM_I915_GLUE'] if mine else []
    # The Mesa i915 Makefile's DRIVER_DEFINES (-I../intel -DI915); libdrm's
    # configure would define HAVE_LIBDRM_ATOMIC_PRIMITIVES for GCC's __sync
    # builtins (xf86atomic.h); no config.h is generated (HAVE_CONFIG_H unset).
    return ['-DI915', '-DHAVE_LIBDRM_ATOMIC_PRIMITIVES=1', *(a for p in i915_includes(root) for a in ('-I', p)), *glue,
            '-include', str(root / 'sdk/mesa/drivers/i915/platform.h')]
