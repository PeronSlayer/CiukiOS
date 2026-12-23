#!/usr/bin/env python3
"""Pinned VX900 source and shader qualification, with default leak detection.

These gates cover the pinned sources, the UAPI and the upstream shader tests
(fx-chromeh6 part 1). The ported kernel module, owner, DDX and Gallium driver
(parts 2-6) are qualified by test_chrome9_port.py, test_chrome9_owner.py,
test_chrome9_ddx.py, test_gallium_chrome9_e2e.py and test_chrome9_nir26.py.
"""
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from chrome9_build import (KERNEL, MESA, OUT, ROOT, integrity, kernel_flags,
                           kernel_shaders, mesa_flags, no_collisions, run)


class Chrome9Tests(unittest.TestCase):
    def test_inventory(self):
        manifest = integrity()
        # 89 source files (Part 1), the six docs/research notes the host
        # VX900 model cites (fx-chromeh6 part 2) and the seven display notes
        # its CRTC/PLL/HDMI/cursor model cites (fx-chromeh6 part 3).
        notes = [f for f in manifest["files"] if f["path"].startswith("docs/research/")]
        self.assertEqual(len(notes), 13)
        self.assertEqual(len(manifest["files"]) - len(notes), 89)
        selected = set(re.findall(r"(chrome9_\w+)\.o", (KERNEL / "Makefile").read_text()))
        self.assertEqual(selected, {p.stem for p in KERNEL.glob("*.c")})
        self.assertEqual(len(selected), 12)
        selected = set(re.findall(r"'(chrome9_\w+\.c)'", (MESA / "meson.build").read_text().split(
            "driver_chrome9 =")[0]))
        expected = {p.name for p in MESA.glob("*.c")
                    if not p.stem.endswith(("_test", "_smoke"))}
        self.assertEqual(selected, expected)
        self.assertEqual(len(selected), 17)

    def test_upstream_shader_suites(self):
        OUT.mkdir(parents=True, exist_ok=True)
        objects = []
        for name in ["shader_offline", "ps_schedule", "fragment"]:
            source = MESA / ("chrome9_" + name + ".c")
            obj = OUT / (source.stem + ".o")
            run(["clang", *mesa_flags(), "-c", source, "-o", obj])
            objects.append(obj)
            binary = OUT / (source.stem + "_test")
            run(["clang", *mesa_flags(), MESA / (source.stem + "_test.c"), obj, "-o", binary])
            run([binary], timeout=120)
        no_collisions(objects)

    def test_kernel_shader_selftests(self):
        objects = kernel_shaders()
        for source in [MESA / "chrome9_fragment.c", MESA / "chrome9_shader_offline.c",
                       ROOT / "tests/host/chrome9_mesa_shader_bridge_test.c"]:
            obj = OUT / "native" / ("mesa_" + source.stem + ".o")
            run(["clang", *mesa_flags(), "-c", source, "-o", obj])
            objects.append(obj)
        source = ROOT / "tests/host/chrome9_kernel_shader_test.c"
        obj = OUT / "native/host.o"
        run(["clang", *kernel_flags(source), "-c", source, "-o", obj])
        no_collisions([*objects, obj])
        binary = OUT / "native/selftest"
        run(["clang", "-fsanitize=address,undefined", *objects, obj, "-o", binary])
        run([binary], timeout=120)

    def test_kernel_shader_target(self):
        kernel_shaders(target=True)

    def test_uapi_layout(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = ROOT / "tests/host/chrome9_uapi_layout_test.c"
        binary = OUT / "uapi-client"
        run(["clang", *mesa_flags(), source, "-o", binary])
        run([binary], timeout=30)
        run(["clang", *kernel_flags(source, target=True), "-DCHROME9_KERNEL_UAPI",
             "-c", source, "-o", OUT / "uapi-kernel.o"])


if __name__ == "__main__":
    if sys.argv[1:] == ["--probe"]:
        from chrome9_build import dependency_probe
        sys.exit(dependency_probe())
    unittest.main()
