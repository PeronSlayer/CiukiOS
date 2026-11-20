"""Registration data for the complete 3dfx stack: the Mesa 7.11.2 tdfx DRI
driver and the Glide3x h5 DRI library it loads (sezero/glide 2f226f0f).

Mesa's tdfx driver is a Glide client (tdfx_context.c tdfxInitGlide dlopens
libglide3-v3.so / libglide3-v5.so); the Glide3x h5 tree drives Banshee,
Voodoo3 and VSA-100 (glide3x/README). Its Linux build with DRI=1 and without
USE_X86 (glide3x/h5/glide3/src/Makefile.linux GLIDE_OBJECTS) is compiled
whole and linked statically: the glue resolves Mesa's dlsym names against the
static Glide entry points (glue.c). Two upstream platform files are replaced
by CiukiOS glue with the same exported functions, as the pcilib porting
interface intends (fxnt.c, fxw32.c, fxdpmi2.c are the per-OS variants):
swlibs/newpci/pcilib/fxlinux.c (Linux /dev/3dfx and iopl port access) and
swlibs/fxmisc/linutil.c (Linux terminal keyboard helpers of the Glide test
programs). Glide's two generated headers are supplied as static files
(generated/): fxinline.h states the same offsetof expressions fxgasm.c
prints, fxbldno.h the BUILD_NUMBER the Makefile exports (40404).

The build option SET_SWIZZLEHACK=1 routes every Glide register and command
FIFO access through swizzleRead32/swizzleWrite32 (fxcmd.h, fxhal.h): the
CiukiOS seam that keeps device registers private (glue.c)."""
import re

DRI = 'third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx'
GLIDE = 'third_party/glide3x'
H5 = GLIDE + '/glide3x/h5'
GLUE = 'sdk/mesa/drivers/tdfx'

# glide3x/h5/glide3/src/Makefile.linux GLIDE_OBJECTS for DRI=1, USE_X86 unset
# (gxdraw.o), TEXUS2 unset. Order as in the Makefile.
GLIDE_SRC = ('fifo', 'distate', 'gstrip', 'distrip', 'diget', 'gsplash', 'g3df', 'gu', 'gpci',
             'diglide', 'disst', 'ditex', 'gbanner', 'gerror', 'gaa', 'gdraw', 'gglide', 'glfb',
             'gsst', 'gtex', 'gtexdl', 'xtexdl_def', 'gxdraw', 'gthread')
GLIDE_OTHER = ('swlibs/newpci/pcilib/fxpci', 'glide3x/h5/minihwc/hwcio', 'glide3x/h5/minihwc/gdebug',
               'swlibs/fxmisc/fxos', 'swlibs/fxmisc/fximg', 'glide3x/h5/minihwc/linhwc')
REPLACED = ('swlibs/newpci/pcilib/fxlinux', 'swlibs/fxmisc/linutil')

# Makefile.linux CDEFS with DRI=1 (H4 unset, DEBUG unset), plus the C
# triangle setup selected when USE_X86 is unset.
GLIDE_DEFINES = ['-D__linux__', '-DDRI_BUILD', '-DGLIDE3', '-DGLIDE3_ALPHA', '-DGLIDE_HW_TRI_SETUP=1',
                 '-DGLIDE_INIT_HWC', '-DGLIDE_PACKED_RGB=0', '-DGLIDE_PACKET3_TRI_SETUP=1',
                 '-DGLIDE_TRI_CULLING=1', '-DUSE_PACKET_FIFO=1', '-DH3', '-DFX_GLIDE_H5_CSIM=1',
                 '-DFX_GLIDE_NAPALM=1', '-DGLIDE_USE_C_TRISETUP', '-DSET_SWIZZLEHACK=1']


def _check_makefile(root):
    text = (root / H5 / 'glide3/src/Makefile.linux').read_text()
    for name in GLIDE_SRC:
        if not re.search(r'\b%s\.o\b' % re.escape(name), text):
            raise ValueError('Glide object no longer in Makefile.linux: ' + name)
    for path in GLIDE_OTHER + REPLACED:
        if path.rsplit('/', 1)[1] + '.o' not in text:
            raise ValueError('Glide object no longer in Makefile.linux: ' + path)
    for define in GLIDE_DEFINES[1:-2]:
        if define[2:] not in text:
            raise ValueError('Glide define no longer in Makefile.linux: ' + define)


def _make(path):
    text = path.read_text().replace('\\\n', ' ')
    values = dict(re.findall(r'^\s*([\w-]+)\s*=\s*(.*)$', text, re.M))
    return lambda key: values.get(key, '').split()


def sources(root, variables):
    _check_makefile(root)
    mesa = [root / DRI / p for p in _make(root / DRI / 'Makefile')('DRIVER_SOURCES')]
    glide = [root / H5 / 'glide3/src' / (n + '.c') for n in GLIDE_SRC]
    glide += [root / GLIDE / (p + '.c') for p in GLIDE_OTHER]
    return mesa + glide + [root / GLUE / p for p in ('glue.c', 'tdfx.c')]


def includes(root):
    return []


def _glide_includes(root):
    return [a for p in (GLUE + '/generated', GLUE + '/compat-glide', H5 + '/glide3/src', H5 + '/incsrc',
                        H5 + '/minihwc', H5 + '/cinit', GLIDE + '/swlibs/fxmisc',
                        GLIDE + '/swlibs/newpci/pcilib', GLIDE + '/swlibs/fxmemmap')
            for a in ('-I', str(root / p))]


def flags(root, source):
    try:
        rel = source.relative_to(root).as_posix()
    except ValueError:
        return []
    if rel.startswith(GLIDE + '/'):
        # Upstream builds Glide with gcc -Wall only; these warnings are the
        # 1999 code's integer/pointer idioms, not changed behaviour.
        return ['-include', str(root / GLUE / 'glide_platform.h'), *_glide_includes(root), *GLIDE_DEFINES,
                '-Wno-int-to-pointer-cast', '-Wno-pointer-to-int-cast', '-Wno-format',
                '-Wno-incompatible-pointer-types', '-Wno-int-conversion', '-Wno-parentheses',
                '-Wno-implicit-function-declaration', '-Wno-unused-value', '-Wno-empty-body',
                '-Wno-dangling-else', '-Wno-shift-negative-value', '-Wno-array-bounds',
                '-Wno-pointer-sign', '-Wno-tautological-compare', '-Wno-implicit-int',
                '-Wno-deprecated-non-prototype', '-Wno-strict-prototypes', '-Wno-missing-braces',
                '-Wno-self-assign', '-Wno-unused-but-set-variable', '-Wno-switch',
                '-Wno-incompatible-library-redeclaration', '-Wno-format-security',
                '-Wno-unsequenced', '-Wno-string-plus-int', '-Wno-absolute-value',
                '-Wno-macro-redefined', '-Wno-builtin-requires-header',
                '-Wno-int-in-bool-context', '-Wno-unused-label', '-Wno-comment',
                # 3dfx.h warns when neither __unix__ nor a known compiler is
                # defined (the PE target); FX_CALL is then cdecl, as on Linux.
                '-Wno-#warnings', '-Wno-builtin-macro-redefined']
    if rel.startswith(DRI + '/') or rel == GLUE + '/tdfx.c':
        return ['-I', str(root / GLUE / 'compat'), '-I', str(root / DRI), '-I', str(root / DRI / 'server'),
                '-include', str(root / GLUE / 'platform.h')]
    if rel == GLUE + '/glue.c':
        return ['-include', str(root / GLUE / 'glide_platform.h'), *_glide_includes(root), *GLIDE_DEFINES]
    return []
