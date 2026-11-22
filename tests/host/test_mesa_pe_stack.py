#!/usr/bin/env python3
"""fx-q3cpu round 6 (lead decision 2026-11-22 02:15 item 7): Mesa's software
rasterizer (swrast) in opengl32.dll on Win32 thread stacks.

Mesa 7.11.2 swrast keeps [MAX_WIDTH] temporaries on the stack. Upstream's
main/config.h 153-167 lowers MAX_WIDTH/MAX_HEIGHT to 4096 (and the texture
limits with them) on Windows "to prevent stack overflow"; the PE build
undefines WIN32 for the legacy ICD/WGL and must still get that block
(sdk/mesa/compat-pe/pe_config.h). Win32 threads run on the image's
SizeOfStackReserve (1 MiB by default; Quake III's quake3.exe: 8 MiB),
grown through the guard page by __chkstk probes (clang's
i686-pc-windows-msvc target, sdk/win32/services/stack.S).

- the canonical PE compile flags see Windows' limits (MAX_WIDTH 4096, 13/9/13
  texture levels, rectangles 4096) and no WIN32 afterwards;
- the canonical PE recipe (sdk/mesa/build.py pe=True, x86 assembly) with
  -fstack-usage: every swrast function over 4 KiB together fits in half of
  the 1 MiB default Win32 stack (no swrast call chain can be deeper without
  recursion), the largest swrast frame stays under 96 KiB, and every frame
  over 4 KiB is static (no alloca/VLA: __chkstk covers it).
Compile only; no target program runs, no QEMU, no image."""
from pathlib import Path
import importlib.util
import json
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/mesa-pe-stack'
WIN32_STACK_DEFAULT = 1024 * 1024   # Windows' default SizeOfStackReserve


def recipe():
    spec = importlib.util.spec_from_file_location('mesa_build_pe_stack', ROOT / 'sdk/mesa/build.py')
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


class MesaPeStackTests(unittest.TestCase):
    mesa = recipe()

    def test_windows_limits(self):
        OUT.mkdir(parents=True, exist_ok=True)
        cc, flags, env = self.mesa.compile_flags(pe=True, x86_asm=True)
        probe = OUT / 'limits.c'
        probe.write_text(
            '#include "main/mtypes.h"\n'
            '#include "main/config.h"\n'
            '_Static_assert(MAX_WIDTH == 4096 && MAX_HEIGHT == 4096, "MAX_WIDTH");\n'
            '_Static_assert(MAX_TEXTURE_LEVELS == 13 && MAX_3D_TEXTURE_LEVELS == 9 && '
            'MAX_CUBE_TEXTURE_LEVELS == 13 && MAX_TEXTURE_RECT_SIZE == 4096, "texture limits");\n'
            '_Static_assert((1 << (MAX_TEXTURE_LEVELS - 1)) <= MAX_WIDTH, "textures within MAX_WIDTH");\n'
            '#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__)\n'
            '#error "the legacy Windows ICD/WGL paths must stay out"\n'
            '#endif\n'
            'int limits_probe;\n')
        subprocess.run([cc, *flags, '-std=gnu99', '-c', str(probe), '-o', str(OUT / 'limits.o')], check=True, env=env)
        print("Mesa PE configuration: main/config.h's Windows limits (MAX_WIDTH 4096, 13/9/13 levels, rectangles 4096), WIN32 undefined PASS")

    def test_swrast_frames(self):
        OUT.mkdir(parents=True, exist_ok=True)
        lib = self.mesa.build(OUT / 'mesa', pe=True, extra_flags=('-fstack-usage',))
        self.assertTrue(Path(lib).exists())
        frames = []
        for usage in sorted((OUT / 'mesa').rglob('*.su')):
            for row in usage.read_text().splitlines():
                fields = row.split('\t')
                if len(fields) == 3:
                    frames.append({'function': fields[0].split(':')[-1], 'bytes': int(fields[1]),
                                   'kind': fields[2], 'unit': usage.name})
        self.assertGreater(len(frames), 5000)
        large = [f for f in frames if f['bytes'] > 4096]
        swrast = [f for f in large if '_swrast_' in f['unit']]
        large.sort(key=lambda f: -f['bytes'])
        swrast.sort(key=lambda f: -f['bytes'])
        summary = {'functions': len(frames), 'over_4k': len(large), 'over_4k_bytes': sum(f['bytes'] for f in large),
                   'swrast_over_4k': len(swrast), 'swrast_over_4k_bytes': sum(f['bytes'] for f in swrast),
                   'largest': large[:12]}
        (OUT / 'stack-summary.json').write_text(json.dumps(summary, indent=1) + '\n')
        for f in large:
            self.assertEqual(f['kind'], 'static', f)   # __chkstk probes a static frame
        self.assertTrue(swrast and swrast[0]['bytes'] <= 96 * 1024, swrast[:3])
        self.assertLessEqual(summary['swrast_over_4k_bytes'], WIN32_STACK_DEFAULT // 2, swrast[:5])
        print(f"Mesa PE swrast: {summary['swrast_over_4k']} functions over 4 KiB, together "
              f"{summary['swrast_over_4k_bytes']} bytes (<= half of the 1 MiB default Win32 stack), largest "
              f"{swrast[0]['function']} {swrast[0]['bytes']} bytes; all static frames PASS")


if __name__ == '__main__':
    unittest.main(verbosity=2)
