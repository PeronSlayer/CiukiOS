"""fx-i915 round 2: registration data for the complete Mesa 7.11.2 classic
i915 DRI driver (its i830 context for gen2: 830M, 845G, 852GM/855GM, 865G;
its i915 context also builds, gen3 runs on Gallium, docs/design/
f7-family-intel-gen2-gen3.md) with libdrm 2.4.33 libdrm_intel.

Both source lists come from the upstream make files (DRIVER_SOURCES of the
Mesa driver, libdrm_intel_la_SOURCES of libdrm), never from globs. Only these
units see the i915/intel include directories and platform.h."""


def sources(root, variables):
    mesa = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/i915'
    libdrm = root / 'third_party/libdrm-intel/intel'
    return ([mesa / p for p in variables(mesa / 'Makefile')('DRIVER_SOURCES')] +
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
