"""fx-wallcache: production decoder, worker persistence and cold FAT identity."""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import shutil
import subprocess
import struct
import zlib
import tempfile
import unittest
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]


class WallcacheTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix="wallcache-", dir=parent)
        cls.folder = Path(cls.temp.name)
        cls.binary = cls.folder / "test"
        command = ["clang", "-std=c17", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-pthread",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                   "-Wl,--wrap=write,--wrap=fsync,--wrap=rename,--wrap=malloc",
                   "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "src/kernel/include"),
                   str(ROOT / "tests/host/desktop/wallcache_test.c"),
                   *(str(ROOT / f"apps/desktop/{n}.c") for n in ("wallpaper_io", "wallpaper", "image", "settings", "theme")),
                   "-o", str(cls.binary)]
        subprocess.run(command, check=True)
        # Smooth colour gradients with high-frequency detail; no private image.
        image = Image.new("RGB", (4000, 3000))
        strip = Image.new("RGB", (4000, 1))
        strip.putdata([(x % 256, (x // 16) % 256, (x // 64) % 256) for x in range(4000)])
        image = strip.resize((4000, 3000))
        for name, options in (("baseline.jpg", {}), ("progressive.jpg", {"progressive": True}),
                              ("large.png", {})):
            image.save(cls.folder / name, **options)
        cls.source = cls.folder / "baseline.jpg"

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_fixture(self, *args):
        result = subprocess.run([str(self.binary), *map(str, args)], check=False,
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout.strip())
        return result

    def test_amalgamation_symbols_do_not_duplicate_libraries(self):
        def symbols(path, dynamic=False):
            args = ["nm", "-g", "--defined-only"] + (["-D"] if dynamic else [])
            output = subprocess.run([*args, str(path)], check=True, capture_output=True, text=True).stdout
            return {line.split()[-1].split("@")[0] for line in output.splitlines() if len(line.split()) >= 3}

        image = self.folder / "image.o"
        subprocess.run(["clang", "-std=c17", "-O2", "-Wall", "-Wextra", "-Werror", "-c",
                        str(ROOT / "apps/desktop/image.c"), "-o", str(image)], check=True)
        actual = symbols(image)
        self.assertTrue(all(n.startswith(("desk_image_", "wall_ijg_", "wall_zlib_")) for n in actual), sorted(actual))
        for name in ("adler32", "inftrees", "inffast", "inflate"):
            obj = self.folder / f"{name}.o"
            subprocess.run(["clang", "-std=c17", "-O2", "-c", str(ROOT / f"sdk/libzip/{name}.c"), "-o", str(obj)], check=True)
            self.assertFalse(actual & symbols(obj), name)
        # When available, also compare against an independently built libjpeg.
        library = subprocess.run(["clang", "-print-file-name=libjpeg.so"], check=True,
                                 capture_output=True, text=True).stdout.strip()
        if Path(library).is_file():
            self.assertFalse(actual & symbols(library, dynamic=True))
        print(f"PASS nm: {len(actual)} definitions, private IJG/zlib namespaces, no SDK inflate or libjpeg duplicates")

    def test_large_decode_budget_and_invalid_input(self):
        for source in ("baseline.jpg", "progressive.jpg", "large.png"):
            with self.subTest(source=source):
                self.run_fixture("decode", self.folder / source)

    def test_maximum_progressive_444_jpeg(self):
        source = self.folder / "maximum-progressive-444.jpg"
        with Image.new("RGB", (4096, 4096), (73, 101, 149)) as image:
            image.save(source, progressive=True, subsampling=0)
        self.assertLess(source.stat().st_size, 24 * 1024 * 1024)
        print(f"MAXIMUM progressive 4:4:4 JPEG encoded_bytes={source.stat().st_size}")
        self.run_fixture("max-jpeg", source)

    def test_fresh_process_and_fat_remount(self):
        self.assertTrue(all(shutil.which(n) for n in ("mkfs.fat", "mcopy")), "FAT fixture tools required")
        with tempfile.TemporaryDirectory(dir=self.folder) as temp:
            folder = Path(temp)
            volume = folder / "fixture.fat"
            with volume.open("wb") as stream:
                stream.truncate(16 * 1024 * 1024)
            subprocess.run(["mkfs.fat", str(volume)], check=True, stdout=subprocess.DEVNULL)
            env = dict(os.environ, TZ="UTC")
            source = folder / "source.jpg"
            shutil.copyfile(self.source, source)
            os.utime(source, (1700000001, 1700000001))  # FAT truncates the odd second
            subprocess.run(["mcopy", "-m", "-i", str(volume), str(source), "::source.jpg"], check=True, env=env)
            source.unlink()
            subprocess.run(["mcopy", "-m", "-i", str(volume), "::source.jpg", str(source)], check=True, env=env)
            self.assertEqual(source.stat().st_mtime, 1700000000)
            one = self.run_fixture("boot1", source, folder / "cache")
            cached = next((folder / "cache").glob("*.raw"))
            subprocess.run(["mcopy", "-m", "-i", str(volume), str(cached), "::frame.raw"], check=True, env=env)
            cached.unlink()
            subprocess.run(["mcopy", "-m", "-i", str(volume), "::frame.raw", str(cached)], check=True, env=env)
            source.unlink()
            # A new mtools invocation reopens the FAT volume and reconstructs stat.
            subprocess.run(["mcopy", "-m", "-i", str(volume), "::source.jpg", str(source)], check=True, env=env)
            two = self.run_fixture("boot2", source, folder / "cache")
            self.assertEqual(one.stdout.splitlines()[0], two.stdout.splitlines()[0])

    def test_png_filters_depths_palette_transparency_and_split_idat(self):
        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        for kind, channels, depths in ((0, 1, (1, 2, 4, 8, 16)), (2, 3, (8, 16)),
                                        (3, 1, (1, 2, 4, 8)), (4, 2, (8, 16)), (6, 4, (8, 16))):
            for depth in depths:
                with self.subTest(kind=kind, depth=depth):
                    width, height = 130, 94
                    bpp = max(1, (channels * depth + 7) // 8)
                    encoded, previous = bytearray(), None
                    for y in range(height):
                        samples = [(x * 7 + y * 11 + c * 23) % (1 << depth)
                                   for x in range(width) for c in range(channels)]
                        if depth == 16:
                            row = b"".join(struct.pack(">H", v) for v in samples)
                        elif depth == 8:
                            row = bytes(samples)
                        else:
                            row = bytearray((width * depth + 7) // 8)
                            for x, v in enumerate(samples):
                                row[x * depth // 8] |= v << (8 - depth - x * depth % 8)
                        if previous is None:
                            previous = bytes(len(row))
                        filter_kind = y % 5
                        encoded.append(filter_kind)
                        for x, v in enumerate(row):
                            a = row[x - bpp] if x >= bpp else 0
                            b = previous[x]
                            c = previous[x - bpp] if x >= bpp else 0
                            p = a + b - c
                            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                            paeth = a if pa <= pb and pa <= pc else b if pb <= pc else c
                            add = (0, a, b, (a + b) // 2, paeth)[filter_kind]
                            encoded.append((v - add) & 255)
                        previous = row
                    header = struct.pack(">IIBBBBB", width, height, depth, kind, 0, 0, 0)
                    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                    if kind == 3:
                        count = 1 << depth
                        png += chunk(b"PLTE", bytes(v for i in range(count) for v in (i, 255 - i, i // 2)))
                        png += chunk(b"tRNS", bytes((i * 13) & 255 for i in range(count)))
                    elif kind in (0, 2):
                        png += chunk(b"tRNS", struct.pack(">H", 0) * channels)
                    compressed = zlib.compress(encoded)
                    for i in range(0, len(compressed), 73):
                        png += chunk(b"IDAT", compressed[i:i + 73])
                    png += chunk(b"IEND", b"")
                    path = self.folder / "filtered.png"
                    path.write_bytes(png)
                    self.run_fixture("png-reference", path)

    def test_larger_work_area_invalidates_reduced_source(self):
        source = self.folder / "panorama.jpg"
        image = Image.new("RGB", (4096, 1280))
        row = Image.new("RGB", (4096, 1))
        row.putdata([(x % 256, (x // 16) % 256, (x // 64) % 256) for x in range(4096)])
        image = row.resize((4096, 1280))
        image.save(source)
        self.run_fixture("geometry", source)

    def test_png_trailing_idat_padding_and_integrity(self):
        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        width, height = 130, 94
        header = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        rows = b"".join(b"\0" + bytes((x + y) % 256 for x in range(width * 3)) for y in range(height))
        compressed = zlib.compress(rows)
        padding = b"\0\xffpadding\0"
        end = chunk(b"IEND", b"")
        valid = (
            chunk(b"IDAT", compressed + padding),
            chunk(b"IDAT", compressed + padding[:2]) + chunk(b"IDAT", padding[2:]),
            chunk(b"IDAT", compressed[:-2]) + chunk(b"IDAT", compressed[-2:]) +
            chunk(b"IDAT", b"") + chunk(b"IDAT", padding),
        )
        invalid = (
            valid[1][:-1] + bytes([valid[1][-1] ^ 1]),  # padding-chunk CRC
            chunk(b"IDAT", compressed) + chunk(b"tEXt", b"key\0value") + chunk(b"IDAT", padding),
            chunk(b"IDAT", compressed[:-1] + bytes([compressed[-1] ^ 1]) + padding),  # Adler32
            chunk(b"IDAT", compressed[:-2]),  # incomplete zlib trailer
            chunk(b"IDAT", zlib.compress(rows[:-1]) + padding),  # incomplete row
            chunk(b"IDAT", zlib.compress(rows + b"\0") + padding),  # excess expanded data
        )
        path = self.folder / "padded.png"
        for i, body in enumerate(valid):
            with self.subTest(valid=i):
                path.write_bytes(header + body + end)
                self.run_fixture("png-reference", path)
        for i, body in enumerate(invalid):
            with self.subTest(invalid=i):
                path.write_bytes(header + body + end)
                self.run_fixture("png-invalid", path)

    def test_persistent_profile_location(self):
        self.run_fixture("profile", self.folder / "profile/Settings/desktop.cfg")

    def test_persistence_faults_do_not_hide_frame(self):
        for fault in (1, 2, 3, 4, 5):
            with self.subTest(fault=fault), tempfile.TemporaryDirectory(dir=self.folder) as temp:
                result = self.run_fixture("boot1", self.source, Path(temp) / "cache", fault)
                self.assertRegex(result.stderr, r"wallpaper-cache operation=write key=.* error=(28|5|13)")

    def test_dirty_memory_hit_retries_after_storage_recovers(self):
        for fault in (1, 2, 3, 4, 5):
            with self.subTest(fault=fault), tempfile.TemporaryDirectory(dir=self.folder) as temp:
                cache = Path(temp) / "cache"
                result = self.run_fixture("recover", self.source, cache, fault)
                self.assertRegex(result.stderr, r"wallpaper-cache operation=write key=.* error=(28|5|13)")
                self.assertRegex(result.stderr, r"wallpaper-cache operation=write key=.* error=0")
                self.run_fixture("boot2", self.source, cache)

    def test_disk_eviction_invalidates_memory_persistence(self):
        with tempfile.TemporaryDirectory(dir=self.folder) as temp:
            self.run_fixture("eviction", Path(temp) / "cache")
