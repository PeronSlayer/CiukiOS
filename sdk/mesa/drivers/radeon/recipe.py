"""Registration data for the complete upstream R100 (radeon) and R200 DRI drivers.

Both Mesa 7.11.2 directories are vendored whole. Their original Makefiles
compile the same RADEON_COMMON_SOURCES (byte-identical copies in both
directories). The no-libdrm CS_SOURCES branch is replaced by the pinned
complete libdrm_radeon source group, as their Makefiles specify when
RADEON_LDFLAGS is set. Only radeon_screen.c and radeon_span.c depend on the
RADEON_R100/RADEON_R200 define. The static library therefore compiles the
shared files once from radeon/ and each driver's own units from its own
directory, with the R200 copies of the two dependent units namespaced by
r200_platform.h. No translation unit is selected by glob.
"""
import re

DRI = 'third_party/mesa-7.11.2/src/mesa/drivers/dri'
PATCHES = {'radeon_common_context.c': '0001-dri2-no-sarea.patch',
           'radeon_fbo.c': '0002-single-buffer-resize.patch',
           'radeon_common.c': '0003-no-depth-renderbuffer.patch',
           'radeon_span.c': '0004-16bit-span-address.patch',
           'radeon_state.c': '0005-r100-stencil-fallback.patch',
           'radeon_state_init.c': '0006-r100-state-size.patch',
           'radeon_swtcl.c': '0006-r100-state-size.patch'}


def patched(root, source):
    import hashlib
    import subprocess
    patch = root / 'sdk/mesa/drivers/radeon/patches' / PATCHES[source.name]
    out = root / 'build/external/mesa-7.11.2-radeon-ciuki/src/mesa/drivers/dri' / source.parent.name / source.name
    key = hashlib.sha256(source.read_bytes() + patch.read_bytes()).hexdigest()
    stamp = out.with_suffix('.stamp')
    if not out.is_file() or not stamp.is_file() or stamp.read_text() != key:
        out.parent.mkdir(parents=True, exist_ok=True)
        text = patch.read_text()
        lines = text.splitlines(keepends=True)
        start = next(i for i, line in enumerate(lines)
                     if line.startswith('--- a/') and line.rstrip().split('/')[-1] == source.name)
        end = next((i for i in range(start + 2, len(lines)) if lines[i].startswith('--- a/')), len(lines))
        subprocess.run(['patch', '--batch', '--fuzz=0', '--no-backup-if-mismatch', '-o', str(out), str(source)],
                       input=''.join(lines[start:end]), text=True, check=True, stdout=subprocess.DEVNULL)
        stamp.write_text(key)
    return out


def _make(path):
    """GNU make variable expansion of the upstream Makefile; undefined
    variables (EGL_SOURCES) expand to nothing, as in make."""
    text = path.read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^\s*([\w-]+)\s*=\s*(.*)$', text, re.M))
    def expand(key):
        return re.sub(r'\$\(([^)]+)\)', lambda m: expand(m[1]), values.get(key, ''))
    return lambda key: expand(key).split()


def sources(root, variables):
    radeon = root / DRI / 'radeon'
    r200 = root / DRI / 'r200'
    m100 = _make(radeon / 'Makefile')
    m200 = _make(r200 / 'Makefile')
    shared = set(m100('RADEON_COMMON_SOURCES') + m100('CS_SOURCES'))
    if shared != set(m200('RADEON_COMMON_SOURCES') + m200('CS_SOURCES')):
        raise ValueError('radeon/r200 common source lists diverge')
    # HAVE_LIBDRM_RADEON selects the upstream real GEM/CS branch as well
    # as retaining Mesa's legacy managers. The libdrm dispatchers replace
    # the three bundled no-libdrm CS_SOURCES; never link both definitions.
    r100 = [patched(root, radeon / p) if p in PATCHES else radeon / p for p in m100('DRIVER_SOURCES')]
    # radeon_span.c is a common unit but depends on RADEON_R200.
    own = [p for p in m200('DRIVER_SOURCES') if p not in shared or p == 'radeon_span.c']
    for p in own:
        if p.startswith('radeon_') and p not in ('radeon_screen.c', 'radeon_span.c'):
            raise ValueError('unexpected R200 copy of a common unit: ' + p)
        if p.startswith('radeon_') and (r200 / p).read_bytes() != (radeon / p).read_bytes():
            raise ValueError('R200 copy differs from radeon/: ' + p)
    glue = root / 'sdk/mesa/drivers/radeon'
    libdrm = root / 'third_party/libdrm-2.4.110/radeon'
    return (r100 + [patched(root, r200 / p) if p in PATCHES else r200 / p for p in own] +
            [libdrm / p for p in ('radeon_bo.c', 'radeon_cs.c', 'radeon_cs_space.c',
                                  'radeon_bo_gem.c', 'radeon_cs_gem.c', 'radeon_surface.c')] +
            [glue / p for p in ('radeon.c', 'wire.c', 'r200_glue.c', 'gem_transport.c', 'kms.c')])


def includes(root):
    return [str(root / 'third_party/linux-dri1-drm/radeon')]


def flags(root, source):
    parts = source.parts
    mine = source.parent == root / 'sdk/mesa/drivers/radeon'
    libdrm = source.parent == root / 'third_party/libdrm-2.4.110/radeon'
    if not (mine or libdrm or ('dri' in parts and ('radeon' in parts or 'r200' in parts))):
        return []
    modern = root / 'third_party/libdrm-2.4.110'
    base = ['-DHAVE_LIBDRM_RADEON=1', '-DHAVE_LIBDRM_ATOMIC_PRIMITIVES=1',
            '-I', str(modern / 'radeon'), '-I', str(modern),
            '-include', str(modern / 'include/drm/radeon_drm.h')]
    # Mesa's copied internal CS layout predates libdrm's trailing id.
    # Legacy constructors and modern dispatchers must share one allocation
    # layout, including getters that the current legacy renderer does not
    # call. Their common guards suppress the older copied declarations.
    for header in ('radeon_bo.h', 'radeon_bo_int.h', 'radeon_cs.h', 'radeon_cs_int.h'):
        base += ['-include', str(modern / 'radeon' / header)]
    return base + _family_flags(root, source, libdrm)


def _family_flags(root, source, libdrm):
    parts = source.parts
    if libdrm:
        return ['-I', str(root / 'sdk/mesa/drivers/i915/compat'),
                '-include', str(root / 'sdk/mesa/drivers/radeon/gem_platform.h')]
    if 'dri' in parts and 'radeon' in parts:
        return ['-DRADEON_R100', '-I', str(root / DRI / 'radeon'), '-I', str(root / DRI / 'radeon/server'),
                '-include', str(root / 'sdk/mesa/drivers/radeon/platform.h')]
    if 'dri' in parts and 'r200' in parts:
        return ['-DRADEON_R200', '-I', str(root / DRI / 'r200'), '-I', str(root / DRI / 'r200/server'),
                '-include', str(root / 'sdk/mesa/drivers/radeon/r200_platform.h')]
    if source == root / 'sdk/mesa/drivers/radeon/r200_glue.c':
        return ['-DRADEON_R200', '-I', str(root / DRI / 'r200'), '-I', str(root / DRI / 'r200/server')]
    if source.parent == root / 'sdk/mesa/drivers/radeon':
        return ['-DRADEON_R100', '-I', str(root / DRI / 'radeon'), '-I', str(root / DRI / 'radeon/server')]
    return []
