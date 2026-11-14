"""Registration data for the complete upstream DRI driver."""
def sources(root, variables):
    upstream = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/r128'
    return [upstream / p for p in variables(upstream / 'Makefile')('DRIVER_SOURCES')] + [
        root / 'sdk/mesa/drivers/r128' / p for p in ('r128.c', 'wire.c')]

def includes(root):
    return [str(root / p) for p in ('third_party/linux-dri1-drm/r128',
        'third_party/mesa-7.11.2/src/mesa/drivers/dri/r128',
        'third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server')]

def flags(root, source):
    if 'r128' not in source.parts:
        return []
    return ['-include', str(root / 'sdk/mesa/drivers/r128/platform.h')]
