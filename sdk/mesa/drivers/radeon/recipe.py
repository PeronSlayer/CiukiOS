"""Registration data for the complete upstream R100 (radeon) and R200 DRI drivers.

Both Mesa 7.11.2 directories are vendored whole. Their original Makefiles
compile the same RADEON_COMMON_SOURCES and CS_SOURCES (byte-identical copies
in both directories); only radeon_screen.c and radeon_span.c depend on the
RADEON_R100/RADEON_R200 define. The static library therefore compiles the
shared files once from radeon/ and each driver's own units from its own
directory, with the R200 copies of the two dependent units namespaced by
r200_platform.h. No translation unit is selected by glob.
"""
import re

DRI = 'third_party/mesa-7.11.2/src/mesa/drivers/dri'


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
    r100 = [radeon / p for p in m100('DRIVER_SOURCES') + m100('CS_SOURCES')]
    # radeon_span.c is a common unit but depends on RADEON_R200.
    own = [p for p in m200('DRIVER_SOURCES') if p not in shared or p == 'radeon_span.c']
    for p in own:
        if p.startswith('radeon_') and p not in ('radeon_screen.c', 'radeon_span.c'):
            raise ValueError('unexpected R200 copy of a common unit: ' + p)
        if p.startswith('radeon_') and (r200 / p).read_bytes() != (radeon / p).read_bytes():
            raise ValueError('R200 copy differs from radeon/: ' + p)
    glue = root / 'sdk/mesa/drivers/radeon'
    return r100 + [r200 / p for p in own] + [glue / 'radeon.c', glue / 'wire.c', glue / 'r200_glue.c']


def includes(root):
    return [str(root / 'third_party/linux-dri1-drm/radeon')]


def flags(root, source):
    parts = source.parts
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
