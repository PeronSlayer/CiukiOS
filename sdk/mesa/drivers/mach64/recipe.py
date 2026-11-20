"""Registration data for the complete upstream Mesa 7.11.2 mach64 DRI driver.

The original Makefile's DRIVER_SOURCES select the translation units (no
glob); the drm.git mach64_drm.h (third_party/linux-dri1-drm/mach64) is the
UAPI header the driver includes, as libdrm installed it."""
def sources(root, variables):
    upstream = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/mach64'
    return [upstream / p for p in variables(upstream / 'Makefile')('DRIVER_SOURCES')] + [
        root / 'sdk/mesa/drivers/mach64' / p for p in ('mach64.c', 'wire.c')]

def includes(root):
    return []

def flags(root, source):
    dri = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/mach64'
    paths = ['-I', str(root / 'third_party/linux-dri1-drm/mach64'), '-I', str(dri), '-I', str(dri / 'server')]
    # The adapter sees the same namespaced driDriverAPI as the driver units.
    if source.parent in (dri, root / 'sdk/mesa/drivers/mach64'):
        return paths + ['-include', str(root / 'sdk/mesa/drivers/mach64/platform.h')]
    return []
