"""Compile complete Mesa 7.11.2 span address functions for the host oracle.

Vendored bytes stay pinned. Use the same listed source correction as the
production span units; supply only their private input records here.
The model's command decoding and the independent golden-address tests live
outside these source selections. This is never part of a production driver.
"""
from pathlib import Path
import hashlib
import runpy
import subprocess


def build(root, folder, flags):
    source = root / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/radeon/radeon_span.c'
    sums = root / 'third_party/mesa-7.11.2/RADEON-SHA256SUMS'
    relative = str(source.relative_to(sums.parent))
    expected = dict((line.split(None, 1)[1].strip(), line.split()[0])
                    for line in sums.read_text().splitlines())
    assert hashlib.sha256(source.read_bytes()).hexdigest() == expected[relative]
    recipe = runpy.run_path(str(root / 'sdk/mesa/drivers/radeon/recipe.py'))
    text = recipe['patched'](root, source).read_text()
    names = ('radeon_ptr_4byte', 'radeon_ptr_2byte_8x2', 'r200_depth_2byte', 'r200_depth_4byte')
    functions = []
    for name in names:
        start = text.index('static GLubyte *' + name + '(')
        end = text.index('\n}', start) + 2
        functions.append(text[start:end])
    unit = folder / 'classic_surface.c'
    notice = text[:text.index('**************************************************************************/') + len('**************************************************************************/')]
    unit.write_text(notice + '\n' + '''/* Generated host-only compilation view of Mesa 7.11.2 radeon_span.c.
 * Listed production correction: 0004-16bit-span-address.patch.
 * Original MIT notice: third_party/mesa-7.11.2/NOTICE.txt and source. */
#include <stdint.h>
#include <stddef.h>
typedef unsigned char GLubyte;
typedef int GLint;
typedef unsigned GLuint;
#define RADEON_BO_FLAGS_MACRO_TILE 1u
#define RADEON_BO_FLAGS_MICRO_TILE 2u
struct radeon_bo { unsigned char *ptr; unsigned flags; };
struct radeon_renderbuffer {
    struct radeon_bo *bo;
    unsigned draw_offset, cpp, pitch, has_surface;
};
/* Real storage keeps every selected helper's pointer arithmetic within an
 * object. The helper is serialized with the CP model, never reentrant. */
static unsigned char address_space[32u * 1024u * 1024u];
''' + '\n\n'.join(functions) + '''
int64_t r1d_surface_offset(unsigned cpp, unsigned pitch, unsigned flags,
                           int depth, int r200, unsigned x, unsigned y)
{
    /* Pre-R200 depth is implicitly macro+micro tiled; its DEPTHPITCH
     * contains only pitch, unlike explicit colour tile bits. */
    if (depth && !r200) flags = 3;
    if ((cpp != 2 && cpp != 4) || !pitch || pitch > 8192 || pitch % cpp ||
        x >= pitch / cpp || y >= 2048 || flags > 3 ||
        (depth && r200 ? pitch % 128 : ((flags & 1) && pitch % 256)) ||
        ((flags & 2) && pitch % 32)) return -1;
    struct radeon_bo bo = {address_space, flags};
    struct radeon_renderbuffer rb = {&bo, 0, cpp, pitch, 0};
    unsigned char *p;
    /* R200 depth is always tiled, independently of BO tiling flags. */
    if (depth && r200) p = cpp == 2 ? r200_depth_2byte(&rb, x, y) : r200_depth_4byte(&rb, x, y);
    else p = cpp == 2 ? radeon_ptr_2byte_8x2(&rb, x, y) : radeon_ptr_4byte(&rb, x, y);
    return p - address_space;
}
''')
    obj = folder / 'classic_surface.o'
    subprocess.run(['clang', *map(str, flags), '-c', str(unit), '-o', str(obj)], check=True)
    return obj
