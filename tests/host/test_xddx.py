"""Shared DDX contract: one upstream inventory and collision-free target ports.

Host compilation/linking only; no kernel image and no emulator.
"""
from pathlib import Path
import hashlib
import json
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
SERVER = ROOT / 'third_party/xorg-server-headers'


def run(argv, **kwargs):
    return subprocess.run([str(a) for a in argv], check=True, **kwargs)


class XddxTests(unittest.TestCase):
    def test_single_upstream_inventory(self):
        record = json.loads((SERVER / 'UPSTREAM.json').read_text())
        listed = dict(reversed(row.split('  ', 1)) for row in (SERVER / 'SHA256SUMS').read_text().splitlines())
        self.assertEqual(listed, record['files'])
        self.assertEqual(set(listed), set(record['original_paths']))
        # No duplicated VBE header or COPYING from the two imports.
        originals = list(record['original_paths'].values())
        self.assertEqual(len(originals), len(set(originals)))
        for name, digest in listed.items():
            self.assertEqual(hashlib.sha256((SERVER / name).read_bytes()).hexdigest(), digest, name)
        self.assertFalse((ROOT / 'third_party/xorg-server-1.7.7-vbe').exists())
        self.assertFalse((SERVER / 'upstream').exists())

    def test_all_platform_headers_and_private_objects(self):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-', dir=folder) as temp:
            out = Path(temp)
            # Both kernel consumers see exactly the same services definition.
            header = out / 'headers.c'
            header.write_text('#include "src/kernel/drivers/video/vesa/ddx.h"\n'
                              '#include "src/kernel/drivers/video/s3savage/ddx.h"\n'
                              '#include "third_party/xf86-video-s3virge-1.10.4/ciuki/s3v_port.h"\n'
                              '#include "src/kernel/drivers/video/mach64/ddx.h"\n'
                              '#include "third_party/xf86-video-tdfx-1.5.0/ciuki/tdfx_port.h"\n'
                              '#include "third_party/xf86-video-sis-0.12.0/ciuki/sis_port.h"\n'
                              '#include "src/kernel/drivers/video/trident/ddx.h"\n'
                              '#include "src/kernel/drivers/video/cirrus/ddx.h"\n'
                              '#include "third_party/xf86-video-mga-2.0.1/ciuki/mga_port.h"\n'
                              '#include "third_party/xf86-video-nv-2.1.17/ciuki/riva_port.h"\n'
                              '#include "third_party/xf86-video-intel-2.21.15/ciuki/intel_port.h"\n'
                              'static const struct xddx_services services = {0};\n'
                              'const struct xddx_services *test(void) { return &services; }\n')
            run(['clang', *build['CFLAGS'], '-I', ROOT, '-I', VIDEO / 'xddx/include', '-I', ROOT / 'src/kernel/include',
                 '-fsyntax-only', header])
            ports, exported = [], set()
            for family, prefix in (('vesa', 'vesa_ddx_'), ('s3virge', 's3v_port_'), ('s3savage', 'savage_ddx_'),
                                   ('mach64', 'm64_port_'), ('tdfx', 'tdfx_port_'), ('sis', 'sis_port_'),
                                   ('rage128', 'r128_port_'), ('trident', 'trident_port_'), ('cirrus', 'cirrus_port_'),
                                   ('matrox', 'mga_port_'), ('riva128', 'riva_port_'),
                                   ('intelddx', 'intel_ddx_')):
                recipe = runpy.run_path(str(VIDEO / family / 'build.py'))
                objects = []
                for index, source in enumerate(recipe['sources']()):
                    obj = out / f'{family}-{index}.o'
                    run(['clang', *build['CFLAGS'], *recipe['flags'](build['KERNEL_FRAME_LIMIT']),
                         *recipe['includes'](), '-c', source, '-o', obj])
                    objects.append(obj)
                port = recipe['combine'](run, objects, out / f'{family}.o')
                listing = run(['llvm-nm', '--defined-only', '--extern-only', port],
                              capture_output=True, text=True).stdout
                names = {line.split()[-1] for line in listing.splitlines()}
                self.assertTrue(names)
                self.assertTrue(all(n.startswith(prefix) for n in names), sorted(names))
                self.assertFalse(exported & names, sorted(exported & names))
                exported |= names
                undefined = run(['llvm-nm', '-u', port], capture_output=True, text=True).stdout
                self.assertLessEqual({line.split()[-1] for line in undefined.splitlines()},
                                     recipe['ALLOWED_UNDEFINED'])
                dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', port],
                          capture_output=True, text=True).stdout
                self.assertEqual(build['audit_disassembly'](dis, {}), [])
                print(f'{family}: {len(names)} private-prefix exports; nm, undefined-symbol and FPU audit PASS')
                ports.append(port)
            # Duplicate external definitions fail the actual relocatable link.
            run(['ld.lld', '-m', 'elf_i386', '-r', *ports, '-o', out / 'both.o'])


if __name__ == '__main__':
    unittest.main()
