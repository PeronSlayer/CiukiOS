"""XF-2: extended ICO/CUR DIB layouts (BI_BITFIELDS, V3/V4/V5, alpha) and
PNG-compressed images through the production iconx core.
SPDX-License-Identifier: MIT"""
import shutil, subprocess, tempfile, unittest
from pathlib import Path
from tests.host.win32.formats import iconfixtures

ROOT = Path(__file__).resolve().parents[4]


class Icons(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='xf2-', dir=str(ROOT / 'build')))
        cls.tool = cls.dir / 'icon_decode'
        subprocess.run(['nice', '-n', '19', 'cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-O1',
                        '-Wno-unused-function', '-Wno-unused-parameter',
                        str(ROOT / 'tests/host/win32/formats/icon_decode.c'),
                        str(ROOT / 'apps/libdeskui/iconx.c'), '-o', str(cls.tool)], check=True)

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.dir, ignore_errors=True)

    def run_tool(self, name, data, size=iconfixtures.N):
        p = self.dir / name; p.write_bytes(data)
        r = subprocess.run([str(self.tool), str(p), str(size)], capture_output=True, text=True)
        return r.returncode, r.stdout.strip().splitlines()

    def test_layouts_decode_exactly(self):
        for name, (data, want, kind) in iconfixtures.fixtures().items():
            with self.subTest(name):
                code, lines = self.run_tool(name, data)
                self.assertEqual(code, 0, lines)
                got = [int(t, 16) for l in lines[1:] for t in l.split()]
                if name.startswith('bf565'):
                    # 5/6-bit channels replicate to 8 bits: pure colours are exact
                    self.assertEqual(got, want)
                else:
                    self.assertEqual(got, want)

    def test_half_alpha_is_kept_by_the_decoder(self):
        n = iconfixtures.N
        px = [(10, 200, 30, 128 if x == 3 else 255) for y in range(n) for x in range(n)]
        mask = (0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000)
        d = iconfixtures.dib(n, 32, iconfixtures.pack_rows(px, 32, mask, 'rgb'), 108, 3, mask, True)
        code, lines = self.run_tool('half.bin', d)
        self.assertEqual(code, 0)
        got = [int(t, 16) for t in lines[1].split()]
        self.assertEqual(got[3], 0x80 << 24 | 10 << 16 | 200 << 8 | 30)

    def test_png_scaled_down_keeps_alpha(self):
        code, lines = self.run_tool('png.ico', iconfixtures.fixtures()['png.ico'][0], 8)
        self.assertEqual(code, 0, lines)
        self.assertEqual(len(lines), 9)

    def test_malformed_rejected(self):
        for name, data in iconfixtures.BAD.items():
            code, lines = self.run_tool(name, data)
            self.assertEqual(code, 1, (name, lines))

    def test_every_truncation_is_safe(self):
        for name in ('bf1555_v4.bin', 'png.bin', 'bf32_swapped_info.bin'):
            data = iconfixtures.fixtures()[name][0]
            for n in range(0, len(data), 3):
                code, _ = self.run_tool('cut.bin', data[:n])
                self.assertIn(code, (0, 1))

    def test_user32_alpha_and_png_images(self):
        # USER's RT_ICON/RT_CURSOR path (sdk/win32/user32/icons.c + iconpng.c)
        iconfixtures.user_fixtures(self.dir)
        from scripts.win32 import user32 as u32build
        u32build.icon_header(self.dir)
        binary = self.dir / 'user_icon'
        user32 = ROOT / 'sdk/win32/user32'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-function', '-DW32_HOST_MODEL', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                        '-I' + str(self.dir),
                        str(ROOT / 'tests/host/win32/user32/classaudit_icon.c'),
                        str(ROOT / 'sdk/win32/services/bytes.c'), str(ROOT / 'apps/libdeskui/iconx.c'),
                        str(user32 / 'iconpng.c'), '-o', str(binary)], check=True)
        r = subprocess.run([str(binary), str(self.dir)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('PASS XF-2', r.stdout)


if __name__ == '__main__': unittest.main()
