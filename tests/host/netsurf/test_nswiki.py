"""Large design-token sheets and optional, ignored Wikipedia capture; offline."""
import html
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from tests.host.netsurf.test_local import recipe

ROOT = Path(__file__).resolve().parents[3]


class WikipediaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        recipe().build(host=True)
        cls.base = ROOT / "build/external/netsurf-host"
        cls.out = ROOT / "build/host/netsurf-nswiki"
        cls.out.mkdir(parents=True, exist_ok=True)

    def test_scheduler(self):
        binary = self.out / "schedule"
        source = self.base / "source/netsurf"
        subprocess.run([
            "clang", "-std=c17", "-D_DEFAULT_SOURCE", "-D_POSIX_C_SOURCE=200809L",
            "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I" + str(source), "-I" + str(source / "include"), "-I" + str(source / "frontends"),
            str(ROOT / "tests/host/netsurf/schedule_test.c"),
            str(source / "frontends/framebuffer/schedule.c"),
            "-Wl,--wrap=clock_gettime", "-o", str(binary)
        ], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=30,
                                env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1"))
        print(result.stdout, end="", flush=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def render(self, page, directory, scripts=True, scale=1):
        profile = directory / ("js" if scripts else "nojs")
        profile.mkdir()
        (profile / "Choices").write_text("enable_javascript:" + str(int(scripts)) + "\n")
        capture = directory / "page.xrgb"
        result = subprocess.run([
            self.base / "stage/Programs/netsurf", "-w", "800", "-h", "484",
            "--ciuki-resources=" + str(self.base / "stage/system/netsurf"),
            "--ciuki-clock-scale=" + str(scale),
            "--ciuki-profile=" + str(profile), "--ciuki-capture=" + str(capture), page.as_uri()
        ], capture_output=True, text=True, timeout=60,
            env=dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1"))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(capture.stat().st_size, 800 * 484 * 4)
        self.assertNotIn("NetSurf local title: Error", result.stderr, result.stderr)
        self.assertNotIn("rejected", result.stderr, result.stderr)
        fields = dict(re.findall(r" (\w+)=(\d+)", result.stderr))
        self.assertGreater(int(fields["box_elements"]), 200, result.stderr)
        self.assertGreater(int(fields["layout_max_us"]), 0, result.stderr)
        print(result.stderr, end="", flush=True)
        capture.unlink()
        return result

    def test_large_token_sheet_renders(self):
        """Authored permanent regression: old code shows its fetch-error page."""
        with tempfile.TemporaryDirectory(dir=self.out) as name:
            directory = Path(name)
            page = directory / "page.html"
            page.write_text("<!doctype html><title>Large token sheet</title><style>:root{" +
                            "".join(f"--token{i}:#123456;" for i in range(1024)) +
                            "}body{color:var(--token1023)}</style>" +
                            "<p>Readable content with inherited design tokens.</p>" * 240)
            result = self.render(page, directory)
            self.assertIn("NetSurf local title: Large token sheet", result.stderr)

    def test_script_choice(self):
        """Choices must be read after the default, without a later override."""
        for scripts in (False, True):
            with self.subTest(scripts=scripts), tempfile.TemporaryDirectory(dir=self.out) as name:
                directory = Path(name)
                page = directory / "page.html"
                page.write_text("<!doctype html><title>Script preference</title>" +
                                "<p>Content</p>" * 240 +
                                "<script>throw new Error('Script choice executed');</script>")
                result = self.render(page, directory, scripts)
                self.assertEqual("Script choice executed" in result.stderr, scripts, result.stderr)

    def test_saved_wikipedia(self):
        """The owner's capture is never a tracked fixture or a network test.

        Retain markup, inline scripts and both captured sheets. Replace only
        fetched resource addresses; unavailable images and the uncaptured
        startup script become local 404s. This isolates conversion from TLS
        and MediaWiki's external script, whose execution is not reproduced.
        """
        capture = ROOT / "build/codex/wiki"
        if not all((capture / name).is_file() for name in
                   ("Main_Page.html", "load-1.css", "load-2.css", "sources.txt")):
            self.skipTest("ignored lead capture unavailable")
        original = (capture / "Main_Page.html").read_text()
        for scripts in (False, True):
            with self.subTest(scripts=scripts), tempfile.TemporaryDirectory(dir=self.out) as name:
                directory = Path(name)
                text = original
                for source in (capture / "sources.txt").read_text().splitlines():
                    filename, url = source.split(" ", 1)
                    css = (capture / filename).read_text()
                    css = re.sub(r'url\((?![\s\"\x27]*data:)[^)]+\)',
                                 'url(missing-image.png)', css)
                    (directory / filename).write_text(css)
                    text = text.replace(html.escape(url, quote=True), filename)
                # Avoid external requests; root-relative CSS URLs remain local
                # misses. All document text and inline style remain intact.
                text = re.sub(r'(<img\b[^>]*?)\s(?:src|srcset)="[^"]*"', r'\1', text)
                text = re.sub(r'(<img\b[^>]*?)\s(?:src|srcset)="[^"]*"', r'\1', text)
                text = re.sub(r'(<script\b[^>]*?)src="[^"]*"',
                              r'\1src="missing-startup.js"', text)
                page = directory / "page.html"
                page.write_text(text)
                result = self.render(page, directory, scripts, scale=32)
                self.assertIn("NetSurf local title: Wikipedia, the free encyclopedia", result.stderr)


if __name__ == "__main__":
    unittest.main()
