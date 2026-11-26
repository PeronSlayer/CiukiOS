"""fx-mesanv: registration data for the complete Mesa 7.11.2 nouveau_vieux
DRI driver (NV04-NV2x) with its complete libdrm 2.4.33 libdrm_nouveau.

Both source lists come from the upstream make files (DRIVER_SOURCES of the
Mesa driver, libdrm_nouveau_la_SOURCES of libdrm), never from globs. Only
these units see the nouveau include directories and platform.h."""
def sources(root, variables):
    mesa = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/nouveau'
    libdrm = root / 'third_party/libdrm-nouveau/nouveau'
    return ([mesa / p for p in variables(mesa / 'Makefile')('DRIVER_SOURCES')] +
            [libdrm / p for p in variables(libdrm / 'Makefile.am')('libdrm_nouveau_la_SOURCES') if p.endswith('.c')] +
            [root / 'sdk/mesa/drivers/nouveau' / p for p in ('nouveau.c', 'wire.c', 'admission.c')])


def nouveau_includes(root):
    return [str(root / p) for p in (
        'third_party/libdrm-nouveau/nouveau', 'third_party/libdrm-nouveau/include/drm',
        'third_party/mesa-7.11.2/src/mesa/drivers/dri/nouveau', 'sdk/mesa/drivers/nouveau')]


def includes(root):
    return []


def flags(root, source):
    parts = source.parts
    if not ('nouveau' in parts or 'libdrm-nouveau' in parts):
        return []
    glue = ['-DCM_NOUVEAU_GLUE'] if source.parent == root / 'sdk/mesa/drivers/nouveau' else []
    # nouveau_vbo_t.c vbo_bind_vertices copies client arrays from
    # ADD_POINTERS(nouveau_bufferobj_sys(obj), array->Ptr): a null base plus
    # the client address. clang folds that null-based pointer arithmetic to
    # a null source pointer; GCC, which upstream used, kept the address.
    # Null stays an ordinary address in these units, as in the Linux kernel
    # build, instead of editing the upstream expression.
    return ['-fno-delete-null-pointer-checks', *(a for p in nouveau_includes(root) for a in ('-I', p)), *glue,
            '-include', str(root / 'sdk/mesa/drivers/nouveau/platform.h')]
