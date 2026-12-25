"""fx-d3dbeta W12: the classic Mesa 7.11.2 renderers below OpenGL 1.4 whose
blender has a hardware constant colour keep D3DPBLENDCAPS_BLENDFACTOR.

W3 (fx-d3d89) hides BLENDFACTOR below OpenGL 1.4 because Mesa's imaging
subset exports GL_EXT_blend_color whether or not the blender has a constant
colour. W6 exempted "Mesa DRI R200". W12 adds the renderers whose drivers
emit a hardware constant colour and map GL_CONSTANT_* to hardware factors:
nouveau NV1x/NV2x ("Mesa DRI nv%02X", nouveau_driver.c nouveau_get_string;
nv10_state_raster.c nv10_emit_blend_color, nouveau_gldefs.h nvgl_blend_func;
NV04/NV05 have no constant factors, nv04_state_raster.c get_blend_func) and
Intel gen2 (i830 context of the i915 driver: intel_context.c intelGetString
names, the 854 as "Unknown Intel Chipset"; i830_state.c i830BlendColor,
intel_state.c intel_translate_blend_factor). Those families have no WineD3D
HAL until fx-drmrender, so the renderer classification is checked here on
the production function, compiled from the prepared source.

Run: nice -n 19 python3 -B -m unittest -v tests.host.win32.d3d9.test_blend_renderers
SPDX-License-Identifier: LGPL-2.1-or-later
"""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from tests.host.win32.d3d9 import build as harness

CASES = {
    # nouveau classic: NV04/NV05 without constant factors, NV1x/NV2x with them.
    'Mesa DRI nv04': False,
    'Mesa DRI nv05': False,
    'Mesa DRI nv10': True,
    'Mesa DRI nv11 AGP 4x': True,
    'Mesa DRI nv15': True,
    'Mesa DRI nv17': True,
    'Mesa DRI nv18': True,
    'Mesa DRI nv1A': True,
    'Mesa DRI nv1F': True,
    'Mesa DRI nv20': True,
    'Mesa DRI nv25': True,
    'Mesa DRI nv28 AGP 8x': True,
    'Mesa DRI nv1G': False,
    'Mesa DRI nv1': False,
    'Mesa DRI nv': False,
    # Intel gen2 (i830 context); gen3 and later report OpenGL 1.4 or above.
    'Mesa DRI Intel(R) 830M': True,
    'Mesa DRI Intel(R) 845G AGP 4x': True,
    'Mesa DRI Intel(R) 852GM/855GM': True,
    'Mesa DRI Intel(R) 865G': True,
    'Mesa DRI Unknown Intel Chipset': True,
    'Mesa DRI Intel(R) 915G': False,
    # The other classic renderers stay with W3 (R200 has its own W6 test).
    'Mesa DRI R200 (RV250 4C66) TCL': False,
    'Mesa DRI Rage128 20030328 AGP 4x x86/MMX/SSE': False,
    'Mesa DRI G400 20061030 AGP 4x x86/MMX/SSE': False,
    'Mesa DRI Savage4 20061110 AGP 4x x86/MMX/SSE': False,
    'Mesa DRI Voodoo3 20051203': False,
    '': False,
}


class BlendRendererTests(unittest.TestCase):
    def test_hardware_constant_colour_renderers(self):
        harness.ensure_source()
        text = (harness.SOURCE / 'dlls/wined3d/adapter_gl.c').read_text()
        match = re.search(r'^static BOOL ciuki_hardware_blend_color\(const char \*renderer\)\n\{\n.*?^\}\n', text,
                          re.M | re.S)
        self.assertIsNotNone(match, 'ciuki_hardware_blend_color not in the prepared adapter_gl.c')
        # The caps path applies it beside W3 and W6, below OpenGL 1.4 only.
        self.assertRegex(text, r'gl_info->ciuki_imaging_blend_color = gl_version < MAKEDWORD_VERSION\(1, 4\)\n'
                               r'\s+&& !strstr\(gl_renderer_str, "Mesa DRI R200 "\)\n'
                               r'\s+&& !ciuki_hardware_blend_color\(gl_renderer_str\);')
        prelude = ('#include <stdio.h>\n#include <string.h>\ntypedef int BOOL;\n#define TRUE 1\n#define FALSE 0\n'
                   '#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))\n')
        main = ('int main(int argc, char **argv)\n{\n    for (int i = 1; i < argc; ++i)\n'
                '        printf("%d\\n", ciuki_hardware_blend_color(argv[i]));\n    return 0;\n}\n')
        with tempfile.TemporaryDirectory(dir=Path(harness.SOURCE).parent) as folder:
            source, binary = Path(folder) / 'w12.c', Path(folder) / 'w12'
            source.write_text(prelude + match.group(0) + main)
            subprocess.run(['clang', '-std=c17', '-Wall', '-Werror', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=undefined', '-g', str(source), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), *CASES], capture_output=True, text=True, timeout=60, check=True)
        got = [line == '1' for line in result.stdout.split()]
        self.assertEqual(dict(zip(CASES, got)), CASES)


if __name__ == '__main__':
    unittest.main()
