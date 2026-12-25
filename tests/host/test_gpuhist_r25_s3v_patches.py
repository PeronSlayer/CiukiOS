"""fx-gpuhist round 25: the CiukiOS changes to the original Mesa 6.5.3 s3v driver that WineD3D needs.

Applies the recipe's patch_build_copy to a fresh extract (no compilation) and checks the two source changes:
 - GL_ARB_vertex_buffer_object enabled by s3vInitExtensions (WineD3D calls glBindBuffer unconditionally);
 - GET_VERTEX_SIZE() equal to the vertex store's stride (it read an unassigned vertex_size, 0, so every vertex the
   clipper created landed on vertex 0).
The behavioural proof is the WineD3D harness (tests/host/win32/d3d9, driver s3v).
"""
# SPDX-License-Identifier: MIT
import os
import runpy
import shutil
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRATCH = ROOT / 'build/host/r25-s3v-patches'


class S3vPatches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        shutil.rmtree(SCRATCH, ignore_errors=True)
        SCRATCH.mkdir(parents=True)
        recipe = runpy.run_path(os.environ.get('CIUKI_S3V_RECIPE') or str(ROOT / 'sdk/mesa-historical/build.py'))
        cls.mesa = recipe['extract'](SCRATCH)
        recipe['patch_build_copy'](cls.mesa)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(SCRATCH, ignore_errors=True)

    def source(self, name):
        return (self.mesa / 'src/mesa/drivers/dri/s3v' / name).read_text()

    def test_vertex_buffer_objects_exported(self):
        body = self.source('s3v_dd.c').split('void s3vInitExtensions( GLcontext *ctx )')[1].split('}')[0]
        self.assertIn('_mesa_enable_extension( ctx, "GL_ARB_vertex_buffer_object" )', body)
        self.assertIn('#include "extensions.h"', self.source('s3v_dd.c'))

    def test_vertex_size_is_the_stride(self):
        text = self.source('s3v_vb.c')
        self.assertIn('#define GET_VERTEX_SIZE() (1u << S3V_CONTEXT(ctx)->vertex_stride_shift)', text)
        self.assertNotIn('vertex_size * sizeof(GLuint)', text)
        self.assertIn('vmesa->vertex_stride_shift = 6;', text)   # s3vInitVB: 64 bytes, the stride the store uses


if __name__ == '__main__':
    unittest.main()
