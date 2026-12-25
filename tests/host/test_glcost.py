#!/usr/bin/env python3
"""fx-glcost gate: a steady GL frame through the production opengl32 bridge
and the real Mesa 7.11.2 savage path enters the kernel for no memory: no
W32_VM_ALLOC/W32_VM_FREE per frame (services pages, or heap blocks of
HEAP_MIN_LARGE_BLOCK_SIZE and more) in Half-Life's immediate mode, Quake
III's compiled arrays, WineD3D-style fixed-function draws, a per-frame
texture upload and the CPU provider's 16 bpp present (glcost_bench.py
builds and counts; mesa_glcost.inc). One build, one run, each bounded."""
from pathlib import Path
import importlib.util
import unittest
ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('glcost_bench', ROOT / 'tests/host/glcost_bench.py')
bench = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)


class GlCostTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder, program = bench.build(ROOT, 'glcost-test')
        cls.loops, _, cls.code = bench.run(program, folder)

    def test_no_memory_system_calls_per_frame(self):
        self.assertEqual(self.code, 0, self.loops)
        for name, row in self.loops.items():
            with self.subTest(loop=name):
                self.assertEqual(row['frames'], 30)
                for key in ('vm_alloc', 'vm_free', 'heap_large_alloc', 'heap_large_free',
                            'crt_large_alloc', 'crt_large_free', 'word'):
                    self.assertEqual(row[key], 0, (key, row))

    def test_frames_reach_the_device(self):
        # One DRM present a frame on the Mesa loops; one W32_DISPLAY FRAME
        # a frame on the CPU provider's 16 bpp lease.
        for name in ('hl', 'q3', 'd3d', 'upload'):
            self.assertIn('7:30', self.loops[name]['kinds'], self.loops[name])
            self.assertEqual(self.loops[name]['display'], 0)
        self.assertEqual(self.loops['cpu16']['display'], 1, self.loops['cpu16'])
        self.assertEqual(self.loops['cpu16']['render3d'], 0, self.loops['cpu16'])


if __name__ == '__main__':
    unittest.main()
